#include "desk_views.h"
#include "agent_ui.h"
#include "utf8.h"
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(agent_font_12)
LV_FONT_DECLARE(agent_font_16)
LV_FONT_DECLARE(agent_font_24)
LV_FONT_DECLARE(agent_pixel_14)

#define PAPER 0xFAF7F2
#define DIM 0xB3B0BF
#define INK 0x15151C
#define CORAL 0xFFAB86
#define BLUE 0x9AC8FF
#define GOLD 0xFFD379
#define MINT 0x83E1C2
#define RED 0xFF968F
#define L LV_TEXT_ALIGN_LEFT
#define R LV_TEXT_ALIGN_RIGHT
#define C LV_TEXT_ALIGN_CENTER

typedef struct {
    char id[64], title[144], tool[AGENT_TOOL_NAME_CAPACITY], detail[164];
    agent_kind_t agent;
    agent_state_t state;
    agent_theme_id_t skin;
    bool enabled;
    int minute;
} tile_t;

/* Compare only the visible content, not the model's heartbeat/anchors. Keep
 * second counters and sprite poses separate for small dirty rectangles. */
typedef struct {
    tile_t tiles[3];
    char title[AGENT_SESSION_LABEL_CAPACITY];
    agent_context_t context;
    uint8_t counts[3], pages, page, selected;
    agent_theme_id_t theme;
} scene_t;

struct desk_views {
    lv_obj_t *surface;
    desk_host_t host;
    desk_page_t page;
    uint64_t now, frame;
    int minute;
    char date[64], parent[64], worker[25];
    uint8_t index;
    char seats[AGENT_WORKER_LIMIT][25];
    bool hide_offline, initial;
    scene_t scene, next;
    uint32_t counters[3];
    lv_image_dsc_t images[3];
    lv_point_t press;
    uint32_t revision, pressed_revision;
    desk_review_t review;
};

static uint32_t tint(agent_kind_t provider, agent_state_t state)
{
    if (state == AGENT_WAITING) return GOLD;
    if (state == AGENT_ERROR) return RED;
    if (state == AGENT_DONE) return MINT;
    if (state == AGENT_OFFLINE) return 0x88869A;
    return provider == AGENT_CODEX ? BLUE : CORAL;
}

static bool intersects(const lv_layer_t *layer, int x, int y, int w, int h)
{
    const lv_area_t *clip = &layer->_clip_area;
    return w > 0 && h > 0 && x <= clip->x2 && x + w > clip->x1 && y <= clip->y2 && y + h > clip->y1;
}

static void rect(lv_layer_t *layer, int x, int y, int w, int h, uint32_t color, int radius)
{
    if (!intersects(layer, x, y, w, h)) return;
    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    fill.bg_color = lv_color_hex(color);
    fill.radius = radius;
    lv_area_t area = {x, y, x + w - 1, y + h - 1};
    lv_draw_rect(layer, &fill, &area);
}

static void block(lv_layer_t *layer, int x, int y, int w, int h, uint32_t color)
{
    rect(layer, x, y, w, h, color, 0);
}

static void label(lv_layer_t *layer, int x, int y, int width, const lv_font_t *font,
                  uint32_t color, lv_text_align_t align, const char *text)
{
    if (!text[0] || !intersects(layer, x, y, width, font->line_height)) return;
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = text;
    d.text_local = 1;
    d.font = font;
    d.align = align;
    d.color = lv_color_hex(color);
    d.flag = LV_TEXT_FLAG_EXPAND;
    lv_area_t area = {x, y, x + width - 1, y + font->line_height - 1};
    lv_draw_label(layer, &d, &area);
}

/* Center visible glyphs, not the font's line box. The CJK, numeral and
 * pixel fonts reserve different amounts of space below their baselines.
 * Only measure the single line if the current display strip touches it. */
static void box_text(lv_layer_t *layer, int x, int y, int w, int h, const lv_font_t *font,
                     uint32_t color, lv_text_align_t align, const char *text)
{
    if (!text[0] || !intersects(layer, x, y, w, h)) return;
    int left = w, right = 0, top = font->line_height, bottom = 0;
    int pen = 0, baseline = font->line_height - font->base_line;
    for (const char *p = text; *p;) {
        uint32_t cp;
        p += agent_utf8_next(p, &cp);
        lv_font_glyph_dsc_t glyph;
        lv_font_get_glyph_dsc(font, &glyph, cp, 0);
        if (glyph.box_w && glyph.box_h) {
            int x1 = pen + glyph.ofs_x, y2 = baseline - glyph.ofs_y;
            left = LV_MIN(left, x1);
            right = LV_MAX(right, x1 + glyph.box_w);
            top = LV_MIN(top, y2 - glyph.box_h);
            bottom = LV_MAX(bottom, y2);
        }
        pen += glyph.adv_w;
    }
    if (right <= left) return;
    if (align == C) x += (w - (right - left) + 1) / 2 - left;
    y += (h - (bottom - top) + 1) / 2 - top;
    label(layer, x, y, w, font, color, L, text);
}

static void caption(lv_layer_t *layer, int x, int y, int w, int h, uint32_t fill, int radius,
                    const lv_font_t *font, uint32_t color, const char *text)
{
    rect(layer, x, y, w, h, fill, radius);
    box_text(layer, x, y, w, h, font, color, C, text);
}

static void chevron(lv_layer_t *layer, int x, int y, int w, int h, uint32_t color, bool forward)
{
    /* The 10x14 pixel glyphs have an empty 2px column on the tail side. */
    int left = x + (w - 8 + 1) / 2 - (forward ? 2 : 0);
    label(layer, left, y + (h - 14 + 1) / 2, 12, &agent_pixel_14, color, L, forward ? ">" : "<");
}

static void fitted(desk_views_t *v, lv_layer_t *layer, int x, int y, int width, uint32_t color,
                   lv_text_align_t align, const char *text)
{
    if (!intersects(layer, x, y, width, v->host.font->line_height)) return;
    char line[176];
    agent_ui_fit_text(line, sizeof(line), text, width, v->host.font);
    label(layer, x, y, width, v->host.font, color, align, line);
}

static void project_label(desk_views_t *v, lv_layer_t *layer, int x, int y, int width, uint32_t color,
                          lv_text_align_t align, const char *title)
{
    if (!intersects(layer, x, y, width, v->host.font->line_height)) return;
    char line[160];
    agent_ui_fit_project_name(line, sizeof(line), title, width);
    label(layer, x, y, width, v->host.font, color, align, line);
}

static void time_text(char out[6], int minute)
{
    if (minute < 0) strcpy(out, "--:--");
    else snprintf(out, 6, "%02u:%02u", (unsigned)minute / 60 % 24, (unsigned)minute % 60);
}

static void duration_text(char out[48], uint64_t duration)
{
    unsigned minutes = (unsigned)(duration / 60000);
    if (minutes >= 1440) snprintf(out, 48, "%u天%u小时", minutes / 1440, minutes / 60 % 24);
    else if (minutes >= 60) snprintf(out, 48, "%u小时%u分", minutes / 60, minutes % 60);
    else if (minutes) snprintf(out, 48, "%u 分钟", minutes);
    else snprintf(out, 48, "%u 秒", (unsigned)(duration / 1000));
}

/* Original 5 x 7 pixel numerals. Integer scale keeps the time sharp on the
 * 480 x 272 panel without allocating another large font or full-size canvas. */
static void pixel_time(lv_layer_t *layer, int x, int y, int scale, int minute, uint32_t color)
{
    static const uint8_t digits[][7] = {
        {31,17,17,17,17,17,31}, {4,12,4,4,4,4,14}, {31,1,1,31,16,16,31}, {31,1,1,15,1,1,31},
        {17,17,17,31,1,1,1}, {31,16,16,31,1,1,31}, {31,16,16,31,17,17,31}, {31,1,2,4,4,4,4},
        {31,17,17,31,17,17,31}, {31,17,17,31,1,1,31}, {0,0,0,31,0,0,0}
    };
    char text[6];
    time_text(text, minute);
    for (int i = 0; i < 5; ++i) {
        if (text[i] == ':') {
            block(layer, x, y + scale * 2, scale, scale, color);
            block(layer, x, y + scale * 5, scale, scale, color);
            x += 2 * scale;
            continue;
        }
        const uint8_t *bits = digits[text[i] == '-' ? 10 : text[i] - '0'];
        for (int j = 0; j < 7; ++j) {
            for (int k = 0; k < 5; ++k) {
                if (!(bits[j] & (16 >> k))) continue;
                int first = k;
                while (k < 4 && (bits[j] & (16 >> (k + 1)))) ++k;
                block(layer, x + first * scale, y + j * scale, (k - first + 1) * scale, scale, color);
            }
        }
        x += 6 * scale;
    }
}

static void sprite(desk_views_t *v, lv_layer_t *layer, unsigned index, int x, int y)
{
    if (!intersects(layer, x, y, DESK_SPRITE_W, DESK_SPRITE_H)) return;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = &v->images[index];
    lv_area_t area = {x, y, x + DESK_SPRITE_W - 1, y + DESK_SPRITE_H - 1};
    lv_draw_image(layer, &d, &area);
}

static void check(lv_layer_t *layer, int x, int y, uint32_t color)
{
    for (int i = 0; i < 3; ++i) block(layer, x + i * 2, y + 5 + i * 2, 3, 3, color);
    for (int i = 0; i < 5; ++i) block(layer, x + 6 + i * 2, y + 8 - i * 2, 3, 3, color);
}

static void controls(desk_views_t *v, lv_layer_t *layer, const char *title, bool sky)
{
    char text[24];
    if (v->scene.pages > 1) {
        rect(layer, 297, 8, 92, 32, sky ? 0x34365B : 0x302D2C, 7);
        snprintf(text, sizeof(text), "%u/%u", v->scene.page + 1, v->scene.pages);
        box_text(layer, 316, 8, 54, 32, &agent_font_16, PAPER, C, text);
        chevron(layer, 300, 8, 16, 32, DIM, false);
        chevron(layer, 370, 8, 16, 32, DIM, true);
    }
    caption(layer, 398, 8, 68, 32, sky ? 0x41416B : 0x393332, 7, &agent_font_16, PAPER, title);
}

/* The skyline uses small opaque runs, culled against the current LVGL
 * strip. No animated gradient or full-screen offscreen buffer is needed. */
static void sky(lv_layer_t *l, int h, int moon_x, int moon_y, bool dusk)
{
    static const uint32_t night[] = {0x11132C,0x151932,0x1C2040,0x24284B,0x313059,0x403662,
                                      0x594474,0x78537C,0xA86781,0xD58586,0xFAB28E};
    static const uint32_t sunset[] = {0x191B39,0x222443,0x2F2D52,0x413562,0x5F416F,0x815277,
                                       0xA65F78,0xD37976,0xF9977B,0xFFB881,0xFFDA99};
    const uint32_t *colors = dusk ? sunset : night;
    if (!intersects(l, 0, 0, 480, h)) return;
    for (int i = 0; i < 11; ++i) {
        int y = i * h / 11;
        int height = (i + 1) * h / 11 - y;
        block(l, 0, y, 480, height, colors[i]);
        if (dusk && intersects(l, 0, y, 255, height)) {
            block(l, 0, y, 129, height, 0x191B39);
            for (int j = 0; j < 14; ++j)
                block(l, 129 + j * 9, y, 9, height, agent_theme_mix(colors[i], 0x191B39, j * j * 5 / 4));
        }
    }
    for (int i = 0; i < 51; ++i) {
        int x = (29 + i * 157 + i * i * 3) % 477, y = (i * 31 + i * i * 17) % (h * 6 / 10);
        if (x < 211 || (x > moon_x - 4 && x < moon_x + 38 && y < moon_y + 36)) continue;
        block(l, x, y, 2, 2, i % 4 ? 0x8C8ABE : 0xFBEED6);
        if (i % 8 == 0) {
            block(l, x - 2, y, 6, 2, 0xC3BBE7);
            block(l, x, y - 2, 2, 6, 0xC3BBE7);
        }
    }
    static const uint8_t moon[][2] = {{7,10},{8,12},{9,13},{9,14},{9,15},{8,15},{7,16},{5,16},
                                      {0,16},{0,16},{1,15},{1,15},{2,14},{3,13},{4,12},{6,10}};
    for (int i = 0; i < 16; ++i) {
        block(l, moon_x + 2 * moon[i][0], moon_y + i * 2, 2 * (moon[i][1] - moon[i][0]), 2,
              i < 12 ? 0xFFF1BE : 0xFFCE93);
    }
    int y = h * 5 / 9;
    block(l, 325, y, 83, 4, dusk ? 0xA76079 : 0x534470);
    block(l, 342, y - 5, 38, 5, dusk ? 0x905176 : 0x4C416F);
    block(l, 350, y - 9, 21, 4, dusk ? 0x805074 : 0x443C6A);
    block(l, 416, y, 15, 3, dusk ? 0xAC667B : 0x544572);
    block(l, 218, y + 14, 54, 3, dusk ? 0xB66979 : 0x614D7B);
    block(l, 238, y + 10, 17, 4, dusk ? 0xAD637A : 0x5A4879);
}

static void skyline(lv_layer_t *l, int base, int scale, int shift)
{
    if (!intersects(l, 0, base - 38 * scale, 480, 38 * scale)) return;
    for (int z = 0; z < 2; ++z) {
        for (int i = 0, x = -14; x < 480; ++i) {
            int n = i * i * 7 + 23 * z + i * 3 + shift;
            int h = (z ? 6 + n % 13 : 10 + n % 21) * scale;
            int w = (7 + n % 10) * scale;
            int y = base - h;
            uint32_t wall = z ? 0x25213F : 0x45345D;
            if (i % 3 == 1) {
                block(l, x + 4, y - 4, w / 2, 4, wall);
                block(l, x + 7, y - 8, 2, 5, wall);
                block(l, x + 7, y - 10, 2, 2, 0xFBA192);
            }
            block(l, x, y, w, h, wall);
            block(l, x + 1, y, 2, h, z ? 0x43345A : 0x634773);
            for (int j = 0; j < 5; j++) {
                int wy = y + 4 + j * 5;
                if (wy >= base - 2 || (i + j + z) % 3 == 2) continue;
                block(l, x + 4 + (j * 11 + n) % (w - 6), wy, 2, 2, j % 2 ? 0xF2AC86 : 0x9594D6);
            }
            x += w;
        }
    }
}

static void window(desk_views_t *v, lv_layer_t *l, int index)
{
    const tile_t *t = &v->scene.tiles[index];
    int x = index * 156 + 10, top = index == 1 ? 111 : 119;
    if (!intersects(l, x - 3, top - 22, 154, 272 - top + 22)) return;
    bool on = t->enabled;
    uint32_t light = on ? tint(t->agent, t->state) : 0x636380;
    uint32_t wall = on ? agent_theme_mix(light, 0x1A182F, 42) : 0x262338;
    uint32_t edge = on ? agent_theme_mix(light, 0x1A182F, 118) : 0x44435A;
    block(l, x + 16, top - 13, 24, 16, 0x17162B);
    block(l, x + 18, top - 11, 20, 11, wall);
    block(l, x + 19, top - 10, 18, 2, edge);
    block(l, x + 114, top - 19, 2, 20, INK);
    block(l, x + 105, top - 15, 20, 2, INK);
    block(l, x + 113, top - 21, 4, 4, on ? light : edge);
    block(l, x, top, 148, 232 - top, 0x111122);
    block(l, x + 2, top + 2, 144, 4, edge);
    block(l, x + 4, top + 8, 140, 222 - top, wall);
    block(l, x + 9, top + 12, 130, 217 - top, 0x131425);
    block(l, x + 12, top + 15, 124, 210 - top, edge);
    block(l, x + 15, top + 18, 118, 204 - top, on ? agent_theme_mix(light, 0x201D32, 78) : 0x222136);
    for (int side = 0; side < 2; ++side) {
        int left = x + (side ? 109 : 15);
        block(l, left, top + 18, 24, 204 - top, on ? light : 0x383650);
        block(l, left + 9, top + 18, 3, 204 - top, on ? edge : 0x222136);
        block(l, left, 185, 24, 4, 0x282238);
        block(l, left + 3, top + 18, 2, 185 - top - 18, on ? 0xFFEDCD : 0x474669);
        block(l, left + (side ? -4 : 24), top + 18, 4, 204 - top, 0x201A2E);
    }
    block(l, x + 43, 217, 62, 5, 0x262034);
    block(l, x + 9, 223, 130, 3, edge);
    block(l, x + 8, 228, 132, 3, 0x130F22);
    if (on) sprite(v, l, index, x + 42, 141);
    else {
        for (int i = 0; i < 4; ++i) block(l, x + 45, top + 34 + 13 * i, 58, 3, 0x39354D);
    }
    if (on && (t->state == AGENT_WAITING || t->state == AGENT_ERROR || t->state == AGENT_DONE)) {
        rect(l, x + 62, top - 15, 24, 24, light, 5);
        if (t->state == AGENT_DONE) check(l, x + 66, top - 9, INK);
        else {
            block(l, x + 72, top - 11, 4, 10, INK);
            block(l, x + 72, top + 2, 4, 4, INK);
        }
    }
    block(l, x + 5, 251, 6, 6, light);
    project_label(v, l, x + 17, 241, 128, on ? PAPER : DIM, C, t->title[0] ? t->title : "空闲");
}

static void draw_city(desk_views_t *v, lv_layer_t *l)
{
    sky(l, 165, 418, 53, false);
    skyline(l, 149, 2, 13);
    block(l, 0, 149, 480, 123, 0x141224);
    block(l, 0, 233, 480, 2, 0x524562);
    pixel_time(l, 17, 15, 6, v->minute, 0xFFF3DC);
    label(l, 18, 62, 170, &agent_font_16, 0xCED4FC, L, v->date);
    const uint8_t *counts = v->scene.counts;
    char info[40];
    snprintf(info, sizeof(info), "%u 执行中", counts[0]);
    block(l, 187, 25, 6, 6, MINT);
    label(l, 200, 15, 93, &agent_font_16, PAPER, L, info);
    snprintf(info, sizeof(info), "%u 待确认", counts[1]);
    block(l, 187, 52, 6, 6, GOLD);
    label(l, 200, 42, 93, &agent_font_16, counts[1] ? GOLD : DIM, L, info);
    if (counts[2]) {
        snprintf(info, sizeof(info), "%u 出错", counts[2]);
        block(l, 187, 79, 6, 6, RED);
        label(l, 200, 69, 93, &agent_font_16, RED, L, info);
    }
    for (int i = 0; i < 3; ++i) window(v, l, i);
    controls(v, l, "返回", true);
}

static void draw_team(desk_views_t *v, lv_layer_t *l)
{
    const scene_t *scene = &v->scene;
    const agent_theme_t *p = agent_theme_palette(scene->theme, AGENT_CLAUDE);
    block(l, 0, 0, 480, 272, p->background);
    block(l, 15, 16, 5, 16, CORAL);
    box_text(l, 29, 8, 74, 32, &agent_font_16, PAPER, L, "像素小队");
    char text[56];
    snprintf(text, sizeof(text), "%u 执行中 · %u 已返回", scene->counts[0], scene->counts[1]);
    box_text(l, 113, 8, 182, 32, &agent_font_16, DIM, L, text);
    controls(v, l, "返回", false);
    for (int i = 0; i < 3; ++i) {
        int x = 10 + i * 155;
        const tile_t *t = &scene->tiles[i];
        bool selected = i == scene->selected && t->enabled;
        uint32_t color = t->enabled ? tint(t->agent, t->state) : p->edge;
        uint32_t panel = selected ? agent_theme_mix(color, p->panel, 29) : p->panel;
        rect(l, x, 49, 150, 150, selected ? color : p->edge, 8);
        rect(l, x + 1, 50, 148, 148, panel, 7);
        if (!t->enabled) {
            block(l, x + 47, 150, 56, 2, p->edge);
            block(l, x + 61, 139, 28, 3, p->edge);
            block(l, x + 73, 115, 4, 25, p->edge);
            block(l, x + 53, 93, 44, 28, p->edge);
            block(l, x + 56, 96, 38, 22, p->panel);
            block(l, x + 67, 106, 16, 2, p->edge);
            label(l, x, 161, 150, &agent_font_16, p->muted, C, "空工位");
            continue;
        }
        block(l, x + 10, 65, 6, 6, color);
        fitted(v, l, x + 22, 55, 106, selected ? color : PAPER, L, t->title);
        if (selected) {
            for (int j = 0; j < 4; ++j) block(l, x + 128 + j, 65 + j * 2, 10 - j * 2, 2, color);
        }
        for (int j = 0; j < 5; ++j) {
            block(l, x + 16 + j * 29, 91, 1, 46, agent_theme_mix(p->edge, panel, 78));
            block(l, x + 19, 88 + j * 14, 111, 1, agent_theme_mix(p->edge, panel, 78));
        }
        block(l, x + 23, 155, 104, 2, agent_theme_mix(color, panel, 110));
        block(l, x + 40, 159, 70, 2, p->edge);
        sprite(v, l, i, x + 43, 77);
        if (i && t->state == AGENT_DONE) {
            check(l, x + 34, 174, MINT);
            label(l, x + 57, 167, 78, &agent_font_16, MINT, L, "已返回");
        } else {
            fitted(v, l, x + 10, 167, 71, color, L,
                   t->state == AGENT_WAITING ? "待确认" : t->state == AGENT_ERROR ? "出错" :
                   t->tool[0] ? t->tool : agent_state_short(t->state));
            unsigned sec = v->counters[i];
            if (sec >= 6000) snprintf(text, sizeof(text), "%uh%02u", sec / 3600, sec / 60 % 60);
            else snprintf(text, sizeof(text), "%02u:%02u", sec / 60, sec % 60);
            label(l, x + 80, 167, 61, &agent_font_16, DIM, R, text);
        }
    }
    const tile_t *slot = &scene->tiles[scene->selected];
    uint32_t color = tint(slot->agent, slot->state);
    rect(l, 10, 207, 460, 56, p->panel, 7);
    block(l, 10, 218, 3, 34, color);
    fitted(v, l, 24, 210, 152, color, L, slot->tool[0] ? slot->tool : slot->title);
    project_label(v, l, 189, 210, 265, DIM, R, scene->title);
    fitted(v, l, 24, 233, 431, PAPER, L, slot->detail[0] ? slot->detail : "暂无工具调用");
}

static void draw_context(desk_views_t *v, lv_layer_t *l)
{
    const scene_t *s = &v->scene;
    const agent_theme_t *p = agent_theme_palette(s->theme, AGENT_CLAUDE);
    block(l, 0, 0, 480, 272, p->background);
    block(l, 16, 16, 5, 16, CORAL);
    box_text(l, 30, 8, 96, 32, &agent_font_16, PAPER, L, "上下文");
    project_label(v, l, 111, 15, 266, DIM, R, s->title);
    controls(v, l, "返回", false);
    const agent_context_t *c = &s->context;
    unsigned value = c->count ? c->samples[c->count - 1] : 0;
    uint32_t color = value >= 90 ? RED : value >= 75 ? GOLD : CORAL;
    char text[64];
    rect(l, 13, 51, 454, 83, p->panel, 9);
    label(l, 26, 66, 219, &agent_font_16, PAPER, L, c->compacting ? "正在压缩上下文" : "当前会话已用");
    if (c->count) snprintf(text, sizeof(text), "%u%%", value);
    else strcpy(text, "--");
    label(l, 257, 56, 197, &agent_font_24, color, R, text);
    for (int i = 0; i < 24; ++i) {
        int x = 26 + i * 18;
        block(l, x, 102, 14, 15, p->edge);
        int w = ((int)value * 24 - i * 100) * 14 / 100;
        block(l, x, 102, LV_MIN(14, w), 15, color);
    }
    rect(l, 13, 143, 216, 117, p->panel, 9);
    label(l, 26, 151, 188, &agent_font_16, PAPER, L, "最近变化");
    block(l, 26, 242, 190, 1, p->edge);
    block(l, 26, 213, 190, 1, p->edge);
    for (int i = 0; i < c->count; ++i) {
        int x = 27 + (AGENT_CONTEXT_SAMPLES - c->count + i) * 16;
        int height = 2 + c->samples[i] * 55 / 100;
        block(l, x, 242 - height, 12, height, i == c->count - 1 ? color :
              agent_theme_mix(CORAL, p->panel, i && c->samples[i] < c->samples[i-1] ? 210 : 108));
    }
    rect(l, 238, 143, 229, 117, p->panel, 9);
    label(l, 252, 151, 199, &agent_font_16, PAPER, L, "上次压缩");
    if (c->has_before) {
        snprintf(text, sizeof(text), "%u%%", c->before);
        label(l, 252, 181, 73, &agent_font_24, DIM, L, text);
        label(l, 324, 181, 36, &agent_font_24, DIM, C, "→");
        if (c->has_after) snprintf(text, sizeof(text), "%u%%", c->after);
        else strcpy(text, "--");
        label(l, 366, 181, 86, &agent_font_24, MINT, R, text);
        if (c->has_after && c->before > c->after)
            snprintf(text, sizeof(text), "减少 %u 个百分点", c->before - c->after);
        else strcpy(text, c->has_after ? "压缩前后已用比例" : "等待新的采样");
        label(l, 252, 222, 203, &agent_font_16, DIM, L, text);
    } else {
        label(l, 252, 191, 201, &agent_font_16, DIM, L, c->compacting ? "等待压缩完成" : "还没有压缩记录");
    }
}

static void pine(lv_layer_t *l, int x, int y, int unit, uint32_t color)
{
    block(l, x - unit, y - unit * 15, 2 * unit, unit * 15, color);
    for (int j = 0; j < 3; ++j) {
        int half = unit * (j + 2), top = y - unit * (13 - j * 4);
        block(l, x - half, top, 2 * half, unit * 2, color);
        block(l, x - half - unit, top + 2 * unit, 2 * (half + unit), unit, color);
    }
}

/* Dusk over the water. The cabin stays lit in both away and review modes. */
static void lake(lv_layer_t *l, int h)
{
    if (!intersects(l, 0, 0, 480, h)) return;
    bool large = h > 100;
    int mx = large ? 356 : 253, my = large ? 15 : 7;
    sky(l, h, mx, my, true);
    int water = h * 4 / 5;
    for (int x = 222; x < 480; x += 6) {
        int y = water - LV_MAX(0, 22 - LV_ABS(292 - x) / 2) - LV_MAX(0, 28 - LV_ABS(405 - x) / 2);
        y -= (x / 6 * 7 % 3) * 2 + 3;
        block(l, x, y, 6, water - y, 0x69476D);
    }
    block(l, 194, water, 286, h - water, 0x4C416B);
    for (int i = 0; i < 8; ++i) {
        int y = water + 1 + i * 4, x = mx - 1 + 6 * (i % 3);
        if (y + 2 > h) break;
        block(l, x, y, 32 - i * 2, 2, i % 2 ? 0xF6A38B : 0xD58186);
        block(l, x - 29 - i * 7, y, 17, 2, 0x93668A);
        block(l, x + 43, y, 18, 2, 0x795E85);
    }
    for (int i = 0; i < 11; ++i) {
        int x = 306 + i * 16, hill = i * 3 + (i % 3) * 2;
        block(l, x, water + 6 - hill, 16, h - water + hill - 6, 0x2F294A);
        if (i > 3 && i % 2) pine(l, x + 4, water - hill + 9, large ? 2 : 1, 0x302745);
    }
    int x = large ? 286 : 329, y = water - 2;
    block(l, x - 19, y, 99, 5, 0x1F1D39);
    block(l, x - 9, y + 5, 54, 3, 0x282044);
    block(l, x + 3, y - 14, 33, 14, 0x352445);
    block(l, x + 5, y - 12, 29, 12, 0x75405B);
    block(l, x + 24, y - 25, 5, 9, 0x322441);
    block(l, x + 24, y - 31, 6, 3, 0xA76E90);
    block(l, x + 28, y - 37, 9, 3, 0x755680);
    for (int i = 0; i < 6; ++i) {
        block(l, x - 1 + 3 * i, y - 16 - 2 * i, 41 - i * 6, 3, 0x241D3C);
        block(l, x + 3 * i, y - 16 - 2 * i, 4, 2, 0xF99472);
    }
    block(l, x + 9, y - 10, 8, 10, 0x271B37);
    block(l, x + 22, y - 10, 9, 7, 0xFFC776);
    block(l, x + 26, y - 10, 1, 7, 0x7F4252);
    block(l, x + 11, y - 8, 4, 4, 0xFFE099);
    pine(l, x - 7, y, large ? 2 : 1, 0x241F3B);
    pine(l, x + 47, y, 2, 0x261F3C);
    for (int i = 0; i < 6; ++i) {
        block(l, 0, h - 10 + i * 2, 219 + i * 11, 2, 0x17182E);
        block(l, 406 - i * 10, h - 12 + i * 2, 134, 2, 0x17182E);
    }
    for (int i = 0; i < 4; ++i) pine(l, 425 + i * 19, h - 5, 1 + i % 2, 0x17182E);
    /* A tree-lined shore frames the clock without covering the reflection. */
    for (int i = 0; i < 8; ++i) {
        int x0 = 149 + i * 10;
        int bank = water - 20 + i * 4;
        block(l, x0, bank, 10, h - bank, i < 4 ? 0x1B1C39 : 0x25213D);
    }
    block(l, 0, water - 18, 160, h - water + 18, 0x191B39);
    block(l, 0, h - 9, 220, 9, 0x17182E);
    if (large) {
        pine(l, 172, water - 6, 2, 0x242041);
        pine(l, 192, water + 4, 3, 0x1E1C39);
        block(l, 180, h - 9, 77, 5, 0x10142A);
        block(l, 193, h - 9, 59, 2, 0xC98382);
    } else {
        pine(l, 209, water + 4, 1, 0x25213D);
        pine(l, 220, water + 8, 2, 0x25213D);
        pine(l, 234, water + 11, 1, 0x17182E);
    }
}

static void icon(lv_layer_t *l, int x, int y, int kind)
{
    static const uint32_t colors[] = {GOLD, RED, MINT};
    uint32_t color = colors[kind];
    rect(l, x, y, 32, 32, agent_theme_mix(color, 0x242139, 48), 9);
    if (kind == REVIEW_WAIT) {
        block(l, x + 7, y + 7, 18, 13, color);
        block(l, x + 10, y + 19, 4, 4, color);
        block(l, x + 10, y + 23, 2, 2, color);
        for (int i = 0; i < 3; ++i) block(l, x + 10 + i * 5, y + 12, 2, 3, INK);
    } else if (kind == REVIEW_ERROR) {
        for (int i = 0; i < 7; ++i) {
            block(l, x + 8 + i * 2, y + 8 + i * 2, 4, 4, color);
            block(l, x + 20 - i * 2, y + 8 + i * 2, 4, 4, color);
        }
    } else check(l, x + 8, y + 10, color);
}

static void draw_away(desk_views_t *v, lv_layer_t *l)
{
    enum {
        MARGIN = 14, GAP = 10, CARD_W = (480 - 2 * MARGIN - 2 * GAP) / 3,
        CARD_H = 54, CARD_Y = 150, BUTTON_Y = 215, BUTTON_H = 45
    };
    static const char *const titles[] = {"待确认", "出错", "已结束"};
    char text[64], elapsed[48];
    block(l, 0, 0, 480, 272, 0x151529);
    lake(l, 142);
    block(l, 20, 20, 7, 7, MINT);
    box_text(l, 36, 11, 80, 25, &agent_font_16, PAPER, L, "离席中");
    pixel_time(l, 19, 43, 6, v->minute, 0xFFF1DA);
    duration_text(elapsed, v->review.duration);
    snprintf(text, sizeof(text), "已离开 %s", elapsed);
    box_text(l, 20, 98, 184, 24, &agent_font_16, 0xCEC9EA, L, text);
    sprite(v, l, 0, 193, 61);
    for (int i = 0; i < 3; ++i) {
        int x = MARGIN + i * (CARD_W + GAP);
        rect(l, x, CARD_Y, CARD_W, CARD_H, 0x22223C, 9);
        icon(l, x + 10, CARD_Y + (CARD_H - 32) / 2, i);
        box_text(l, x + 44, CARD_Y, CARD_W - 88, CARD_H, &agent_font_16, 0xD7D5ED, C, titles[i]);
        snprintf(text, sizeof(text), "%u", v->scene.counts[i]);
        box_text(l, x + CARD_W - 42, CARD_Y, 32, CARD_H, &agent_font_24, PAPER, C, text);
    }
    caption(l, MARGIN, BUTTON_Y, 480 - 2 * MARGIN, BUTTON_H, 0xFBC291, 10,
            &agent_font_16, 0x291B2D, "我回来了 · 查看回顾");
    chevron(l, 412, BUTTON_Y, 40, BUTTON_H, 0x5B3640, true);
}

enum { ROW_Y = 94, ROW_H = 52, ROW_STEP = 58, TIME_X = 340, TIME_W = 90, TIME_H = 24 };

static void draw_review(desk_views_t *v, lv_layer_t *l)
{
    static const char *const statuses[] = {"待确认", "出错", "已结束"};
    static const uint32_t colors[] = {GOLD, RED, MINT};
    static const uint32_t fills[] = {0x332B31, 0x302335, 0x1B2935};
    char text[88], elapsed[48], start[6], end[6];
    const desk_review_t *r = &v->review;
    block(l, 0, 0, 480, 272, 0x121322);
    lake(l, 87);
    box_text(l, 16, 8, 104, 32, &agent_font_24, PAPER, L, "离席回顾");
    if (r->count) {
        bool priority = r->totals[REVIEW_WAIT] != 0;
        if (priority) snprintf(text, sizeof(text), "%u 待确认", r->totals[REVIEW_WAIT]);
        else snprintf(text, sizeof(text), "%u 会话", r->count);
        caption(l, 124, 13, 70, 22, priority ? 0x483944 : 0x343154, 6,
                &agent_font_12, priority ? GOLD : 0xD9D6FC, text);
    }
    duration_text(elapsed, r->duration);
    time_text(start, r->start_minute);
    time_text(end, r->end_minute);
    box_text(l, 16, 44, 164, 24, &agent_font_16, GOLD, L, elapsed);
    int left = 28 + lv_text_get_width(elapsed, (uint32_t)strlen(elapsed), &agent_font_16, 0);
    if (r->start_minute >= 0 && r->end_minute >= 0) {
        snprintf(text, sizeof(text), "%s → %s", start, end);
        box_text(l, left, 44, 138, 24, &agent_font_16, 0xECE1F0, L, text);
    }
    controls(v, l, "完成", true);
    if (!r->count) {
        for (int i = 0; i < 12; ++i) {
            int x = i < 6 ? 95 + i * 17 : 196 + i * 17;
            int y = 114 + i * 31 % 57;
            block(l, x, y, 3, 3, i % 2 ? 0x7572A0 : 0x44446A);
            if (i == 4 || i == 7) {
                block(l, x - 2, y, 7, 3, 0x827BAD);
                block(l, x, y - 2, 3, 7, 0xBBAED0);
            }
        }
        block(l, 197, 177, 86, 2, 0x403B60);
        block(l, 217, 181, 46, 2, 0x292541);
        sprite(v, l, 0, 207, 101);
        box_text(l, 12, 194, 456, 30, &agent_font_16, PAPER, C, "离席期间一切安静");
        box_text(l, 12, 224, 456, 30, &agent_font_16, DIM, C, "没有待确认、出错或新结束的会话");
        return;
    }
    int n = LV_MIN(3, (int)r->count - v->index * 3);
    for (int i = 0; i < n; ++i) {
        const tile_t *tile = &v->scene.tiles[i];
        int y = ROW_Y + i * ROW_STEP;
        if (!intersects(l, 12, y - 6, 456, ROW_H + 12)) continue;
        int kind = tile->state == AGENT_WAITING ? REVIEW_WAIT :
                   tile->state == AGENT_ERROR ? REVIEW_ERROR : REVIEW_DONE;
        uint32_t color = colors[kind];
        rect(l, 12, y, 456, ROW_H, fills[kind], 9);
        if (i > 0) block(l, 37, y - 6, 2, 16, 0x534B65);
        if (i + 1 < n) block(l, 37, y + 42, 2, 10, 0x534B65);
        icon(l, 22, y + (ROW_H - 32) / 2, kind);
        int title_y = y + (tile->detail[0] ? 5 : (ROW_H - 20) / 2);
        char line[176];
        if (intersects(l, 65, title_y, 194, 20)) {
            agent_ui_fit_project_name(line, sizeof(line), tile->title, 194);
            box_text(l, 65, title_y, 194, 20, v->host.font, PAPER, L, line);
        }
        if (tile->detail[0] && intersects(l, 65, y + 27, 266, 20)) {
            agent_ui_fit_text(line, sizeof(line), tile->detail, 266, v->host.font);
            box_text(l, 65, y + 27, 266, 20, v->host.font, 0xC6BED3, L, line);
        }
        caption(l, 267, title_y, 65, 20, agent_theme_mix(color, fills[kind], 28), 6,
                &agent_font_12, color, statuses[kind]);
        if (v->counters[i]) snprintf(text, sizeof(text), "剩 %u 秒", (unsigned)v->counters[i]);
        else if (tile->minute >= 0) time_text(text, tile->minute);
        else strcpy(text, "--:--");
        box_text(l, TIME_X, y + (ROW_H - TIME_H) / 2, TIME_W, TIME_H, &agent_font_16,
                 v->counters[i] ? GOLD : DIM, C, text);
        if (tile->enabled) chevron(l, 435, y, 21, ROW_H, color, true);
    }
    if (n < 3) {
        snprintf(text, sizeof(text), "%u 待确认    ·    %u 出错    ·    %u 已结束",
                 r->totals[0], r->totals[1], r->totals[2]);
        int top = ROW_Y + (n - 1) * ROW_STEP + ROW_H;
        box_text(l, 15, top, 450, 272 - top, &agent_font_16, DIM, C, text);
    }
}

static void draw(lv_event_t *event)
{
    desk_views_t *v = lv_event_get_user_data(event);
    lv_layer_t *layer = lv_event_get_layer(event);
    switch (v->page) {
    case DESK_TEAM: draw_team(v, layer); break;
    case DESK_CITY: draw_city(v, layer); break;
    case DESK_CONTEXT: draw_context(v, layer); break;
    case DESK_AWAY: draw_away(v, layer); break;
    case DESK_REVIEW: draw_review(v, layer); break;
    default: break;
    }
}

static void invalidate(desk_views_t *v, int x, int y, int w, int h)
{
    lv_area_t area = {x, y, x + w - 1, y + h - 1};
    lv_obj_invalidate_area(v->surface, &area);
}

static void pose(desk_views_t *v, int index, int x, int y, bool reset)
{
    const tile_t *tile = &v->scene.tiles[index];
    if (!tile->enabled) return;
    desk_sprites_t *sprites = v->host.sprites;
    agent_pixel_render_grid(sprites->grid, tile->agent, tile->state, v->frame + index * 3, tile->skin);
    int left = DESK_SPRITE_W, right = -1, top = DESK_SPRITE_H, bottom = -1;
    for (int j = 0; j < AGENT_PIXEL_ROWS; ++j) {
        for (int i = 0; i < AGENT_PIXEL_COLUMNS; ++i) {
            uint32_t color = sprites->grid[j * AGENT_PIXEL_COLUMNS + i];
            uint32_t *cell = sprites->pixels[index] + 2 * (j * DESK_SPRITE_W + i);
            if (!reset && cell[0] == color) continue;
            cell[0] = cell[1] = cell[DESK_SPRITE_W] = cell[DESK_SPRITE_W + 1] = color;
            left = LV_MIN(left, i * 2);
            top = LV_MIN(top, j * 2);
            right = LV_MAX(right, i * 2 + 1);
            bottom = j * 2 + 1;
        }
    }
    if (!reset && right >= left) invalidate(v, x + left, y + top, right - left + 1, bottom - top + 1);
}

static size_t position(const agent_model_t *model, const char *id, agent_kind_t agent)
{
    for (size_t i = 0; i < agent_model_session_count(model); ++i) {
        const agent_session_t *s = &model->sessions[i];
        if (s->agent == agent && !strcmp(s->session_id, id)) return i;
    }
    return AGENT_SESSION_LIMIT;
}

static void paginate(desk_views_t *v, int count, int per_page)
{
    int pages = LV_MAX(1, (count + per_page - 1) / per_page);
    v->index = (uint8_t)LV_MIN((int)v->index, pages - 1);
    v->next.pages = (uint8_t)pages;
    v->next.page = v->index;
}

static void project(desk_views_t *v, tile_t *tile, const char *name)
{
    const agent_model_t *model = v->host.model;
    if (!name[0]) name = agent_provider_name(tile->agent);
    for (size_t i = 0; i < agent_model_session_count(model); ++i) {
        const agent_session_t *s = &model->sessions[i];
        size_t len = strlen(tile->id);
        if (s->agent == tile->agent && len >= 4 && strcmp(s->session_id, tile->id) && !strcmp(s->project, name)) {
            snprintf(tile->title, sizeof(tile->title), "%s · %s", name, tile->id + len - 4);
            return;
        }
    }
    agent_utf8_copy(tile->title, sizeof(tile->title), name);
}

static void city_scene(desk_views_t *v)
{
    const agent_model_t *model = v->host.model;
    uint8_t order[AGENT_SESSION_LIMIT];
    int n = 0;
    for (int pass = 0; pass < (v->hide_offline ? 1 : 2); ++pass) {
        for (size_t i = 0; i < agent_model_session_count(model); ++i) {
            const agent_session_t *s = &model->sessions[i];
            if (!s->session_id[0] || !strncmp(s->session_id, "offline-", 8) || s->connected != (pass == 0)) continue;
            if (s->connected) {
                if (s->state == AGENT_WAITING || v->host.request(v->host.owner, s)) ++v->next.counts[1];
                else if (agent_session_running(s)) ++v->next.counts[0];
                else if (s->state == AGENT_ERROR) ++v->next.counts[2];
            }
            if (v->initial && model->selected == i && s->connected) v->index = (uint8_t)(n / 3);
            order[n++] = (uint8_t)i;
        }
    }
    paginate(v, n, 3);
    for (int i = 0; i < 3 && v->index * 3 + i < n; ++i) {
        const agent_session_t *s = &model->sessions[order[v->index * 3 + i]];
        tile_t *t = &v->next.tiles[i];
        t->state = v->host.request(v->host.owner, s) ? AGENT_WAITING : s->state;
        t->agent = s->agent;
        t->skin = v->next.theme;
        t->enabled = s->connected;
        strcpy(t->id, s->session_id);
        project(v, t, s->project);
    }
}

/* Stable seats keep a character's appearance when a teammate returns and
 * the bridge moves running work ahead of completed work. */
static int worker_seat(desk_views_t *v, const agent_session_t *s, const char *id)
{
    int available = 0;
    for (int i = AGENT_WORKER_LIMIT - 1; i >= 0; --i) {
        if (!strcmp(v->seats[i], id)) return i;
        bool present = false;
        if (v->seats[i][0]) {
            for (int j = 0; j < s->worker_count; ++j)
                if (!strcmp(v->seats[i], s->workers[j].id)) present = true;
        }
        if (!present) available = i;
    }
    strcpy(v->seats[available], id);
    return available;
}

static void team_scene(desk_views_t *v, const agent_session_t *s, uint32_t counters[3])
{
    scene_t *scene = &v->next;
    tile_t *main = &scene->tiles[0];
    main->agent = s->agent;
    main->skin = scene->theme;
    main->state = v->host.request(v->host.owner, s) ? AGENT_WAITING : s->state;
    main->enabled = true;
    strcpy(main->title, "主会话");
    strcpy(main->id, s->session_id);
    strcpy(main->tool, s->last_tool);
    agent_utf8_copy(main->detail, sizeof(main->detail), s->detail);
    counters[0] = (uint32_t)(agent_session_elapsed(s, v->now) / 1000);
    if (v->initial && s->worker_count) strcpy(v->worker, s->workers[0].id);
    for (uint8_t j = 0; j < s->worker_count; ++j) {
        const agent_worker_t *w = &s->workers[j];
        ++scene->counts[w->state == AGENT_DONE];
        if (!strcmp(w->id, v->worker)) {
            v->index = j / 2;
            scene->selected = 1 + j % 2;
        }
    }
    paginate(v, s->worker_count, 2);
    for (int i = 0; i < 2 && v->index * 2 + i < s->worker_count; ++i) {
        int j = v->index * 2 + i;
        const agent_worker_t *w = &s->workers[j];
        tile_t *t = &scene->tiles[1 + i];
        t->enabled = true;
        t->agent = AGENT_CLAUDE;
        int seat = worker_seat(v, s, w->id);
        t->skin = (agent_theme_id_t)((scene->theme + 1 + seat % (AGENT_THEME_COUNT - 1)) % AGENT_THEME_COUNT);
        t->state = w->state;
        strcpy(t->id, w->id);
        strcpy(t->title, w->role);
        for (int k = 0; k < s->worker_count; ++k)
            if (j != k && !strcmp(w->role, s->workers[k].role)) {
                snprintf(t->title, sizeof(t->title), "#%d %s", seat + 1, w->role);
                break;
            }
        strcpy(t->tool, w->tool);
        strcpy(t->detail, w->preview);
        counters[1 + i] = w->elapsed_seconds;
        if (t->state != AGENT_DONE && v->now > s->anchor_ms)
            counters[1 + i] += (uint32_t)((v->now - s->anchor_ms) / 1000);
    }
}

static void review_scene(desk_views_t *v, uint32_t counters[3])
{
    desk_review_t *r = &v->review;
    desk_review_update(r, v->host.model, v->now, v->minute, v->host.request, v->host.owner);
    memcpy(v->next.counts, r->totals, sizeof(r->totals));
    if (v->page == DESK_AWAY || !r->count) {
        tile_t *t = &v->next.tiles[0];
        t->enabled = true;
        t->skin = v->next.theme;
        t->agent = AGENT_CLAUDE;
        t->state = r->totals[REVIEW_WAIT] ? AGENT_WAITING : AGENT_IDLE;
        v->index = 0;
        if (v->page == DESK_AWAY) counters[0] = (uint32_t)(r->duration / (r->duration < 60000 ? 1000 : 60000));
        return;
    }
    paginate(v, r->count, 3);
    for (int i = 0; i < 3 && v->index * 3 + i < r->count; ++i) {
        const review_entry_t *row = &r->entries[r->order[v->index * 3 + i]];
        tile_t *t = &v->next.tiles[i];
        t->enabled = row->live;
        t->state = row->kind == REVIEW_WAIT ? AGENT_WAITING : row->kind == REVIEW_ERROR ? AGENT_ERROR : AGENT_DONE;
        t->agent = row->agent;
        t->minute = row->minute;
        strcpy(t->id, row->id);
        project(v, t, row->project);
        strcpy(t->detail, row->line);
        if (row->expires > v->now) counters[i] = (uint32_t)((row->expires - v->now + 999) / 1000);
    }
}

static void close_view(desk_views_t *v, size_t selected)
{
    v->page = DESK_HOME;
    lv_obj_add_flag(v->surface, LV_OBJ_FLAG_HIDDEN);
    v->host.leave(v->host.owner, selected);
}

void desk_views_update(desk_views_t *v, uint64_t now, int minute, const char *date, agent_theme_id_t theme)
{
    if (!v || v->page == DESK_HOME) return;
    bool time_changed = v->minute != minute || strcmp(v->date, date);
    v->minute = minute;
    v->now = now;
    if (date != v->date) agent_utf8_copy(v->date, sizeof(v->date), date);
    memset(&v->next, 0, sizeof(v->next));
    v->next.theme = theme;
    uint32_t counters[3] = {0};
    if (v->page == DESK_TEAM || v->page == DESK_CONTEXT) {
        size_t idx = position(v->host.model, v->parent, AGENT_CLAUDE);
        const agent_session_t *s = idx < AGENT_SESSION_LIMIT ? &v->host.model->sessions[idx] : NULL;
        if (!s || !s->connected || (v->page == DESK_TEAM && !s->worker_count) ||
            (v->page == DESK_CONTEXT && !s->context.count && !s->context.compacting)) {
            close_view(v, idx);
            return;
        }
        strcpy(v->next.title, s->project);
        if (v->page == DESK_TEAM) team_scene(v, s, counters);
        else v->next.context = s->context;
    } else if (v->page == DESK_CITY) city_scene(v);
    else review_scene(v, counters);

    bool changed = v->initial || memcmp(&v->scene, &v->next, sizeof(v->scene));
    if (changed) {
        v->scene = v->next;
        ++v->revision;
        lv_obj_invalidate(v->surface);
    } else {
        if (time_changed && (v->page == DESK_CITY || v->page == DESK_AWAY)) invalidate(v, 14, 10, 170, 84);
        for (int i = 0; i < 3; ++i) {
            if (counters[i] == v->counters[i]) continue;
            if (v->page == DESK_TEAM) invalidate(v, 89 + i * 155, 167, 63, 27);
            if (v->page == DESK_REVIEW)
                invalidate(v, TIME_X, ROW_Y + i * ROW_STEP + (ROW_H - TIME_H) / 2, TIME_W, TIME_H);
            if (v->page == DESK_AWAY) invalidate(v, 18, 98, 188, 28);
        }
    }
    memcpy(v->counters, counters, sizeof(counters));
    uint64_t frame = now / (v->page == DESK_TEAM ? 210 : 360);
    if (changed || v->frame != frame) {
        v->frame = frame;
        if (v->page == DESK_TEAM || v->page == DESK_CITY) {
            for (int i = 0; i < 3; ++i) {
                if (v->page == DESK_TEAM) pose(v, i, 53 + i * 155, 77, changed);
                else pose(v, i, 52 + i * 156, 141, changed);
            }
        } else if (v->page == DESK_AWAY) pose(v, 0, 193, 61, changed);
        else if (v->page == DESK_REVIEW && !v->review.count) pose(v, 0, 207, 101, changed);
    }
    v->initial = false;
}

static void refresh(desk_views_t *v)
{
    desk_views_update(v, v->now, v->minute, v->date, v->scene.theme);
}

static void turn_page(desk_views_t *v, bool forward)
{
    if (v->scene.pages < 2) return;
    v->index = (uint8_t)((v->index + (forward ? 1 : v->scene.pages - 1)) % v->scene.pages);
    if (v->page == DESK_TEAM) {
        size_t pos = position(v->host.model, v->parent, AGENT_CLAUDE);
        if (pos == AGENT_SESSION_LIMIT) return;
        const agent_session_t *s = &v->host.model->sessions[pos];
        if (v->index * 2 >= s->worker_count) return;
        strcpy(v->worker, s->workers[v->index * 2].id);
    }
    refresh(v);
}

void desk_views_back(desk_views_t *v)
{
    if (!v || v->page == DESK_HOME) return;
    if (v->page == DESK_AWAY) {
        desk_review_update(&v->review, v->host.model, v->now, v->minute, v->host.request, v->host.owner);
        v->review.frozen = true;
        v->page = DESK_REVIEW;
        v->initial = true;
        refresh(v);
        return;
    }
    if (v->page == DESK_REVIEW) memset(&v->review, 0, sizeof(v->review));
    close_view(v, AGENT_SESSION_LIMIT);
}

static void input(lv_event_t *event)
{
    desk_views_t *v = lv_event_get_user_data(event);
    lv_indev_t *indev = lv_event_get_indev(event);
    if (v->page == DESK_HOME || !indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) {
        v->press = p;
        v->pressed_revision = v->revision;
        return;
    }
    int dx = p.x - v->press.x, dy = p.y - v->press.y;
    if (LV_ABS(dx) >= 24 || LV_ABS(dy) >= 24) {
        if (LV_ABS(dx) > LV_ABS(dy)) turn_page(v, dx < 0);
        return;
    }
    if (v->page == DESK_AWAY) {
        if (p.y >= 208 && v->press.y >= 208) desk_views_back(v);
        return;
    }
    if (p.y < 48 && v->press.y < 48) {
        if (p.x >= 394) desk_views_back(v);
        else if (p.x >= 290) turn_page(v, p.x >= 343);
        return;
    }
    if (v->pressed_revision != v->revision) return;
    int slot = -1;
    if (v->page == DESK_TEAM && p.y >= 49 && p.y < 199 && p.x >= 10) {
        slot = (p.x - 10) / 155;
        if (slot > 2 || !v->scene.tiles[slot].enabled) return;
        if (slot) strcpy(v->worker, v->scene.tiles[slot].id);
        else v->worker[0] = '\0';
        refresh(v);
        return;
    }
    if (v->page == DESK_CITY && p.y >= 104 && p.x >= 10) slot = (p.x - 10) / 156;
    if (v->page == DESK_REVIEW && p.y >= ROW_Y && v->review.count) slot = (p.y - ROW_Y) / ROW_STEP;
    if (slot < 0 || slot > 2) return;
    /* Re-check after a possible live update between touch down and release.
     * Navigation only selects a session, never answers or grants permission. */
    refresh(v);
    if (v->pressed_revision != v->revision || v->page == DESK_HOME) return;
    const tile_t *tile = &v->scene.tiles[slot];
    if (!tile->enabled) return;
    size_t index = position(v->host.model, tile->id, tile->agent);
    if (index < AGENT_SESSION_LIMIT && v->host.model->sessions[index].connected) close_view(v, index);
}

desk_views_t *desk_views_create(lv_obj_t *parent, const desk_host_t *host)
{
    desk_views_t *v = lv_malloc_zeroed(sizeof(*v));
    if (!v) return NULL;
    v->host = *host;
    v->surface = lv_obj_create(parent);
    lv_obj_remove_style_all(v->surface);
    lv_obj_set_size(v->surface, 480, 272);
    lv_obj_remove_flag(v->surface, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(v->surface, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(v->surface, draw, LV_EVENT_DRAW_MAIN, v);
    lv_obj_add_event_cb(v->surface, input, LV_EVENT_PRESSED, v);
    lv_obj_add_event_cb(v->surface, input, LV_EVENT_RELEASED, v);
    for (unsigned i = 0; i < 3; ++i) {
        lv_image_dsc_t *img = &v->images[i];
        img->header.magic = LV_IMAGE_HEADER_MAGIC;
        img->header.cf = LV_COLOR_FORMAT_ARGB8888;
        img->header.w = DESK_SPRITE_W;
        img->header.h = DESK_SPRITE_H;
        img->header.stride = 4 * DESK_SPRITE_W;
        img->data_size = sizeof(host->sprites->pixels[i]);
        img->data = (const uint8_t *)host->sprites->pixels[i];
    }
    return v;
}

desk_page_t desk_views_page(const desk_views_t *v)
{
    return v ? v->page : DESK_HOME;
}

bool desk_views_has_review(const desk_views_t *v)
{
    return v && v->review.frozen;
}

void desk_views_open(desk_views_t *v, desk_page_t page, uint64_t now, int minute, bool hide_offline)
{
    if (!v || page == DESK_HOME) return;
    v->hide_offline = hide_offline;
    v->page = page;
    v->index = 0;
    v->initial = true;
    v->worker[0] = '\0';
    if (page == DESK_TEAM) memset(v->seats, 0, sizeof(v->seats));
    if (page == DESK_AWAY) desk_review_begin(&v->review, v->host.model, now, minute);
    if (page == DESK_TEAM || page == DESK_CONTEXT)
        strcpy(v->parent, v->host.model->sessions[v->host.model->selected].session_id);
    lv_obj_remove_flag(v->surface, LV_OBJ_FLAG_HIDDEN);
}

void desk_views_destroy(desk_views_t *v)
{
    if (!v) return;
    lv_obj_delete(v->surface);
    for (unsigned i = 0; i < 3; ++i) lv_image_cache_drop(&v->images[i]);
    lv_free(v);
}
