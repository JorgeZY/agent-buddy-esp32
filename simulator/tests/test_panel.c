/* A software shadow of the JC4827W543C's 16-row RGB565 updates, before
 * color correction and bus transfer. Compare each partial refresh with a
 * full redraw so missed pixels are visible even on a headless CI runner. */
#include "agent_ui.h"
#include "live_source.h"
#include "pixel_animation.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); exit(1); } } while (0)

enum { WIDTH = 480, HEIGHT = 272, TILE_ROWS = 16 };
static uint32_t tile[WIDTH * TILE_ROWS / 2];
static uint16_t panel[WIDTH * HEIGHT], partial[WIDTH * HEIGHT];
static uint32_t full_sprite[AGENT_PIXEL_WIDTH * AGENT_PIXEL_HEIGHT];
static agent_model_t model;
static unsigned pixels, checked_frames;

static void fail_on_error(lv_log_level_t level, const char *message)
{
    if (level < LV_LOG_LEVEL_ERROR) return;
    fprintf(stderr, "LVGL: %s\n", message);
    exit(1);
}

static void flush_tile(lv_display_t *display, const lv_area_t *area, uint8_t *data)
{
    CHECK(area->x1 >= 0 && area->x2 < WIDTH && area->y1 >= 0 && area->y2 < HEIGHT);
    int32_t width = lv_area_get_width(area), height = lv_area_get_height(area);
    size_t stride = lv_draw_buf_width_to_stride((uint32_t)width, LV_COLOR_FORMAT_RGB565);
    CHECK(stride * (size_t)height <= sizeof(tile));
    for (int32_t row = 0; row < height; ++row)
        memcpy(panel + (area->y1 + row) * WIDTH + area->x1, data + row * stride, (size_t)width * 2);
    pixels += (unsigned)(width * height);
    lv_display_flush_ready(display);
}

static lv_obj_t *find_sprite(lv_obj_t *obj)
{
    if (lv_obj_check_type(obj, &lv_canvas_class)) {
        const lv_draw_buf_t *buf = lv_canvas_get_draw_buf(obj);
        if (buf->header.w == AGENT_PIXEL_WIDTH && buf->header.h == AGENT_PIXEL_HEIGHT) return obj;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
        lv_obj_t *found = find_sprite(lv_obj_get_child(obj, (int32_t)i));
        if (found) return found;
    }
    return NULL;
}

static unsigned check_frame(lv_display_t *display, agent_ui_t *ui, lv_obj_t *sprite, uint64_t now)
{
    pixels = 0;
    agent_ui_update(ui, now, false);
    lv_refr_now(display);
    unsigned changed = pixels;
    bool clock = agent_ui_clock_visible(ui) || agent_ui_page(ui) != DESK_HOME;
    CHECK(lv_obj_has_flag(sprite, LV_OBJ_FLAG_HIDDEN) == clock);
    if (!clock && !agent_ui_settings_visible(ui)) {
        const agent_session_t *s = &model.sessions[model.selected];
        agent_pixel_render_themed(full_sprite, s->agent, s->state, now / 180, agent_ui_get_theme(ui));
        CHECK(!memcmp(full_sprite, lv_canvas_get_buf(sprite), sizeof(full_sprite)));
    }
    memcpy(partial, panel, sizeof(panel));
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
    if (memcmp(partial, panel, sizeof(panel))) {
        fprintf(stderr, "RGB565 mismatch at frame %u, time %llu\n", checked_frames, (unsigned long long)now);
        exit(1);
    }
    ++checked_frames;
    return changed;
}

/* Sample the ten four-pixel cells on the hero card, skipping their two-pixel
 * gaps. This also catches an omitted custom draw or a stale partial refresh. */
static void check_meter(lv_display_t *display, agent_ui_t *ui, lv_obj_t *sprite, uint64_t now)
{
    agent_context_t *context = &model.sessions[0].context;
    agent_context_t saved = *context;
    const uint16_t *row = panel + 54 * WIDTH + 329;
    uint16_t track = row[57];
    static const struct { uint8_t percent, filled; } cases[] = {
        {25, 10}, {0, 0}, {1, 1}, {38, 15}, {75, 30}, {90, 36}, {99, 39}, {100, 40}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        context->samples[context->count - 1] = cases[i].percent;
        CHECK(check_frame(display, ui, sprite, now) < WIDTH * 48);
        for (int x = 0; x < 40; ++x)
            CHECK((row[x / 4 * 6 + x % 4] != track) == (x < cases[i].filled));
    }
    *context = (agent_context_t){.tokens = 70200, .peak = 70200, .count = 1, .samples = {100}};
    check_frame(display, ui, sprite, now);
    CHECK(row[2] != track && row[3] == track);
    CHECK(!check_frame(display, ui, sprite, now));
    agent_ui_set_log_window(ui, 200000);
    CHECK(check_frame(display, ui, sprite, now) < WIDTH * 48);
    CHECK(row[19] != track && row[20] == track);
    agent_ui_set_log_window(ui, 1000000);
    *context = saved;
    check_frame(display, ui, sprite, now);
}

static lv_indev_data_t point;

static void read_point(lv_indev_t *device, lv_indev_data_t *data)
{
    (void)device;
    *data = point;
}

static void tap(lv_indev_t *device, int x, int y)
{
    lv_obj_update_layout(lv_screen_active());
    point.point.x = x;
    point.point.y = y;
    point.state = LV_INDEV_STATE_PRESSED;
    lv_tick_inc(32);
    lv_indev_read(device);
    point.state = LV_INDEV_STATE_RELEASED;
    lv_tick_inc(32);
    lv_indev_read(device);
}

/* Read the rendered ink in RGB565. A line box can be centered even when
 * the glyphs inside it are several pixels too high. Allow one pixel for
 * antialiasing and odd/even widths. */
static void check_center(int x, int y, int w, int h, bool horizontal, bool dark)
{
    int left = WIDTH, right = -1, top = HEIGHT, bottom = -1;
    for (int j = y; j < y + h; ++j) {
        for (int i = x; i < x + w; ++i) {
            uint16_t pixel = panel[j * WIDTH + i];
            int red = pixel >> 11, green = (pixel >> 5) & 63, blue = pixel & 31;
            bool bright = red >= 16 || green >= 32 || blue >= 16;
            if (bright == dark) continue;
            left = LV_MIN(left, i);
            right = LV_MAX(right, i);
            top = LV_MIN(top, j);
            bottom = LV_MAX(bottom, j);
        }
    }
    int dx = left + right - (2 * x + w - 1), dy = top + bottom - (2 * y + h - 1);
    if (right < left || abs(dy) > 2 || (horizontal && abs(dx) > 2)) {
        fprintf(stderr, "Off-center ink in %d,%d %dx%d: %d,%d to %d,%d\n",
                x, y, w, h, left, top, right, bottom);
        exit(1);
    }
}

static void check_away_alignment(void)
{
    for (int i = 0; i < 3; ++i) {
        int x = 14 + i * 154;
        check_center(x + 10, 150, 32, 54, true, false);
        check_center(x + 44, 150, 56, 54, true, false);
        check_center(x + 102, 150, 32, 54, true, false);
    }
    check_center(100, 215, 280, 45, true, true);
    check_center(412, 215, 40, 45, true, true);
}

static void check_review_alignment(void)
{
    check_center(16, 8, 104, 32, false, false);
    check_center(124, 13, 70, 22, true, false);
    check_center(404, 8, 56, 32, true, false);
    for (int i = 0; i < 3; ++i) {
        int y = 94 + i * 58;
        /* The waiting session has no detail. Its title and badge share
         * the center of the row. The other two have a second line. */
        int title_y = y + (i == 0 ? 16 : 5);
        check_center(22, y, 32, 52, true, false);
        check_center(65, title_y, 194, 20, false, false);
        check_center(267, title_y, 65, 20, true, false);
        if (i) check_center(65, y + 27, 266, 20, false, false);
        check_center(340, y, 90, 52, true, false);
        check_center(435, y, 21, 52, true, false);
    }
}

static bool no_reply(void *ctx, const char *id, const char *action, const uint8_t *masks, size_t count)
{
    (void)ctx; (void)id; (void)action; (void)masks; (void)count;
    CHECK(false);
    return false;
}

static void check_settings_panel(lv_display_t *display, agent_ui_t *ui, lv_obj_t *sprite,
                                 lv_indev_t *pointer, uint64_t now)
{
    struct tm time = {.tm_year = 126, .tm_mon = 11, .tm_mday = 14, .tm_hour = 10, .tm_min = 58};
    agent_ui_set_clock_time(ui, &time);
    tap(pointer, 450, 19);
    CHECK(agent_ui_settings_visible(ui));
    check_frame(display, ui, sprite, now);
    CHECK(!check_frame(display, ui, sprite, now));
    uint16_t morning = panel[66 * WIDTH + 198];
    time.tm_sec = 30;
    agent_ui_set_clock_time(ui, &time);
    CHECK(!check_frame(display, ui, sprite, now));
    time.tm_min = 59;
    agent_ui_set_clock_time(ui, &time);
    unsigned minute = check_frame(display, ui, sprite, now);
    CHECK(minute && minute < WIDTH * HEIGHT / 6);
    time.tm_min = 0;
    time.tm_hour = 11;
    agent_ui_set_clock_time(ui, &time);
    unsigned phase = check_frame(display, ui, sprite, now);
    CHECK(phase > minute && phase < WIDTH * HEIGHT / 3 && panel[66 * WIDTH + 198] != morning);
    agent_radar_point_t point1 = {20, 830};
    agent_ui_radar_sample(ui, AGENT_RADAR_SEATED, &point1, 1);
    unsigned radar = check_frame(display, ui, sprite, now);
    CHECK(radar && radar < minute);
    point1.x = 30;
    agent_ui_radar_sample(ui, AGENT_RADAR_SEATED, &point1, 1);
    CHECK(!check_frame(display, ui, sprite, now));
    tap(pointer, 245, 24);
    check_frame(display, ui, sprite, now);
    CHECK(!check_frame(display, ui, sprite, now));
    tap(pointer, 384, 72);
    CHECK(agent_ui_sound_settings(ui).volume > 85);
    CHECK(check_frame(display, ui, sprite, now) < WIDTH * HEIGHT / 3);
    tap(pointer, 96, 147);
    CHECK(!(agent_ui_sound_settings(ui).alerts & (1 << DESK_SOUND_WAIT)));
    CHECK(check_frame(display, ui, sprite, now) < WIDTH * HEIGHT / 3);
    tap(pointer, 310, 22);
    CHECK(agent_ui_sound_settings(ui).muted);
    check_frame(display, ui, sprite, now);
    agent_ui_set_sound_settings(ui, desk_sound_defaults());
    check_frame(display, ui, sprite, now);
    tap(pointer, 421, 22);
    check_frame(display, ui, sprite, now);
    tap(pointer, 75, 175);
    check_frame(display, ui, sprite, now);
    CHECK(!check_frame(display, ui, sprite, now));
    time.tm_hour = 15;
    agent_ui_set_clock_time(ui, &time);
    agent_ui_radar_sample(ui, AGENT_RADAR_OFFLINE, NULL, 0);
    CHECK(!check_frame(display, ui, sprite, now));
    for (int i = 1; i <= AGENT_THEME_COUNT; ++i) {
        int index = i % AGENT_THEME_COUNT;
        tap(pointer, 69 + 114 * index, 115);
        CHECK(agent_ui_get_theme(ui) == (agent_theme_id_t)index);
        check_frame(display, ui, sprite, now);
    }
    tap(pointer, 421, 22);
    CHECK(agent_ui_settings_visible(ui));
    check_frame(display, ui, sprite, now);
    tap(pointer, 421, 22);
    CHECK(!agent_ui_settings_visible(ui));
    check_frame(display, ui, sprite, now);
    printf("Settings refresh: minute %u pixels, phase %u, radar status %u\n", minute, phase, radar);
}

static void check_review_paging(lv_display_t *display, agent_ui_t *ui, lv_obj_t *sprite,
                                lv_indev_t *pointer, uint64_t now)
{
    tap(pointer, 450, 19);
    tap(pointer, 392, 95);
    CHECK(agent_ui_page(ui) == DESK_AWAY);
    agent_ui_set_interaction_callback(ui, no_reply, NULL);
    model.session_count = 30;
    for (unsigned i = 0; i < model.session_count; ++i) {
        agent_session_t *s = &model.sessions[i];
        s->agent = AGENT_CLAUDE;
        snprintf(s->session_id, sizeof(s->session_id), "alignment-%u", i);
        snprintf(s->project, sizeof(s->project), "工作台-%u", i);
        agent_state_t state = i < 10 ? AGENT_WAITING : i < 20 ? AGENT_ERROR : AGENT_DONE;
        agent_session_transition(s, state, "Run", "ctest", now);
    }
    model.interaction_count = 1;
    agent_interaction_t *request = &model.interactions[0];
    strcpy(request->id, "test");
    strcpy(request->session_id, model.sessions[0].session_id);
    strcpy(request->tool, "Bash");
    strcpy(request->preview, "ctest");
    request->expires_ms = now + 103000;
    check_frame(display, ui, sprite, now);
    check_away_alignment();
    tap(pointer, 236, 238);
    CHECK(agent_ui_page(ui) == DESK_REVIEW);
    check_frame(display, ui, sprite, now);
    /* Count down across 103, 98 and 9 without moving or repainting the row. */
    const int offsets[] = {0, 5000, 94000};
    for (int i = 0; i < 3; ++i) {
        if (i) {
            unsigned dirty = check_frame(display, ui, sprite, now + offsets[i]);
            CHECK(dirty && dirty < WIDTH * 52);
        }
        check_center(340, 94, 90, 52, true, false);
    }
    for (int page = 1; page <= 10; ++page) {
        if (page > 1) {
            tap(pointer, 380, 24);
            CHECK(check_frame(display, ui, sprite, now + 94000));
        }
        check_center(300, 8, 16, 32, true, false);
        check_center(316, 8, 54, 32, true, false);
        check_center(370, 8, 16, 32, true, false);
    }
}

static void check_views(lv_display_t *display, agent_ui_t *ui, lv_obj_t *sprite, uint64_t now)
{
    lv_indev_t *pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer, display);
    lv_indev_set_read_cb(pointer, read_point);
    struct tm time = {.tm_year = 126, .tm_mon = 11, .tm_mday = 13, .tm_hour = 23, .tm_min = 58};
    agent_ui_set_clock_time(ui, &time);
    agent_session_t *s = &model.sessions[0];
    s->agent = AGENT_CLAUDE;
    s->worker_count = 2;
    s->workers[0] = (agent_worker_t){.id="a", .role="Explore", .state=AGENT_WORKING, .tool="Read"};
    s->workers[1] = (agent_worker_t){.id="b", .role="Plan", .state=AGENT_THINKING, .tool="Glob"};
    s->context = (agent_context_t){.count=3, .samples={0, 95, 25}, .before=95, .after=25, .has_before=true, .has_after=true};
    model.sessions[1].agent = AGENT_CODEX;
    strcpy(model.sessions[1].session_id, "city-2");
    strcpy(model.sessions[1].project, "docs");
    agent_session_transition(&model.sessions[1], AGENT_THINKING, "", "", now);
    strcpy(model.sessions[2].session_id, "city-3");
    strcpy(model.sessions[2].project, "cli");
    agent_session_transition(&model.sessions[2], AGENT_WAITING, "", "", now);
    unsigned team = 0, city = 0;
    agent_ui_set_theme(ui, AGENT_THEME_DEFAULT);
    check_frame(display, ui, sprite, now);
    check_meter(display, ui, sprite, now);
    check_settings_panel(display, ui, sprite, pointer, now);
    agent_ui_set_clock_time(ui, &time);
    tap(pointer, 64, 94);
    CHECK(agent_ui_page(ui) == DESK_TEAM);
    check_frame(display, ui, sprite, now);
    for (int i = 0; i < 30; ++i) {
        now += 210;
        team += check_frame(display, ui, sprite, now);
    }
    s->workers[1].state = AGENT_DONE;
    check_frame(display, ui, sprite, now);
    tap(pointer, 430, 24);
    check_frame(display, ui, sprite, now);
    tap(pointer, 401, 53);
    CHECK(agent_ui_page(ui) == DESK_CONTEXT);
    check_frame(display, ui, sprite, now);
    CHECK(!check_frame(display, ui, sprite, now + 1010));
    s->context.samples[2] = 0;
    now += 1200;
    check_frame(display, ui, sprite, now);
    tap(pointer, 430, 24);
    check_frame(display, ui, sprite, now);
    tap(pointer, 450, 19);
    tap(pointer, 240, 96);
    CHECK(agent_ui_page(ui) == DESK_CITY);
    check_frame(display, ui, sprite, now);
    /* The footer is custom-drawn. Compare actual RGB565 output for a rename
     * and for a project-only change, including duplicate-title suffixes. */
    uint16_t footer[WIDTH * 32];
    uint16_t *names = panel + WIDTH * 240;
    memcpy(footer, names, sizeof(footer));
    strcpy(s->session_name, "Street QA");
    check_frame(display, ui, sprite, now);
    CHECK(memcmp(footer, names, sizeof(footer)));
    memcpy(footer, names, sizeof(footer));
    strcpy(s->project, "another-project");
    check_frame(display, ui, sprite, now);
    CHECK(!memcmp(footer, names, sizeof(footer)));
    strcpy(model.sessions[1].session_name, "Codex review");
    check_frame(display, ui, sprite, now);
    CHECK(memcmp(footer, names, sizeof(footer)));
    memcpy(footer, names, sizeof(footer));
    strcpy(model.sessions[1].project, "another-project");
    check_frame(display, ui, sprite, now);
    CHECK(!memcmp(footer, names, sizeof(footer)));
    /* Only the third window was renamed. The first must now show its suffix. */
    model.sessions[2].agent = s->agent;
    strcpy(model.sessions[2].session_name, "Street QA");
    check_frame(display, ui, sprite, now);
    bool first_changed = false;
    for (size_t y = 0; y < 32; ++y)
        if (memcmp(footer + WIDTH * y, names + WIDTH * y, WIDTH / 3 * sizeof(*names))) first_changed = true;
    CHECK(first_changed);
    model.sessions[2].session_name[0] = 0;
    check_frame(display, ui, sprite, now);
    CHECK(!memcmp(footer, names, sizeof(footer)));
    s->session_name[0] = 0;
    check_frame(display, ui, sprite, now);
    CHECK(memcmp(footer, names, sizeof(footer)));
    for (int i = 0; i < 30; ++i) {
        now += 360;
        if (i == 11) {
            time.tm_min = 59;
            agent_ui_set_clock_time(ui, &time);
        }
        city += check_frame(display, ui, sprite, now);
    }
    /* A new sky is a full scene change. Every ordinary minute, including
     * midnight, must compose identically from the small clock invalidation. */
    const int starts[] = {6, 11, 14, 18};
    uint16_t sky[4];
    time.tm_mday = 14;
    time.tm_hour = time.tm_min = 0;
    agent_ui_set_clock_time(ui, &time);
    CHECK(check_frame(display, ui, sprite, now) < WIDTH * HEIGHT / 4);
    uint16_t midnight = panel[2 * WIDTH + 2];
    for (int i = 0; i < 4; ++i) {
        time.tm_hour = starts[i] - 1;
        time.tm_min = 59;
        agent_ui_set_clock_time(ui, &time);
        CHECK(check_frame(display, ui, sprite, now) < WIDTH * HEIGHT / 4);
        time.tm_hour = starts[i];
        time.tm_min = 0;
        agent_ui_set_clock_time(ui, &time);
        CHECK(check_frame(display, ui, sprite, now) >= WIDTH * HEIGHT);
        CHECK(agent_ui_page(ui) == DESK_CITY);
        sky[i] = panel[2 * WIDTH + 2];
        for (int j = 0; j < i; ++j) CHECK(sky[i] != sky[j]);
        CHECK(!check_frame(display, ui, sprite, now));
        time.tm_min = 1;
        agent_ui_set_clock_time(ui, &time);
        CHECK(check_frame(display, ui, sprite, now) < WIDTH * HEIGHT / 4);
        /* Exercise sprite changes on all four backgrounds, without a
         * settings change, a clock tick, or a full scene invalidation. */
        unsigned animated = 0;
        for (int frame = 0; frame < 8; ++frame) {
            now += 360;
            unsigned dirty = check_frame(display, ui, sprite, now);
            CHECK(dirty < WIDTH * HEIGHT / 4 && panel[2 * WIDTH + 2] == sky[i]);
            animated += dirty;
        }
        CHECK(animated > 0);
    }
    CHECK(sky[3] == midnight);
    agent_ui_set_clock_time(ui, NULL);
    check_frame(display, ui, sprite, now);
    CHECK(panel[2 * WIDTH + 2] == midnight);
    time.tm_hour = 12;
    agent_ui_set_clock_time(ui, &time);
    check_frame(display, ui, sprite, now);
    CHECK(panel[2 * WIDTH + 2] == sky[1]);
    time.tm_hour = 23;
    time.tm_min = 59;
    time.tm_mday = 13;
    agent_ui_set_clock_time(ui, &time);
    check_frame(display, ui, sprite, now);
    CHECK(panel[2 * WIDTH + 2] == midnight);
    tap(pointer, 82, 162);
    CHECK(agent_ui_page(ui) == DESK_HOME);
    check_frame(display, ui, sprite, now);
    tap(pointer, 450, 19);
    tap(pointer, 392, 95);
    CHECK(agent_ui_page(ui) == DESK_AWAY);
    check_frame(display, ui, sprite, now);
    check_away_alignment();
    for (int i = 0; i < 20; ++i) {
        now += 360;
        if (i == 6) agent_session_transition(s, AGENT_ERROR, "Error", "file", now);
        if (i == 8) agent_session_transition(&model.sessions[1], AGENT_DONE, "Done", "", now);
        if (i == 12) {
            time.tm_hour = time.tm_min = 0;
            time.tm_mday = 14;
            agent_ui_set_clock_time(ui, &time);
            now += 60000;
        }
        check_frame(display, ui, sprite, now);
    }
    check_away_alignment();
    tap(pointer, 236, 238);
    CHECK(agent_ui_page(ui) == DESK_REVIEW);
    check_frame(display, ui, sprite, now);
    check_review_alignment();
    CHECK(!check_frame(display, ui, sprite, now + 1000));
    agent_session_transition(s, AGENT_WORKING, "Run", "ctest", now);
    check_frame(display, ui, sprite, now);
    tap(pointer, 431, 24);
    CHECK(agent_ui_page(ui) == DESK_HOME);
    check_frame(display, ui, sprite, now);
    check_review_paging(display, ui, sprite, pointer, now + 2000);
    lv_indev_delete(pointer);
    CHECK(team && city && team < 30 * WIDTH * HEIGHT / 4 && city < 30 * WIDTH * HEIGHT / 4);
    printf("30 steady frames: team %u pixels, city %u pixels vs %u full\n", team, city, 30 * WIDTH * HEIGHT);
}

int main(void)
{
    lv_init();
    lv_log_register_print_cb(fail_on_error);
    lv_display_t *display = lv_display_create(WIDTH, HEIGHT);
    CHECK(display);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, tile, NULL, sizeof(tile), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush_tile);
    live_source_t source;
    live_source_init(&source, &model, 0);
    agent_session_t *s = &model.sessions[0];
    strcpy(s->session_id, "panel-test");
    strcpy(s->project, "desk");
    agent_session_transition(s, AGENT_WORKING, "Run", "ctest", 0);
    agent_ui_t *ui = agent_ui_create(lv_screen_active(), &model);
    CHECK(ui);
    lv_obj_t *sprite = find_sprite(lv_screen_active());
    CHECK(sprite);
    uint64_t now = 0;
    unsigned work_pixels = 0, work_frames = 0;
    for (int theme = 0; theme < AGENT_THEME_COUNT; ++theme) {
        agent_ui_set_theme(ui, (agent_theme_id_t)theme);
        for (int provider = 0; provider < AGENT_PROVIDER_COUNT; ++provider) {
            s->agent = (agent_kind_t)provider;
            for (int state = 0; state < AGENT_STATE_COUNT; ++state) {
                agent_session_transition(s, (agent_state_t)state, "Run", "ctest", now);
                for (int i = 0; i < 8; ++i) {
                    unsigned dirty = check_frame(display, ui, sprite, now);
                    if (i > 0 && state == AGENT_OFFLINE) CHECK(!dirty);
                    if (i > 0 && state == AGENT_WORKING) {
                        work_pixels += dirty;
                        ++work_frames;
                    }
                    now += 180;
                }
            }
        }
        /* Verify the first dashboard frame after the clock reuses sprite storage. */
        agent_ui_set_idle_seconds(ui, 30);
        agent_session_transition(s, AGENT_WORKING, "Run", "ctest", now);
        check_frame(display, ui, sprite, now);
        agent_session_transition(s, AGENT_IDLE, "", "", now);
        check_frame(display, ui, sprite, now);
        now += 30000;
        check_frame(display, ui, sprite, now);
        CHECK(agent_ui_clock_visible(ui));
        agent_session_transition(s, AGENT_WORKING, "Run", "ctest", now);
        check_frame(display, ui, sprite, now);
        CHECK(!agent_ui_clock_visible(ui));
    }
    /* Count pixels instead of timing the CI machine. Include timer label
     * updates, but exclude transitions between states or themes. */
    unsigned full_work = work_frames * AGENT_PIXEL_WIDTH * AGENT_PIXEL_HEIGHT;
    CHECK(work_pixels > 0 && work_pixels < full_work);
    printf("Working animation: %u pixels over %u frames vs %u for whole sprites\n",
           work_pixels, work_frames, full_work);
    check_views(display, ui, sprite, now);
    lv_mem_monitor_t memory;
    lv_mem_monitor(&memory);
    printf("PASS: %u RGB565 partial frames matched full redraws, LVGL peak %zu bytes\n",
           checked_frames, (size_t)memory.max_used);
    agent_ui_destroy(ui);
    lv_display_delete(display);
    lv_deinit();
    return 0;
}
