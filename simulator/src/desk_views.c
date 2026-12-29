#include "desk_views.h"
#include "desk_draft.h"
#include "agent_ui.h"
#include "utf8.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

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

typedef enum { CITY_NIGHT, CITY_MORNING, CITY_NOON, CITY_AFTERNOON } city_phase_t;

/* Minutes already reflect the host's local clock, including UTC offset.
 * Keep the moonlit scene and --:-- while waiting for the first time sync. */
static city_phase_t city_phase(int minute)
{
    if (minute < 6 * 60 || minute >= 18 * 60) return CITY_NIGHT;
    if (minute < 11 * 60) return CITY_MORNING;
    if (minute < 14 * 60) return CITY_NOON;
    return CITY_AFTERNOON;
}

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
    uint32_t log_window;
    uint8_t counts[3], pages, page, selected;
    city_phase_t phase;
    agent_theme_id_t theme;
} scene_t;

/* The inbox and the home notification are mutually exclusive. They share
 * these small portraits in PSRAM, separate from the home session sprites. */
typedef struct {
    lv_image_dsc_t image;
    uint32_t pixels[32 * 32];
} hub_portrait_t;

struct desk_views {
    lv_obj_t *surface;
    desk_host_t host;
    desk_page_t page;
    uint64_t now, frame;
    int minute;
    char date[64], parent[64], worker[25];
    agent_kind_t parent_agent;
    uint8_t index;
    char seats[AGENT_WORKER_LIMIT][25];
    bool hide_offline, initial;
    scene_t scene, next;
    uint32_t counters[3];
    lv_image_dsc_t images[3];
    lv_point_t press;
    uint32_t revision, pressed_revision;
    desk_review_t review;
    agent_hub_t hub;
    desk_hub_callback_t hub_action;
    void *hub_context;
    desk_draft_t draft;
    char chosen[AGENT_HUB_TICKET];
    char guarded[AGENT_HUB_TICKET], dismissed[AGENT_HUB_TICKET];
    uint64_t guard_until;
    hub_portrait_t portraits[AGENT_HUB_SLOTS];
    uint8_t side, toast_side, toast_frame, about;
    uint16_t continuation;
    bool expandable;
    char question[17], toast_key[17], toast_pressed[17];
    lv_obj_t *toast;
    uint64_t toast_begin;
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
static void pixel_time(lv_layer_t *layer, int x, int y, int scale, int colon_gap, int minute, uint32_t color)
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
            x += colon_gap;
            block(layer, x, y + scale * 2, scale, scale, color);
            block(layer, x, y + scale * 5, scale, scale, color);
            x += 2 * scale + colon_gap;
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

typedef struct {
    uint32_t distant, near_wall, rim, facade, trim, sill, shadow;
    uint32_t clock, text, running, waiting, error;
} street_colors_t;

static const street_colors_t street[] = {
    [CITY_NIGHT]     = {0x45345D,0x25213F,0x634773,0x1A182F,0x111122,0x524562,0x141224,
                        0xFFF3DC,0xCED4FC,MINT,GOLD,RED},
    [CITY_MORNING]   = {0xBC8D9E,0x786A8D,0xFFDCAB,0xA98587,0x473C59,0xF8CDAA,0x302A44,
                        0x3E345F,0x493653,0x10605D,0x88421F,0x972038},
    [CITY_NOON]      = {0x78B8CD,0x477D9B,0xC9F0FF,0x63849F,0x203C57,0xB9DCE3,0x172D43,
                        0x103458,0x143853,0x075749,0x79400D,0x921C32},
    [CITY_AFTERNOON] = {0xC07B77,0x805570,0xFFCC87,0x97616A,0x452F4B,0xF2AD7D,0x301F38,
                        0x472447,0x51243E,0x205344,0x692B0C,0x881832}
};

/* Opaque runs keep the sky independent of the background draw buffer.
 * Reserve the upper-right 40 pixels for the return and page controls. */
static void draw_day_sky(lv_layer_t *l, city_phase_t phase)
{
    static const uint32_t bands[][11] = {
        {0x91B9DF,0xA7C3E1,0xBFCBE3,0xD6D1E0,0xE9D4D6,0xFAD8C6,0xFFDFB5,0xFFE3A1,0xFFC58E,0xF8AA89,0xDA8D8F},
        {0x5AA6E0,0x62B4E9,0x70BFEF,0x81CBF2,0x91D5F7,0xA0DEF9,0xB6E6F9,0xC9EEFD,0xDEF6FE,0xE3FCFC,0xD4F7F3},
        {0xD78591,0xE7928B,0xF29B86,0xFFA87F,0xFFB677,0xFFC672,0xFFCF80,0xFFD994,0xFCA66D,0xE6876C,0xD5736A}
    };
    if (!intersects(l, 0, 0, 480, 149)) return;
    const uint32_t *sky_colors = bands[phase - CITY_MORNING];
    for (int i = 0; i < 11; ++i)
        block(l, 0, i * 13, 480, i == 10 ? 19 : 13, sky_colors[i]);

    bool noon = phase == CITY_NOON, morning = phase == CITY_MORNING;
    int sun_x = morning ? 327 : noon ? 370 : 426;
    int sun_y = morning ? 81 : noon ? 62 : 80;
    int scale = noon ? 2 : 3;
    if (intersects(l, 289, 40, 191, 74)) {
        static const uint8_t radii[] = {3,5,6,6,7,7,8,8};
        for (int i = 0; i < 16; ++i) {
            int radius = radii[i < 8 ? i : 15 - i] * scale;
            block(l, sun_x - radius, sun_y + (i - 8) * scale, radius * 2, scale,
                  i < 11 ? 0xFFFAD0 : morning ? 0xFFF0AB : 0xFFE782);
        }
        if (noon) {
            for (int side = -1; side <= 1; side += 2) {
                block(l, sun_x + side * 23 - 3, sun_y - 1, 6, 3, 0xFFFAD0);
                block(l, sun_x + side * 16 - 1, sun_y - 17, 3, 4, 0xFFFAD0);
                block(l, sun_x + side * 16 - 1, sun_y + 14, 3, 4, 0xFFFAD0);
            }
            block(l, sun_x - 1, sun_y + 21, 3, 6, 0xFFFAD0);
        }
    }

    /* Different silhouettes: thin dawn mist, high cumulus and low sunset streaks. */
    if (morning) {
        block(l, 354, 73, 104, 5, 0xFFF0D6);
        block(l, 373, 68, 54, 5, 0xFFF0D6);
        block(l, 385, 63, 21, 5, 0xFFF0D6);
        block(l, 396, 78, 66, 3, 0xF5C3B3);
        block(l, 257, 87, 62, 4, 0xF5BCAB);
        block(l, 281, 83, 26, 4, 0xF5BCAB);
        block(l, 314, 94, 52, 4, 0xFFC795);
    } else if (noon) {
        block(l, 395, 74, 85, 10, 0xF6FCFF);
        block(l, 407, 64, 61, 10, 0xF6FCFF);
        block(l, 421, 55, 31, 9, 0xF6FCFF);
        block(l, 429, 51, 14, 5, 0xF6FCFF);
        block(l, 391, 81, 89, 5, 0xC0E3F6);
        block(l, 441, 76, 39, 5, 0xC0E3F6);
        block(l, 255, 84, 80, 7, 0xF6FCFF);
        block(l, 268, 76, 46, 8, 0xF6FCFF);
        block(l, 280, 71, 22, 5, 0xF6FCFF);
        block(l, 305, 88, 45, 4, 0xC0E3F6);
    } else {
        block(l, 287, 71, 110, 5, 0xF19277);
        block(l, 304, 66, 60, 5, 0xF19277);
        block(l, 324, 62, 27, 4, 0xF19277);
        block(l, 300, 76, 77, 3, 0xFFE199);
        block(l, 376, 85, 43, 3, 0xF49762);
        block(l, 436, 78, 44, 4, 0xF49762);
        block(l, 402, 92, 67, 4, 0xED8561);
    }
    if (!noon) {
        for (int i = 0; i < 3; ++i) {
            int x = (morning ? 394 : 300) + i * 18;
            int y = (morning ? 54 : 55) - (i == 1 ? 8 : 2 * i);
            block(l, x, y, 4, 2, street[phase].near_wall);
            block(l, x + 4, y + 2, 4, 2, street[phase].near_wall);
            block(l, x + 8, y, 4, 2, street[phase].near_wall);
        }
    }
}

static void skyline(lv_layer_t *l, int base, int scale, int shift, city_phase_t phase)
{
    if (!intersects(l, 0, base - 38 * scale, 480, 38 * scale)) return;
    const street_colors_t *p = &street[phase];
    bool night = phase == CITY_NIGHT;
    for (int z = 0; z < 2; ++z) {
        for (int i = 0, x = -14; x < 480; ++i) {
            int n = i * i * 7 + 23 * z + i * 3 + shift;
            int h = (z ? 6 + n % 13 : 10 + n % 21) * scale;
            int w = (7 + n % 10) * scale;
            int y = base - h;
            uint32_t wall = z ? p->near_wall : p->distant;
            if (i % 3 == 1) {
                block(l, x + 4, y - 4, w / 2, 4, wall);
                block(l, x + 7, y - 8, 2, 5, wall);
                block(l, x + 7, y - 10, 2, 2, night ? 0xFBA192 : p->rim);
            }
            block(l, x, y, w, h, wall);
            int side = phase == CITY_AFTERNOON ? x + w - 4 : x + 1;
            block(l, side, y, night ? 2 : 3, h, night && z ? 0x43345A : p->rim);
            for (int j = 0; j < 5; j++) {
                int wy = y + 4 + j * 5;
                if (wy >= base - 2 || (i + j + z) % 3 == 2) continue;
                block(l, x + 4 + (j * 11 + n) % (w - 6), wy, 2, 2,
                      night ? (j % 2 ? 0xF2AC86 : 0x9594D6) : (j % 2 ? p->rim : p->near_wall));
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
    const street_colors_t *p = &street[v->scene.phase];
    bool night = v->scene.phase == CITY_NIGHT;
    uint32_t light = on ? tint(t->agent, t->state) : 0x636380;
    uint32_t wall = on ? agent_theme_mix(light, p->facade, 42) : p->near_wall;
    uint32_t edge = on ? agent_theme_mix(light, p->facade, 118) : agent_theme_mix(p->sill, p->trim, 88);
    block(l, x + 16, top - 13, 24, 16, p->trim);
    block(l, x + 18, top - 11, 20, 11, wall);
    block(l, x + 19, top - 10, 18, 2, edge);
    block(l, x + 114, top - 19, 2, 20, INK);
    block(l, x + 105, top - 15, 20, 2, INK);
    block(l, x + 113, top - 21, 4, 4, on ? light : edge);
    block(l, x, top, 148, 232 - top, p->trim);
    block(l, x + 2, top + 2, 144, 4, night ? edge : p->sill);
    block(l, x + 4, top + 8, 140, 222 - top, wall);
    if (!night) {
        int lit_side = v->scene.phase == CITY_AFTERNOON ? 140 : 4;
        block(l, x + lit_side, top + 8, 4, 223 - top, p->rim);
        block(l, x + 4, top + 8, 140, 3, p->trim);
        block(l, x + 16, top - 13, 24, 3, p->rim);
    }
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
    block(l, x + 9, 223, 130, 3, night ? edge : p->sill);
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
    city_phase_t phase = v->scene.phase;
    const street_colors_t *p = &street[phase];
    if (phase == CITY_NIGHT) sky(l, 165, 418, 53, false);
    else draw_day_sky(l, phase);
    skyline(l, 149, 2, 13, phase);
    block(l, 0, 149, 480, 123, p->shadow);
    block(l, 0, 233, 480, 2, p->sill);
    pixel_time(l, 17, 15, 6, 0, v->minute, p->clock);
    label(l, 18, 62, 170, &agent_font_16, p->text, L, v->date);
    const uint8_t *counts = v->scene.counts;
    char info[40];
    snprintf(info, sizeof(info), "%u 执行中", counts[0]);
    block(l, 187, 25, 6, 6, p->running);
    label(l, 200, 15, 93, &agent_font_16, phase == CITY_NIGHT ? PAPER : p->clock, L, info);
    snprintf(info, sizeof(info), "%u 待确认", counts[1]);
    block(l, 187, 52, 6, 6, p->waiting);
    label(l, 200, 42, 93, &agent_font_16, counts[1] ? p->waiting : p->text, L, info);
    if (counts[2]) {
        snprintf(info, sizeof(info), "%u 出错", counts[2]);
        block(l, 187, 79, 6, 6, p->error);
        label(l, 200, 69, 93, &agent_font_16, p->error, L, info);
    }
    for (int i = 0; i < 3; ++i) window(v, l, i);
    controls(v, l, "返回", true);
}

/* Settings uses the same clock glyphs and local-time palette as the full
 * views. Coordinates are relative to the tile, not the display buffer. */
static void setting_clock(lv_layer_t *l, int cx, int y, int minute)
{
    for (int side = 0; side < 2; ++side) {
        int x = cx + (side ? 4 : -46);
        rect(l, x, y + 5, 42, 40, 0x10252A, 4);
        rect(l, x, y + 3, 42, 38, 0x53968F, 4);
        rect(l, x + 2, y + 5, 38, 34, 0x194340, 3);
        block(l, x + 2, y + 21, 38, 15, 0x21534D);
        block(l, x + 5, y + 4, 32, 1, 0x9ADCCD);
        block(l, x + 2, y + 21, 38, 1, 0x122F31);
    }
    pixel_time(l, cx - 42, y + 12, 3, 4, minute, 0xB0F7DC);
}

static void setting_street(lv_layer_t *l, int cx, int y, int minute)
{
    static const uint32_t skies[][3] = {
        [CITY_NIGHT] = {0x2F3664,0x555187,0xB5798A},
        [CITY_MORNING] = {0x95BEDD,0xF4CBC2,0xFFE4AB},
        [CITY_NOON] = {0x5CA8E8,0x87D2F9,0xCDF5FF},
        [CITY_AFTERNOON] = {0xCB7A91,0xFF967D,0xFFD67E}
    };
    city_phase_t phase = city_phase(minute);
    const street_colors_t *p = &street[phase];
    const uint32_t *sky = skies[phase];
    int x = cx - 48;
    rect(l, x, y + 2, 96, 41, sky[0], 4);
    block(l, x, y + 15, 96, 13, sky[1]);
    block(l, x, y + 28, 96, 11, sky[2]);
    int sun = phase == CITY_MORNING ? 11 : 68;
    block(l, x + sun, y + 7, 14, 10, 0xFFEFBC);
    block(l, x + sun + 2, y + 5, 10, 14, 0xFFEFBC);
    if (phase == CITY_NIGHT) {
        block(l, x + sun, y + 5, 8, 8, sky[0]);
        block(l, x + 19, y + 7, 2, 6, PAPER);
        block(l, x + 17, y + 9, 6, 2, PAPER);
        block(l, x + 56, y + 5, 2, 2, PAPER);
    } else {
        int cloud = phase == CITY_MORNING ? 59 : 14;
        block(l, x + cloud + 6, y + 9, 10, 4, PAPER);
        block(l, x + cloud, y + 13, 22, 3, PAPER);
    }
    static const uint8_t heights[] = {17, 23, 14, 31, 18, 23, 13, 20};
    for (int i = 0; i < 8; ++i) {
        int left = x + 12 * i, top = y + 43 - heights[i];
        block(l, left, top, 12, heights[i], i % 2 ? p->near_wall : p->trim);
        block(l, left, top, 12, 2, p->rim);
        if (i == 3) block(l, left + 6, top - 7, 2, 7, p->trim);
        for (int k = 5; k < heights[i] - 2; k += 6) {
            block(l, left + 2, top + k, 3, 3, k == 5 || i % 3 ? GOLD : p->sill);
            block(l, left + 7, top + k, 3, 3, (i + k) % 3 ? p->sill : CORAL);
        }
    }
    block(l, x, y + 42, 96, 3, p->shadow);
}

static void setting_away(lv_layer_t *l, int cx, int y, bool review)
{
    if (review) {
        block(l, cx - 18, y + 5, 36, 40, 0xA56743);
        block(l, cx - 15, y + 8, 30, 34, 0xFFEBBE);
        block(l, cx - 8, y + 2, 16, 8, 0xE9AD55);
        for (int i = 0; i < 3; ++i) {
            block(l, cx - 11, y + 15 + 9 * i, 4, 4, 0x267868);
            block(l, cx - 3, y + 15 + 9 * i, 14, 3, 0x955643);
        }
        return;
    }
    for (int i = 0; i < 3; ++i) {
        int x = cx - 13 + i * 11, top = y + (i == 1 ? 0 : 3);
        block(l, x, top, 3, 4, 0xD3A77F);
        block(l, x - 3, top + 4, 3, 4, 0xFFDBAF);
        block(l, x, top + 8, 3, 4, 0xD3A77F);
    }
    block(l, cx - 30, y + 41, 60, 3, 0xF1B26F);
    block(l, cx - 24, y + 44, 48, 3, 0xB56449);
    block(l, cx + 15, y + 19, 10, 4, 0xFFCD8D);
    block(l, cx + 24, y + 22, 4, 10, 0xE79054);
    block(l, cx + 14, y + 31, 11, 4, 0xE79054);
    block(l, cx - 21, y + 17, 38, 17, 0xFFBF79);
    block(l, cx - 18, y + 34, 32, 4, 0xF79858);
    block(l, cx - 15, y + 38, 26, 3, 0xCA6C46);
    block(l, cx - 21, y + 17, 38, 4, 0xFFE3B2);
    block(l, cx - 17, y + 17, 30, 2, 0x8B4837);
    block(l, cx - 17, y + 24, 4, 8, 0xFFF0CC);
    block(l, cx + 11, y + 21, 6, 13, 0xF79858);
    block(l, cx - 8, y + 25, 4, 4, 0xB35640);
    block(l, cx, y + 25, 4, 4, 0xB35640);
    block(l, cx - 6, y + 28, 8, 3, 0xB35640);
    block(l, cx - 4, y + 31, 4, 2, 0xB35640);
}

void desk_draw_setting(lv_layer_t *l, const lv_area_t *a, desk_setting_t item, int minute, bool review)
{
    int cx = a->x1 + lv_area_get_width(a) / 2, top = a->y1 + 8;
    if (item < SETTING_THEME) {
        if (!intersects(l, cx - 48, top, 96, 48)) return;
        if (item == SETTING_CLOCK) setting_clock(l, cx, top, minute);
        else if (item == SETTING_STREET) setting_street(l, cx, top, minute);
        else setting_away(l, cx, top, review);
        return;
    }

    int x = a->x1 + 12, y = a->y1 + lv_area_get_height(a) / 2 - 10;
    if (!intersects(l, x, y, lv_area_get_width(a) - 12, 21)) return;
    if (item == SETTING_THEME) {
        static const uint32_t swatches[] = {BLUE, CORAL, GOLD, MINT};
        for (int i = 0; i < 4; ++i)
            block(l, x + (i % 2) * 11, y + (i / 2) * 11, 9, 9, swatches[i]);
    } else if (item == SETTING_USAGE) {
        block(l, x, y + 12, 5, 8, 0x839AE5);
        block(l, x + 7, y + 5, 5, 15, 0xB5A2FB);
        block(l, x + 14, y, 5, 20, 0xDEB7FF);
    } else {
        /* Pixel radar sweep with two concentric arcs. */
        block(l, x, y + 16, 5, 5, MINT);
        block(l, x, y + 9, 6, 3, MINT);
        block(l, x + 6, y + 12, 3, 3, MINT);
        block(l, x + 9, y + 15, 3, 6, MINT);
        block(l, x, y + 1, 8, 3, 0x5EC1AD);
        for (int i = 0; i < 3; ++i)
            block(l, x + 8 + 3 * i, y + 4 + 3 * i, 4, 4, 0x5EC1AD);
        block(l, x + 17, y + 14, 3, 7, 0x5EC1AD);
    }
    label(l, a->x2 - 17, y + 4, 10, &agent_pixel_14, DIM, C, ">");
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

desk_usage_t desk_context_usage(const agent_context_t *c, uint32_t log_window)
{
    desk_usage_t result = {.text = "--"};
    if (!c->count) return result;
    if (!c->tokens) {
        result.percent = c->samples[c->count - 1];
        snprintf(result.text, sizeof(result.text), "%u%%", result.percent);
    } else {
        /* The history samples in this format are heights relative to the
         * recent peak. Never use them as a window percentage. */
        unsigned limit = log_window == DESK_LOG_WINDOW_SMALL ? DESK_LOG_WINDOW_SMALL : DESK_LOG_WINDOW_DEFAULT;
        if (c->tokens > limit) {
            result.percent = 100;
            strcpy(result.text, ">100%");
        } else {
            unsigned rounded = (c->tokens * 100U + limit / 2U) / limit;
            result.percent = (uint8_t)LV_MAX(1U, rounded);
            if (c->tokens < limit / 100U) strcpy(result.text, "<1%");
            else snprintf(result.text, sizeof(result.text), "%u%%", rounded);
        }
    }
    return result;
}

/* Draw the track and its partially filled last cell in one pass, using
 * the existing layer rather than keeping a widget for every segment. */
void desk_draw_meter(lv_layer_t *layer, int x, int y, bool compact, unsigned percent,
                     uint32_t color, uint32_t track)
{
    int cells = compact ? 10 : 24;
    int width = compact ? 4 : 14, height = compact ? 12 : 15, gap = compact ? 2 : 4;
    int capacity = cells * width;
    int pixels = ((int)percent * capacity + 50) / 100;
    if (percent && percent < 100) pixels = LV_CLAMP(1, pixels, capacity - 1);
    for (int i = 0; i < cells; ++i, x += width + gap) {
        int filled = LV_CLAMP(0, pixels - i * width, width);
        if (filled) block(layer, x, y, filled, height, color);
        if (filled < width) block(layer, x + filled, y, width - filled, height, track);
    }
}

enum { WINDOW_X = 249, WINDOW_Y = 208, WINDOW_W = 99, WINDOW_H = 40, WINDOW_GAP = 8 };

static uint32_t log_window_at(lv_point_t p)
{
    if (p.y < WINDOW_Y || p.y >= WINDOW_Y + WINDOW_H) return 0;
    int x = p.x - WINDOW_X;
    if (x >= 0 && x < WINDOW_W) return DESK_LOG_WINDOW_SMALL;
    x -= WINDOW_W + WINDOW_GAP;
    return x >= 0 && x < WINDOW_W ? DESK_LOG_WINDOW_DEFAULT : 0;
}

static void draw_context(desk_views_t *v, lv_layer_t *l)
{
    const scene_t *s = &v->scene;
    const agent_theme_t *p = agent_theme_palette(s->theme, v->parent_agent);
    uint32_t accent = v->parent_agent == AGENT_CODEX ? BLUE : CORAL;
    block(l, 0, 0, 480, 272, p->background);
    block(l, 16, 16, 5, 16, accent);
    box_text(l, 30, 8, 96, 32, &agent_font_16, PAPER, L, "上下文");
    project_label(v, l, 111, 15, 266, DIM, R, s->title);
    controls(v, l, "返回", false);
    const agent_context_t *c = &s->context;
    desk_usage_t reading = desk_context_usage(c, s->log_window);
    unsigned value = reading.percent;
    uint32_t color = value >= 90 ? RED : value >= 75 ? GOLD : accent;
    char text[64];
    rect(l, 13, 51, 454, 83, p->panel, 9);
    label(l, 26, 66, 180, &agent_font_16, PAPER, L,
          c->compacting ? "正在压缩上下文" : !c->count ? "等待上下文采样" :
          c->tokens || v->parent_agent == AGENT_CODEX ? "当前会话估算已用" : "当前会话已用");
    if (c->tokens) {
        char used[27];
        agent_format_compact_tokens(used, c->tokens, "km");
        snprintf(text, sizeof(text), "%s / %s", used, s->log_window == DESK_LOG_WINDOW_SMALL ? "200k" : "1m");
        label(l, 198, 66, 152, &agent_font_16, DIM, R, text);
    }
    label(l, 355, 56, 99, &agent_font_24, color, R, reading.text);
    desk_draw_meter(l, 26, 102, false, value, color, p->edge);
    if (!c->count && !c->compacting) {
        rect(l, 13, 143, 454, 117, p->panel, 9);
        bool codex = v->parent_agent == AGENT_CODEX;
        label(l, 26, 161, 428, &agent_font_16, accent, L, codex ? "Codex" : "Claude Code");
        label(l, 26, 191, 428, &agent_font_16, PAPER, L,
              codex ? "等待会话上报用量和上下文窗口大小" : "等待 Claude Code 回复后更新");
        label(l, 26, 221, 428, &agent_font_16, DIM, L,
              codex ? "请确认电脑上的桥接已更新" : "默认估算，接入状态栏后显示上报值");
        return;
    }
    rect(l, 13, 143, 216, 117, p->panel, 9);
    label(l, 26, 151, 188, &agent_font_16, PAPER, L, "最近变化");
    if (c->tokens) {
        char peak[27];
        agent_format_compact_tokens(peak, c->peak, "km");
        snprintf(text, sizeof(text), "峰值 %s", peak);
        label(l, 97, 151, 119, &agent_font_16, DIM, R, text);
    }
    block(l, 26, 242, 190, 1, p->edge);
    block(l, 26, 213, 190, 1, p->edge);
    for (int i = 0; i < c->count; ++i) {
        int x = 27 + (AGENT_CONTEXT_SAMPLES - c->count + i) * 16;
        int height = 2 + c->samples[i] * 55 / 100;
        block(l, x, 242 - height, 12, height, i == c->count - 1 ? color :
              agent_theme_mix(accent, p->panel, i && c->samples[i] < c->samples[i-1] ? 210 : 108));
    }
    rect(l, 238, 143, 229, 117, p->panel, 9);
    if (c->tokens) {
        snprintf(text, sizeof(text), "输入 %u（含缓存）", (unsigned)c->tokens);
        label(l, 251, 151, 206, &agent_font_16, PAPER, L, text);
        label(l, 251, 178, 206, &agent_font_16, DIM, L, "估算窗口");
        for (int i = 0; i < 2; ++i) {
            bool selected = (s->log_window == DESK_LOG_WINDOW_SMALL) == (i == 0);
            int x = WINDOW_X + i * (WINDOW_W + WINDOW_GAP);
            caption(l, x, WINDOW_Y, WINDOW_W, WINDOW_H, selected ? accent : p->edge, 6,
                    &agent_font_16, selected ? INK : PAPER, i ? "1m" : "200k");
        }
        return;
    }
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
    pixel_time(l, 19, 43, 6, 0, v->minute, 0xFFF1DA);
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

/* Reuse the three existing ARGB sprite buffers
 * instead of keeping another full screen or allocating a canvas per letter. */
static const char *const hub_names[HUB_STAGE_COUNT] = {
    "待确认", "已确认", "处理中", "已答复", "已完成", "已婉拒", "已撤回", "已过期"
};
static const uint32_t hub_colors[HUB_STAGE_COUNT] = {
    GOLD, BLUE, 0xCFB1FF, MINT, MINT, RED, DIM, DIM
};

static void unpack_portrait(uint32_t *buf, int stride, const uint8_t *pixels, int scale)
{
    static const uint32_t palette[16] = {
        0, 0xFF38283E, 0xFF70516B, 0xFFBE6964, 0xFFE45632, 0xFFFF9851,
        0xFFFFCF60, 0xFFFFF2CA, 0xFFFFFEFA, 0xFF8BDC94, 0xFF31977B, 0xFF2E5363,
        0xFF62C3DB, 0xFF6175B4, 0xFFB482D5, 0xFFF893AC
    };
    const int size = 16 * scale;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            int pixel = (y / scale) * 16 + x / scale;
            uint8_t pair = pixels[pixel / 2];
            uint32_t color = palette[(pixel & 1) ? pair & 15 : pair >> 4];
            buf[y * stride + x] = color;
        }
    }
}

static void hub_sprite(desk_views_t *v, unsigned i, const uint8_t *pixels, int scale)
{
    uint32_t *buf = v->host.sprites->pixels[i];
    memset(buf, 0, sizeof(v->host.sprites->pixels[i]));
    const int size = 16 * scale;
    int start = (DESK_SPRITE_H - size) / 2 * DESK_SPRITE_W + (DESK_SPRITE_W - size) / 2;
    unpack_portrait(buf + start, DESK_SPRITE_W, pixels, scale);
}

static void small_portrait(desk_views_t *v, lv_layer_t *l, unsigned i, int x, int y)
{
    if (!intersects(l, x, y, 32, 32)) return;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = &v->portraits[i].image;
    lv_area_t area = {x, y, x + 31, y + 31};
    lv_draw_image(l, &d, &area);
}

static void hub_pair(desk_views_t *v, unsigned i, const agent_hub_visitor_t *visitor,
                     const uint8_t *target, int scale)
{
    if (visitor->visible) unpack_portrait(v->portraits[i].pixels, 32, visitor->avatar, 2);
    hub_sprite(v, i, target, scale);
}

static void hub_layout(desk_views_t *v, const agent_hub_question_t *q);

static void hub_sprites(desk_views_t *v)
{
    const agent_hub_t *hub = &v->hub;
    if (!hub->stream[0]) {
        v->draft.count = 0;
        v->chosen[0] = '\0';
        for (unsigned i = 0; i < hub->count; ++i) {
            const agent_hub_slot_t *slot = &hub->slots[i];
            hub_pair(v, i, &slot->visitor, slot->avatar, slot->visitor.visible ? 3 : 4);
        }
        return;
    }
    unsigned n = hub->size[v->side];
    v->scene.pages = (n + 2) / 3;
    if (v->index >= v->scene.pages) v->index = 0;
    const agent_hub_question_t *q = agent_hub_find(hub, v->side, v->question);
    if (q) {
        v->index = (uint8_t)((q - hub->rows[v->side]) / 3);
        hub_layout(v, q);
        if (v->side == HUB_IN && q->op == HUB_OP_REVIEW && !strcmp(q->ticket, v->chosen) &&
            !strcmp(q->ticket, hub->review.ticket) && hub->review.send[0] && v->hub_action) {
            if (!v->draft.count && !desk_draft_layout(&v->draft, &hub->review, v->host.font))
                v->draft.count = 0;
        } else {
            v->draft.count = 0;
            if (q->op != HUB_OP_LOADING && strcmp(v->chosen, q->ticket)) v->chosen[0] = '\0';
        }
        hub_pair(v, 0, &q->visitor, q->avatar, 3);
        return;
    }
    v->question[0] = '\0';
    v->chosen[0] = '\0';
    v->draft.count = 0;
    v->about = 0;
    v->scene.page = v->index;
    for (unsigned i = 0; i < 3 && v->index * 3u + i < n; ++i) {
        const agent_hub_question_t *row = &hub->rows[v->side][v->index * 3 + i];
        hub_pair(v, i, &row->visitor, row->avatar, row->visitor.visible ? 2 : 3);
    }
}

/* A tiny folded envelope. All particles use the same clipped draw layer. */
static void envelope(lv_layer_t *l, int x, int y, unsigned frame, uint32_t accent)
{
    int lift = frame % 6 == 2 ? 4 : (frame % 6 == 1 || frame % 6 == 3 ? 2 : 0);
    block(l, x + 3, y + 24, 24, 3, INK);
    y -= lift;
    block(l, x, y, 30, 20, INK);
    block(l, x + 2, y + 2, 26, 16, 0xFFE7AB);
    block(l, x + 2, y + 2, 26, 9, PAPER);
    for (int i = 0; i < 6; ++i) {
        block(l, x + 2 + 2*i, y + 2 + i, 2, 2, 0xA96755);
        block(l, x + 26 - 2*i, y + 2 + i, 2, 2, 0xA96755);
    }
    block(l, x + 12, y + 8, 6, 6, accent);
    if (lift) {
        block(l, x - 5, y - 1, 2, 6, GOLD);
        block(l, x - 7, y + 1, 6, 2, GOLD);
        block(l, x + 31, y - 4, 3, 3, MINT);
    }
}

/* Keep short summaries on the question and let a tap open the full public
 * description. Break on glyph boundaries, independently of byte length. */
static const char *hub_line(const desk_views_t *v, const char *p, int width, char line[176])
{
    const char *start = p;
    const char *previous = p, *break_at = NULL, *phrase = NULL;
    int pixels = 0;
    while (*p) {
        uint32_t cp;
        size_t bytes = agent_utf8_next(p, &cp);
        int advance = lv_text_get_width(p, (uint32_t)bytes, v->host.font, 0);
        if (p != start && (pixels + advance > width || (size_t)(p - start) + bytes > 171)) {
            /* Keep a closing mark with the preceding word. Prefer a nearby
             * phrase boundary if the next line would contain a lone mark. */
            bool punctuation = cp == 0x3002 || cp == 0xFF0C || cp == 0xFF01 || cp == 0xFF1F ||
                               cp == 0x3001 || cp == 0xFF09 || cp == 0x201D ||
                               (cp < 128 && strchr(".,!?:;)", (int)cp));
            if (punctuation && previous != start) p = phrase && !p[bytes] ? phrase : previous;
            else if (break_at && cp < 128 && cp != ' ' && (unsigned char)*previous < 128) p = break_at;
            break;
        }
        pixels += advance;
        previous = p;
        p += bytes;
        if (cp == ' ' || cp == 0xFF0C || cp == 0x3002 || cp == 0x3001 || cp == ',') {
            if (pixels >= width / 3) phrase = p;
            if (pixels >= width * 2 / 3) break_at = p;
        }
    }
    size_t n = (size_t)(p - start);
    memcpy(line, start, n);
    line[n] = '\0';
    return p;
}

static void hub_layout(desk_views_t *v, const agent_hub_question_t *q)
{
    char line[176];
    const char *p = q->mission;
    for (unsigned i = 0; i < 2 && *p; ++i) p = hub_line(v, p, 356, line);
    v->expandable = *p != '\0';
    if (!v->expandable) v->about = 0;
    v->scene.pages = 0;
    if (!v->about) return;
    p = q->mission;
    for (unsigned i = 0; i < 8 && *p; ++i) p = hub_line(v, p, 426, line);
    v->continuation = (uint16_t)(p - q->mission);
    v->scene.pages = *p ? 2 : 1;
    if (v->about > v->scene.pages) v->about = 1;
    v->scene.page = v->about - 1;
}

static void draw_draft(desk_views_t *v, lv_layer_t *l, const agent_hub_question_t *q)
{
    const desk_draft_t *d = &v->draft;
    const agent_hub_review_t *view = &v->hub.review;
    bool source = d->page >= d->source;
    bool last = d->page + 1 == d->count;
    uint32_t accent = source ? GOLD : MINT;
    const lv_font_t *font = v->host.font;
    caption(l, 12, 7, 88, 34, source ? 0x493B2E : 0x253D3A, 7, font, accent,
            source ? "答复来源" : "答复预览");
    char title[180];
    snprintf(title, sizeof(title), "%s → %s", q->role, q->peer);
    if (lv_text_get_width(title, (uint32_t)strlen(title), font, 0) <= 265)
        fitted(v, l, 112, 14, 265, PAPER, L, title);
    else {
        /* Always show the recipient, even when both names are 20 Han glyphs. */
        rect(l, 12, 7, 374, 34, source ? 0x493B2E : 0x253D3A, 7);
        snprintf(title, sizeof(title), "%s %s", source ? "来源" : "发给", q->peer);
        fitted(v, l, 19, 14, 362, PAPER, L, title);
    }
    controls(v, l, "返回", false);
    rect(l, 12, 48, 456, 163, 0x332E37, 9);
    const char *p = (source ? view->source : view->answer) + d->offset[d->page];
    char line[DESK_DRAFT_LINE_BYTES];
    for (unsigned i = 0; *p && i < DESK_DRAFT_LINES; ++i) {
        p = desk_draft_line(p, font, line, NULL);
        label(l, 25, 56 + 21 * (int)i, 430, font, PAPER, L, line);
    }
    if (d->page) caption(l, 12, 219, 124, 44, 0x473B4C, 8, font, PAPER, "上一页");
    else if (d->escaped) box_text(l, 12, 219, 124, 44, font, GOLD, C, "缺字显示编码");
    else box_text(l, 12, 219, 124, 44, font, DIM, C, "仅本机可见");
    char pages[24];
    snprintf(pages, sizeof(pages), "%u / %u", (unsigned)d->page + 1, (unsigned)d->count);
    /* The send target never shares the next-page or open-preview hitbox. */
    if (last) {
        caption(l, 144, 219, 118, 44, MINT, 8, font, INK, "确认发送");
        box_text(l, 277, 219, 191, 44, font, DIM, C, pages);
    } else {
        box_text(l, 155, 219, 170, 44, font, DIM, C, pages);
        caption(l, 344, 219, 124, 44, 0x473B4C, 8, font, PAPER,
                d->page + 1 == d->source ? "查看来源" : "下一页");
    }
}

static const char *op_name(agent_hub_op_t op)
{
    static const char *const states[HUB_OP_COUNT] = {
        "", "", "待审核", "唤醒中", "已唤醒", "读取中", "发送中", "已发送", "未确认", "会话忙", "排队中"
    };
    return op < HUB_OP_COUNT ? states[op] : "";
}

static void draw_action(desk_views_t *v, lv_layer_t *l, const agent_hub_question_t *q)
{
    const lv_font_t *font = v->host.font;
    const bool review = q->op == HUB_OP_REVIEW;
    const bool busy = q->op == HUB_OP_QUEUE;
    if (review || busy || q->op == HUB_OP_START) {
        uint32_t color = review ? MINT : GOLD;
        rect(l, 16, 212, 448, 48, 0x332E37, 9);
        rect(l, 33, 232, 8, 8, color, 2);
        fitted(v, l, 54, 226, 196, color, L,
               review ? "答复待审核" : busy ? "原会话忙碌" : q->stage == HUB_OPEN ? "等待确认" : "继续原会话");
        caption(l, 265, 212, 199, 48, color, 8, font, INK,
                review ? "查看答复" : busy ? "确认排队" : q->stage == HUB_OPEN ? "确认并开始" : "重新唤醒");
    } else {
        const bool failed = q->op == HUB_OP_FAILED;
        const char *message = failed ? "操作未确认，请核对最新状态" :
                              q->op == HUB_OP_QUEUED ? "已排队，等待原会话空闲" :
                              q->op == HUB_OP_STARTED ? "已唤醒原会话，正在起草" : op_name(q->op);
        caption(l, 16, 212, 448, 48, 0x332E37, 9, font, failed ? RED : MINT, message);
    }
}

static void hub_detail(desk_views_t *v, lv_layer_t *l, const agent_hub_question_t *q)
{
    uint32_t accent = hub_colors[q->stage];
    bool sent = v->side == HUB_OUT;
    uint32_t direction = sent ? MINT : CORAL;
    char line[176];
    controls(v, l, "返回", false);
    if (v->about) {
        fitted(v, l, 18, 14, 260, direction, L, "Agent 介绍");
        rect(l, 12, 48, 456, 212, 0x332E37, 9);
        fitted(v, l, 26, 58, 426, direction, L, q->role);
        const char *text = q->mission + (v->about == 2 ? v->continuation : 0);
        for (int i = 0; *text && i < 8; ++i) {
            text = hub_line(v, text, 426, line);
            fitted(v, l, 26, 86 + i * 21, 426, PAPER, L, line);
        }
        return;
    }

    /* The badge describes the other person, never the owner of the screen. */
    caption(l, 12, 8, 49, 32, sent ? 0x243D39 : 0x483039, 7, v->host.font,
            direction, sent ? "发给" : "来自");
    if (q->visitor.visible) {
        rect(l, 68, 5, 38, 38, sent ? 0x2E4546 : 0x493644, 7);
        small_portrait(v, l, 0, 71, 8);
        if (q->visitor.role[0])
            snprintf(line, sizeof(line), "%s · %s", q->peer, q->visitor.role);
        else
            snprintf(line, sizeof(line), "%s", q->peer);
        fitted(v, l, 114, 14, 274, PAPER, L, line);
    } else {
        fitted(v, l, 72, 14, 320, PAPER, L, q->peer);
    }

    const bool assigned = q->role[0] != '\0';
    if (assigned) {
        rect(l, 12, 48, 456, 79, 0x332E37, 9);
        rect(l, 22, 57, 60, 60, sent ? 0x375152 : 0x534049, 8);
        sprite(v, l, 0, 52 - DESK_SPRITE_W / 2, 87 - DESK_SPRITE_H / 2);
        const char *p = q->mission;
        fitted(v, l, 94, *p ? 55 : 77, 352, direction, L, q->role);
        if (*p) {
            p = hub_line(v, p, 356, line);
            fitted(v, l, 94, *p ? 79 : 86, 356, 0xDAD5E2, L, line);
            if (*p) fitted(v, l, 94, 100, v->expandable ? 332 : 356, 0xDAD5E2, L, p);
        }
        if (v->expandable) chevron(l, 438, 70, 22, 32, direction, true);
    }
    /* The question itself owns the middle of the screen. All 60 title
     * characters fit, even at three full lines of CJK text. */
    const char *p = q->topic;
    int rows = 0;
    while (*p && rows < 3) { p = hub_line(v, p, 424, line); ++rows; }
    int top = (assigned ? 166 : 123) - rows * 11;
    rect(l, 16, top + 1, 4, rows * 22 - 3, direction, 2);
    p = q->topic;
    for (int i = 0; i < rows; ++i) {
        p = hub_line(v, p, 424, line);
        fitted(v, l, 30, top + 22 * i, 424, PAPER, L, line);
    }
    if (!sent && v->hub_action && q->op != HUB_OP_NONE) {
        draw_action(v, l, q);
    } else if (q->stage <= HUB_DONE) {
        for (int i = 0; i < 5; ++i) {
            int x = 58 + 91 * i;
            uint32_t color = i < (int)q->stage ? MINT : i == (int)q->stage ? accent : 0x5A5162;
            if (i) block(l, x - 83, 215, 75, 3, color);
            rect(l, x - 8, 208, 16, 16, color, 5);
            if (i == (int)q->stage) rect(l, x - 3, 213, 6, 6, INK, 2);
            fitted(v, l, x - 43, 234, 86, i > (int)q->stage ? DIM : color, C, hub_names[i]);
        }
    } else {
        block(l, 24, 233, 143, 3, 0x5A5162);
        block(l, 313, 233, 143, 3, 0x5A5162);
        fitted(v, l, 180, 224, 120, accent, C, hub_names[q->stage]);
    }
}

static void draw_questions(desk_views_t *v, lv_layer_t *l)
{
    const agent_hub_t *h = &v->hub;
    const agent_hub_question_t *q = agent_hub_find(h, v->side, v->question);
    if (q) {
        if (v->draft.count) draw_draft(v, l, q);
        else hub_detail(v, l, q);
        return;
    }
    char text[200];
    for (int side = 0; side < HUB_SIDES; ++side) {
        bool active = v->side == side;
        snprintf(text, sizeof(text), "%s   %u", side == HUB_IN ? "问我的" : "我问的", h->size[side]);
        caption(l, 12 + side * 137, 7, 130, 34, active ? (side ? MINT : CORAL) : 0x39303C,
                7, v->host.font, active ? INK : DIM, text);
    }
    controls(v, l, "返回", false);
    if (!h->size[v->side]) {
        envelope(l, 225, 99, (unsigned)v->frame, CORAL);
        fitted(v, l, 20, 149, 440, PAPER, C, v->side ? "还没有发出问题" : "还没有人提问");
        return;
    }
    for (unsigned i = 0; i < 3; ++i) {
        unsigned pos = v->index * 3 + i;
        if (pos >= h->size[v->side]) break;
        q = &h->rows[v->side][pos];
        uint32_t accent = hub_colors[q->stage];
        int y = 49 + 73 * (int)i;
        bool draft = q->op == HUB_OP_REVIEW;
        if (draft) accent = MINT;
        bool current = draft || q->stage == (v->side == HUB_OUT ? HUB_REPLIED : HUB_OPEN);
        bool active = !strcmp(q->key, draft ? h->draft : h->notice) && current;
        rect(l, 12, y, 456, 65, current ? 0x42303D : 0x332E37, 8);
        int hop = active && v->frame % 6 < 2 ? 2 : 0;
        int left = 84;
        if (q->visitor.visible) {
            left = 122;
            rect(l, 19, y + 10, 39, 45, current ? 0x634052 : 0x504255, 6);
            rect(l, 75, y + 10, 39, 45, 0x32474B, 6);
            small_portrait(v, l, i, 22, y + 17 - (v->side == HUB_IN ? hop : 0));
            if (v->side == HUB_IN) chevron(l, 59, y + 17, 15, 30, active ? GOLD : DIM, true);
            else {
                block(l, 62, y + 31, 3, 3, DIM);
                block(l, 68, y + 31, 3, 3, DIM);
            }
            sprite(v, l, i, 94 - DESK_SPRITE_W / 2, y + 33 - DESK_SPRITE_H / 2 -
                   (v->side == HUB_OUT ? hop : 0));
        } else {
            rect(l, 20, y + 7, 52, 51, current ? 0x634052 : 0x504255, 5);
            sprite(v, l, i, 46 - DESK_SPRITE_W / 2, y + 33 - DESK_SPRITE_H / 2 - hop);
        }
        if (active) block(l, left - 16, y + 7, 6, 6, accent);
        if (v->side == HUB_OUT && q->role[0])
            snprintf(text, sizeof(text), "%s  /  %s", q->peer, q->role);
        else if (q->visitor.role[0] && q->role[0]) {
            char full[256];
            snprintf(full, sizeof(full), "%s · %s → %s", q->peer, q->visitor.role, q->role);
            if (lv_text_get_width(full, (uint32_t)strlen(full), v->host.font, 0) <= 356 - left)
                agent_utf8_copy(text, sizeof(text), full);
            else
                snprintf(text, sizeof(text), "%s → %s", q->peer, q->role);
        } else if (q->role[0])
            snprintf(text, sizeof(text), "%s → %s", q->peer, q->role);
        else
            snprintf(text, sizeof(text), "%s", q->peer);
        fitted(v, l, left, y + 9, 356 - left, current ? (v->side == HUB_OUT ? MINT : CORAL) : DIM, L, text);
        fitted(v, l, left, y + 35, 356 - left, PAPER, L, q->topic);
        const char *status = op_name(q->op);
        fitted(v, l, 365, y + 10, 80, accent, C, *status ? status : hub_names[q->stage]);
        for (unsigned k = 0; k < 5; ++k)
            block(l, 372 + 14 * (int)k, y + 41, 11, 4, q->stage <= HUB_DONE && k <= q->stage ? accent : 0x5D5060);
        chevron(l, 448, y + 16, 14, 32, DIM, true);
    }
}

static void draw_hub(desk_views_t *v, lv_layer_t *l)
{
    const agent_hub_t *h = &v->hub;
    static const char *const kinds[] = {"待发送", "待确认", "待回复", "收到答复"};
    static const uint32_t colors[] = {CORAL, GOLD, 0xD7BCFF, MINT};
    block(l, 0, 0, 480, 272, 0x211D22);
    if (h->available && h->stream[0]) { draw_questions(v, l); return; }
    block(l, 15, 15, 6, 19, CORAL);
    fitted(v, l, 32, 14, 195, PAPER, L, "TeamHub  /  小镇信箱");
    controls(v, l, "返回", false);
    if (!h->available || !h->count) {
        fitted(v, l, 26, 114, 428, h->available ? MINT : DIM, C,
               h->available ? "目前没有待办" : "未收到小镇数据");
        fitted(v, l, 26, 149, 428, DIM, C, h->available ? "/desk:inbox" : "/desk:device");
        return;
    }
    char total[32];
    snprintf(total, sizeof(total), "%u 待处理", (unsigned)h->pending);
    fitted(v, l, 219, 14, 160, GOLD, R, total);
    for (unsigned i = 0; i < h->count; ++i) {
        const agent_hub_slot_t *slot = &h->slots[i];
        int x = (480 - (int)h->count * 154) / 2 + (int)i * 154 + 5;
        rect(l, x, 51, 144, 175, 0x342B34, 10);
        rect(l, x + 9, 59, 126, 77, 0x493644, 6);
        block(l, x + 9, 121, 126, 15, 0x5A4051);
        block(l, x + 19, 73, 4, 4, GOLD);
        block(l, x + 119, 88, 4, 4, CORAL);
        if (slot->visitor.visible) {
            block(l, x + 24, 124, 32, 4, 0x31232E);
            block(l, x + 80, 124, 40, 4, 0x31232E);
            small_portrait(v, l, i, x + 24, 90);
            if (slot->kind == HUB_ACCEPT || slot->kind == HUB_REPLY)
                chevron(l, x + 56, 87, 18, 30, GOLD, true);
            sprite(v, l, i, x + 100 - DESK_SPRITE_W / 2, 98 - DESK_SPRITE_H / 2);
        } else {
            block(l, x + 41, 124, 62, 4, 0x31232E);
            sprite(v, l, i, x + (144 - DESK_SPRITE_W) / 2, 56);
        }
        fitted(v, l, x + 7, 143, 130, PAPER, C, slot->role[0] ? slot->role : slot->peer);
        fitted(v, l, x + 7, 168, 130, colors[slot->kind], C, kinds[slot->kind]);
        if (slot->role[0]) fitted(v, l, x + 7, 193, 130, DIM, C, slot->peer);
    }
    fitted(v, l, 14, 238, 452, DIM, C, "回到 Claude Code 原会话   /desk:inbox");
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
    case DESK_HUB: draw_hub(v, layer); break;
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

static void session_title(desk_views_t *v, tile_t *tile, const char *name)
{
    const agent_model_t *model = v->host.model;
    if (!name[0]) name = agent_provider_name(tile->agent);
    for (size_t i = 0; i < agent_model_session_count(model); ++i) {
        const agent_session_t *s = &model->sessions[i];
        size_t len = strlen(tile->id);
        if (s->agent == tile->agent && len >= 4 && s->session_id[0] && strncmp(s->session_id, "offline-", 8) &&
            (!v->hide_offline || s->connected) && strcmp(s->session_id, tile->id) &&
            !strcmp(agent_session_label(s), name)) {
            snprintf(tile->title, sizeof(tile->title), "%s · %s", name, tile->id + len - 4);
            return;
        }
    }
    agent_utf8_copy(tile->title, sizeof(tile->title), name);
}

static void city_scene(desk_views_t *v)
{
    /* Included in scene comparison: crossing a boundary repaints the whole
     * street once. Regular minute changes only invalidate the clock. */
    v->next.phase = city_phase(v->minute);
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
        session_title(v, t, agent_session_label(s));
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
        session_title(v, t, row->project);
        strcpy(t->detail, row->line);
        if (row->expires > v->now) counters[i] = (uint32_t)((row->expires - v->now + 999) / 1000);
    }
}

static void close_view(desk_views_t *v, size_t selected)
{
    if (v->page == DESK_HUB) memset(&v->hub, 0, sizeof(v->hub));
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
    if (v->page == DESK_HUB) {
        const agent_hub_t *hub = &v->host.model->hub;
        if (!hub->available && v->host.model->interaction_count) {
            /* A pending local permission has priority. Return to its entry
             * point without opening, selecting or answering any request. */
            ++v->revision;
            close_view(v, AGENT_SESSION_LIMIT);
            return;
        }
        if (v->initial || memcmp(&v->hub, hub, sizeof(*hub))) {
            v->scene = v->next;
            if (strcmp(v->hub.stream, hub->stream)) {
                v->question[0] = '\0';
                v->side = !hub->size[HUB_IN] && hub->size[HUB_OUT] ? HUB_OUT : HUB_IN;
                v->index = 0;
            }
            if (memcmp(&v->hub.review, &hub->review, sizeof(hub->review))) v->draft.count = 0;
            v->hub = *hub;
            for (unsigned d = 0; d < HUB_SIDES; ++d)
                if (v->hub.size[d] > AGENT_HUB_LIMIT) v->hub.size[d] = 0;
            if (v->hub.count > AGENT_HUB_SLOTS) v->hub.count = 0;
            hub_sprites(v);
            ++v->revision;
            lv_obj_invalidate(v->surface);
        }
        if (v->hub.stream[0] && !v->question[0] && v->frame != now / 240) {
            v->frame = now / 240;
            if (!v->hub.size[v->side]) invalidate(v, 208, 82, 64, 52);
            else for (unsigned i = 0; i < 3; ++i) {
                int pos = v->index * 3 + (int)i;
                if (pos < v->hub.size[v->side] && (!strcmp(v->hub.rows[v->side][pos].key, v->hub.notice) ||
                    !strcmp(v->hub.rows[v->side][pos].key, v->hub.draft)))
                    invalidate(v, 16, 51 + (int)i * 73, 100, 60);
            }
        }
        v->initial = false;
        return;
    }
    uint32_t counters[3] = {0};
    if (v->page == DESK_TEAM || v->page == DESK_CONTEXT) {
        size_t idx = position(v->host.model, v->parent, v->parent_agent);
        const agent_session_t *s = idx < AGENT_SESSION_LIMIT ? &v->host.model->sessions[idx] : NULL;
        if (!s || !s->connected || (v->page == DESK_TEAM && !s->worker_count)) {
            close_view(v, idx);
            return;
        }
        strcpy(v->next.title, agent_session_label(s));
        if (v->page == DESK_TEAM) team_scene(v, s, counters);
        else {
            v->next.context = s->context;
            if (s->context.tokens) v->next.log_window = *v->host.log_window;
        }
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
    if (v->page == DESK_HUB) {
        v->initial = true;
        if (v->about) {
            v->about = v->about == 1 ? 2 : 1;
            refresh(v);
            return;
        }
    }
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

void desk_views_set_hub_callback(desk_views_t *v, desk_hub_callback_t callback, void *context)
{
    if (!v) return;
    v->hub_action = callback;
    v->hub_context = context;
}

static bool hub_submit(desk_views_t *v, const char *ticket, const char *action)
{
    if (!v->hub_action || v->host.model->interaction_count ||
        strcmp(v->hub.stream, v->host.model->hub.stream) ||
        !agent_hub_allows(&v->host.model->hub, ticket, action)) return false;
    return v->hub_action(v->hub_context, ticket, action);
}

static bool hit(lv_point_t p, lv_point_t press, int x, int y, int w, int h)
{
    return p.x >= x && p.x < x+w && p.y >= y && p.y < y+h &&
           press.x >= x && press.x < x+w && press.y >= y && press.y < y+h;
}

static void draft_input(desk_views_t *v, lv_point_t p, int dx, int dy)
{
    desk_draft_t *d = &v->draft;
    bool swipe = LV_ABS(dx) >= 24 && LV_ABS(dx) > LV_ABS(dy);
    if (!swipe && (LV_ABS(dx) >= 24 || LV_ABS(dy) >= 24)) return;
    if (swipe ? dx > 0 : hit(p, v->press, 12, 219, 124, 44)) {
        if (d->page) --d->page;
    } else if (swipe ? dx < 0 : hit(p, v->press, 344, 219, 124, 44)) {
        if (d->page + 1 < d->count) ++d->page;
    } else if (hit(p, v->press, 394, 0, 86, 48)) {
        desk_views_back(v);
        return;
    } else if (d->page + 1 == d->count && hit(p, v->press, 144, 219, 118, 44) &&
               !memcmp(&v->hub.review, &v->host.model->hub.review, sizeof(v->hub.review)) &&
               hub_submit(v, v->hub.review.send, "send")) {
        d->count = 0;
        v->chosen[0] = '\0';
        strcpy(v->guarded, v->hub.review.ticket);
        v->guard_until = v->now + 900;
    } else return;
    ++v->revision;
    lv_obj_invalidate(v->surface);
}

void desk_views_back(desk_views_t *v)
{
    if (!v || v->page == DESK_HOME) return;
    if (v->page == DESK_HUB && v->question[0]) {
        if (v->draft.count) {
            if (hub_submit(v, v->hub.review.send, "close")) strcpy(v->dismissed, v->hub.review.send);
            v->draft.count = 0;
        } else if (v->about) v->about = 0;
        else v->question[0] = '\0';
        v->chosen[0] = '\0';
        v->initial = true;
        refresh(v);
        return;
    }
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
    if (v->page == DESK_HUB && v->hub.stream[0]) {
        if (v->pressed_revision != v->revision) return;
        if (v->draft.count) {
            draft_input(v, p, dx, dy);
            return;
        }
        if (LV_ABS(dx) >= 24 || LV_ABS(dy) >= 24) {
            if (LV_ABS(dx) > LV_ABS(dy)) {
                if (v->about && v->scene.pages > 1) turn_page(v, dx < 0);
                else if (v->question[0]) desk_views_back(v);
                else turn_page(v, dx < 0);
            }
            return;
        }
        if (p.y < 48 && v->press.y < 48) {
            if (p.x >= 394) desk_views_back(v);
            else if (v->question[0]) {
                if (v->about && p.x >= 290) turn_page(v, p.x >= 343);
                return;
            }
            else if (p.x >= 290) turn_page(v, p.x >= 343);
            else {
                v->side = p.x < 145 ? HUB_IN : HUB_OUT;
                v->index = 0;
                v->initial = true;
                refresh(v);
            }
        } else if (v->side == HUB_IN && v->question[0] && !v->about &&
                   hit(p, v->press, 265, 212, 199, 48)) {
            const agent_hub_question_t *q = agent_hub_find(&v->hub, HUB_IN, v->question);
            if (q && v->now < v->guard_until && !strcmp(v->guarded, q->ticket)) return;
            if (q && q->op == HUB_OP_REVIEW) {
                if (!strcmp(q->ticket, v->hub.review.ticket) || hub_submit(v, q->ticket, "review")) {
                    strcpy(v->chosen, q->ticket);
                    v->initial = true;
                    refresh(v);
                }
            } else if (q && (q->op == HUB_OP_START || q->op == HUB_OP_QUEUE) && hub_submit(v, q->ticket, "start")) {
                strcpy(v->guarded, q->ticket);
                v->guard_until = v->now + 900;
            }
        } else if (v->question[0] && !v->about && v->expandable &&
                   p.y >= 48 && p.y < 127 && v->press.y >= 48 && v->press.y < 127) {
            v->about = 1;
            v->initial = true;
            refresh(v);
        } else if (p.y >= 49 && v->press.y >= 49 && !v->question[0]) {
            unsigned slot = (p.y - 49) / 73;
            unsigned at = v->index * 3 + slot;
            if (slot >= 3 || slot != (unsigned)(v->press.y - 49) / 73 ||
                at >= v->hub.size[v->side]) return;
            strcpy(v->question, v->hub.rows[v->side][at].key);
            v->initial = true;
            refresh(v);
        }
        return;
    }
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
    if (v->page == DESK_CONTEXT && v->scene.context.tokens) {
        uint32_t choice = log_window_at(p);
        if (choice && choice == log_window_at(v->press)) {
            *v->host.log_window = choice;
            refresh(v);
        }
        return;
    }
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

/* A toast has no authority to answer a question. Tapping opens the exact
 * display key that was shown, even when the list has since been reordered. */
static const agent_hub_question_t *notification(const desk_views_t *v)
{
    const agent_hub_t *h = &v->host.model->hub;
    if (!v->toast_key[0]) return NULL;
    if (v->toast_side == HUB_IN && !strcmp(h->draft, v->toast_key)) {
        const agent_hub_question_t *draft = agent_hub_find(h, HUB_IN, h->draft);
        return draft && draft->op == HUB_OP_REVIEW ? draft : NULL;
    }
    if (strcmp(h->notice, v->toast_key)) return NULL;
    const agent_hub_question_t *q = agent_hub_find(h, v->toast_side, v->toast_key);
    return q && q->stage == (v->toast_side == HUB_IN ? HUB_OPEN : HUB_REPLIED) ? q : NULL;
}

/* Ten positions at 10 fps. The seal travels with the question or back with
 * the reply, never hiding either face. Draw only in the 64 px notification. */
static void delivery(desk_views_t *v, lv_layer_t *l, int x, int y, bool answer)
{
    static const uint8_t arc[] = {0, 0, 3, 6, 8, 8, 6, 3, 0, 0};
    unsigned step = v->toast_frame % 14;
    unsigned phase = step > 9 ? 9 : step;
    int takeoff = step < 3 ? 3 : 0, landing = step >= 8 && step < 11 ? 2 : 0;
    rect(l, x, y + 1, 40, 42, 0x54394B, 6);
    rect(l, x + 65, y + 1, 40, 42, 0x31484C, 6);
    small_portrait(v, l, 0, x + 4, y + 6 - (answer ? landing : takeoff));
    small_portrait(v, l, 1, x + 69, y + 6 - (answer ? takeoff : landing));
    int mx = x + 34 + 2 * (int)(answer ? 9 - phase : phase);
    int my = y + 21 - arc[phase];
    block(l, mx, my, 18, 12, INK);
    block(l, mx + 2, my + 2, 14, 8, GOLD);
    block(l, mx + 2, my + 2, 14, 5, PAPER);
    for (int i = 0; i < 3; ++i) {
        block(l, mx + 2 + 2*i, my + 2 + i, 2, 2, 0xAE6750);
        block(l, mx + 14 - 2*i, my + 2 + i, 2, 2, 0xAE6750);
    }
    block(l, mx + 7, my + 5, 4, 4, answer ? 0x31977B : 0xE45632);
    if (step >= 2 && step <= 7) {
        int tail = answer ? mx + 21 : mx - 5;
        block(l, tail, my + 5, 2, 6, GOLD);
        block(l, tail - 2, my + 7, 6, 2, GOLD);
    }
}

static void draw_toast(lv_event_t *event)
{
    desk_views_t *v = lv_event_get_user_data(event);
    const agent_hub_question_t *q = notification(v);
    if (!q) return;
    lv_layer_t *l = lv_event_get_layer(event);
    lv_area_t a;
    lv_obj_get_coords(v->toast, &a);
    bool answer = v->toast_side == HUB_OUT;
    bool draft = q->op == HUB_OP_REVIEW;
    uint32_t color = answer || draft ? MINT : GOLD;
    int x = a.x1, y = a.y1;
    rect(l, x, y, 456, 64, color, 8);
    rect(l, x+2, y+2, 452, 60, 0x302835, 7);
    int left = q->visitor.visible ? 125 : 60;
    if (q->visitor.visible) delivery(v, l, x + 10, y + 10, answer);
    else envelope(l, x+16, y+23, v->toast_frame, answer ? 0x31977B : 0xE45632);
    char title[220];
    snprintf(title, sizeof(title), "%s  ·  %s%s%s", draft ? "答复待审核" : answer ? "收到答复" : "新问题",
             q->peer, !q->role[0] ? "" : answer ? "  /  " : " → ", q->role);
    fitted(v, l, x+left, y+9, 424-left, color, L, title);
    fitted(v, l, x+left, y+34, 424-left, PAPER, L, q->topic);
    chevron(l, x+426, y+16, 22, 32, color, true);
    block(l, x+13, y+60, 430 - (int)(v->toast_frame * 430 / 50), 2, color);
}

static void toast_input(lv_event_t *event)
{
    desk_views_t *v = lv_event_get_user_data(event);
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) {
        strcpy(v->toast_pressed, v->toast_key);
        return;
    }
    if (!notification(v) || strcmp(v->toast_key, v->toast_pressed) ||
        v->host.model->interaction_count || v->page != DESK_HOME) return;
    agent_ui_open_hub(v->host.owner);
    v->side = v->toast_side;
    strcpy(v->question, v->toast_key);
    v->initial = true;
    refresh(v);
    v->toast_key[0] = '\0';
    lv_obj_add_flag(v->toast, LV_OBJ_FLAG_HIDDEN);
}

void desk_views_notify(desk_views_t *v, uint64_t now, bool allow, bool changed)
{
    if (!v) return;
    const agent_hub_t *h = &v->host.model->hub;
    /* The user can back out while the private preview is in flight. If it
     * arrives after that, release it instead of blocking the next question. */
    if (h->review.send[0] && v->hub_action && !v->host.model->interaction_count &&
        (v->page != DESK_HUB || strcmp(v->chosen, h->review.ticket)) &&
        strcmp(v->dismissed, h->review.send) && now >= v->guard_until &&
        agent_hub_allows(h, h->review.send, "close") &&
        v->hub_action(v->hub_context, h->review.send, "close")) {
        strcpy(v->dismissed, h->review.send);
    }
    if (changed && allow && v->page == DESK_HOME && h->available) {
        const char *notice = h->draft[0] ? h->draft : h->notice;
        v->toast_side = agent_hub_find(h, HUB_IN, notice) ? HUB_IN : HUB_OUT;
        strcpy(v->toast_key, notice);
        v->toast_begin = now;
        v->toast_frame = 255;
    }
    if (!v->toast_key[0]) return;
    uint64_t age = now - v->toast_begin;
    const agent_hub_question_t *q = notification(v);
    if (!allow || age >= 5000 || v->page != DESK_HOME || !q) {
        v->toast_key[0] = '\0';
        lv_obj_add_flag(v->toast, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (v->toast_frame == age / 100) return;
    if (q->visitor.visible) {
        unpack_portrait(v->portraits[0].pixels, 32, q->visitor.avatar, 2);
        unpack_portrait(v->portraits[1].pixels, 32, q->avatar, 2);
    }
    v->toast_frame = (uint8_t)(age / 100);
    int dy = age < 200 ? (age < 100 ? 43 : 11) : age > 4799 ? (age < 4900 ? 11 : 43) : 0;
    lv_obj_set_pos(v->toast, 12, 200 + dy);
    lv_obj_remove_flag(v->toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(v->toast);
}

desk_views_t *desk_views_create(lv_obj_t *parent, const desk_host_t *host)
{
    /* Keep view snapshots, including the two bounded question lists, out of
     * the board's 320 KiB LVGL drawing pool. Same arena as the live models. */
#ifdef ESP_PLATFORM
    desk_views_t *v = heap_caps_calloc(1, sizeof(*v), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    desk_views_t *v = calloc(1, sizeof(*v));
#endif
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
    v->toast = lv_obj_create(parent);
    lv_obj_remove_style_all(v->toast);
    lv_obj_set_size(v->toast, 456, 64);
    lv_obj_remove_flag(v->toast, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(v->toast, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(v->toast, draw_toast, LV_EVENT_DRAW_MAIN, v);
    lv_obj_add_event_cb(v->toast, toast_input, LV_EVENT_PRESSED, v);
    lv_obj_add_event_cb(v->toast, toast_input, LV_EVENT_CLICKED, v);
    for (unsigned i = 0; i < 3; ++i) {
        lv_image_dsc_t *img = &v->images[i];
        img->header.magic = LV_IMAGE_HEADER_MAGIC;
        img->header.cf = LV_COLOR_FORMAT_ARGB8888;
        img->header.w = DESK_SPRITE_W;
        img->header.h = DESK_SPRITE_H;
        img->header.stride = 4 * DESK_SPRITE_W;
        img->data_size = sizeof(host->sprites->pixels[i]);
        img->data = (const uint8_t *)host->sprites->pixels[i];

        img = &v->portraits[i].image;
        img->header.magic = LV_IMAGE_HEADER_MAGIC;
        img->header.cf = LV_COLOR_FORMAT_ARGB8888;
        img->header.w = img->header.h = 32;
        img->header.stride = 4 * 32;
        img->data_size = sizeof(v->portraits[i].pixels);
        img->data = (const uint8_t *)v->portraits[i].pixels;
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
    lv_obj_add_flag(v->toast, LV_OBJ_FLAG_HIDDEN);
    v->question[0] = '\0';
    v->chosen[0] = '\0';
    v->draft.count = 0;
    v->about = 0;
    if (page == DESK_HUB)
        v->side = !v->host.model->hub.size[HUB_IN] && v->host.model->hub.size[HUB_OUT] ? HUB_OUT : HUB_IN;
    v->index = 0;
    v->initial = true;
    v->worker[0] = '\0';
    if (page == DESK_TEAM) memset(v->seats, 0, sizeof(v->seats));
    if (page == DESK_AWAY) desk_review_begin(&v->review, v->host.model, now, minute);
    if (page == DESK_TEAM || page == DESK_CONTEXT) {
        const agent_session_t *s = &v->host.model->sessions[v->host.model->selected];
        strcpy(v->parent, s->session_id);
        v->parent_agent = s->agent;
    }
    lv_obj_remove_flag(v->surface, LV_OBJ_FLAG_HIDDEN);
}

void desk_views_destroy(desk_views_t *v)
{
    if (!v) return;
    lv_obj_delete(v->toast);
    lv_obj_delete(v->surface);
    for (unsigned i = 0; i < 3; ++i) lv_image_cache_drop(&v->images[i]);
    free(v);
}
