#include "agent_ui.h"
#include "agent_theme.h"
#include "demo_source.h"
#include "live_source.h"
#include "platform.h"
#include "radar_demo.h"
#include "utf8.h"
#include "pixel_animation.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

LV_FONT_DECLARE(agent_pixel_7)
LV_FONT_DECLARE(agent_pixel_14)

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); exit(1); } } while (0)

/* LVGL normally stops in an infinite loop after a failed allocation. Surface
 * the actual error immediately on constrained builds instead of hanging CI. */
static void fail_on_display_error(lv_log_level_t level, const char *message)
{
    if (level < LV_LOG_LEVEL_ERROR) return;
    fprintf(stderr, "LVGL: %s\n", message);
    exit(1);
}

static void click(agent_platform_t *platform, int x, int y)
{
    lv_tick_inc(40);
    agent_platform_pointer(platform, x, y, true);
    lv_tick_inc(40);
    agent_platform_pointer(platform, x, y, false);
    lv_timer_handler();
}

static void swipe(agent_platform_t *platform, int from_x, int from_y, int to_x, int to_y)
{
    lv_tick_inc(40);
    agent_platform_pointer(platform, from_x, from_y, true);
    for (int step = 1; step <= 5; ++step) {
        lv_tick_inc(40);
        agent_platform_pointer(platform, from_x + (to_x - from_x) * step / 5,
                               from_y + (to_y - from_y) * step / 5, true);
    }
    lv_tick_inc(40);
    agent_platform_pointer(platform, to_x, to_y, false);
    lv_timer_handler();
}

static lv_obj_t *find_label(lv_obj_t *obj, const char *text)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return NULL;
    if (lv_obj_check_type(obj, &lv_label_class) && !strcmp(lv_label_get_text(obj), text)) return obj;
    uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; ++i) {
        lv_obj_t *label = find_label(lv_obj_get_child(obj, (int32_t)i), text);
        if (label) return label;
    }
    return NULL;
}

static bool has_label(lv_obj_t *obj, const char *text)
{
    return find_label(obj, text) != NULL;
}

static lv_area_t label_area(lv_obj_t *screen, const char *text)
{
    lv_obj_t *label = find_label(screen, text);
    CHECK(label);
    lv_obj_update_layout(screen);
    lv_area_t area;
    lv_obj_get_coords(label, &area);
    return area;
}

static void click_label(agent_platform_t *platform, lv_obj_t *screen, const char *text)
{
    lv_area_t area = label_area(screen, text);
    click(platform, (area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2);
}

typedef struct {
    unsigned calls;
    bool accept;
    char id[AGENT_INTERACTION_ID_BYTES], action[16];
    uint8_t masks[AGENT_INTERACTION_QUESTION_LIMIT];
    size_t count;
} interaction_capture_t;

static bool capture_interaction(void *context, const char *id, const char *action,
                                const uint8_t *masks, size_t count)
{
    interaction_capture_t *capture = context;
    capture->calls++;
    strcpy(capture->id, id);
    strcpy(capture->action, action);
    capture->count = count;
    if (count) memcpy(capture->masks, masks, count * sizeof(*masks));
    return capture->accept;
}

static void init_interaction(agent_interaction_t *request, char id, const char *project)
{
    memset(request, 0, sizeof(*request));
    memset(request->id, id, sizeof(request->id) - 1);
    strcpy(request->project, project);
    strcpy(request->tool, "Bash");
    strcpy(request->detail, "Read project files\ncd C:/example\ngit status --short");
}

static void interaction_behavior(agent_platform_t *platform, agent_ui_t *ui, agent_model_t *model)
{
    lv_obj_t *screen = lv_screen_active();
    interaction_capture_t capture = {0};
    agent_interaction_t *approval = &model->interactions[0];
    agent_interaction_t *questions = &model->interactions[1];
    init_interaction(approval, 'a', "Approval fixture");
    for (size_t i = 0; i < 12; ++i) strcat(approval->detail, "\nShow full command context");
    model->interaction_count = 1;
    agent_ui_update(ui, 0, false);
    CHECK(!has_label(screen, "待处理 1"));
    agent_ui_set_interaction_callback(ui, capture_interaction, &capture);
    click_label(platform, screen, "待处理 1");
    CHECK(has_label(screen, "工具审批") && has_label(screen, "Approval fixture"));
    swipe(platform, 260, 165, 260, 95);
    lv_obj_t *scroll = lv_indev_get_scroll_obj(lv_indev_get_next(NULL));
    CHECK(scroll && lv_obj_get_scroll_y(scroll) > 0);

    lv_area_t allow = label_area(screen, "允许一次");
    int x = (allow.x1 + allow.x2) / 2;
    int y = (allow.y1 + allow.y2) / 2;
    lv_tick_inc(40);
    agent_platform_pointer(platform, x, y, true);
    approval->id[0] = 'b';
    agent_ui_update(ui, 20, false);
    lv_tick_inc(40);
    agent_platform_pointer(platform, x, y, false);
    lv_timer_handler();
    CHECK(capture.calls == 0 && has_label(screen, "请求已结束"));
    click_label(platform, screen, "返回");
    click_label(platform, screen, "待处理 1");
    click_label(platform, screen, "允许一次");
    CHECK(capture.calls == 1 && !strcmp(capture.action, "allow") && has_label(screen, "发送失败"));
    capture.accept = true;
    click_label(platform, screen, "拒绝");
    click_label(platform, screen, "允许一次");
    CHECK(capture.calls == 2 && !strcmp(capture.action, "deny") && !strcmp(capture.id, approval->id));
    CHECK(has_label(screen, "提交中"));
    model->interaction_count = 0;
    agent_ui_update(ui, 40, false);
    CHECK(has_label(screen, "请求已结束"));
    click_label(platform, screen, "返回");

    init_interaction(approval, 'c', "Unsupported command");
    strcpy(approval->detail, "trailing \xF0\x9F\xA6\x84");
    init_interaction(questions, 'd', "Question fixture");
    questions->is_question = true;
    questions->question_count = 2;
    for (size_t i = 0; i < questions->question_count; ++i)
        questions->questions[i].option_count = 2;
    strcpy(questions->questions[0].text, "Pick one");
    strcpy(questions->questions[0].options[0].label, "One");
    strcpy(questions->questions[0].options[1].label, "Two");
    strcpy(questions->questions[1].text, "Pick several");
    strcpy(questions->questions[1].options[0].label, "Red");
    strcpy(questions->questions[1].options[1].label, "Blue");
    questions->questions[1].multi_select = true;
    model->interaction_count = 2;
    agent_ui_update(ui, 60, false);
    click_label(platform, screen, "待处理 2");
    CHECK(has_label(screen, "待处理"));
    lv_area_t first = label_area(screen, "Unsupported command");
    lv_area_t second = label_area(screen, "Question fixture");
    CHECK(first.y1 < second.y1);
    click_label(platform, screen, "Unsupported command");
    CHECK(has_label(screen, "请回到电脑"));
    click_label(platform, screen, "允许一次");
    CHECK(capture.calls == 2);
    click_label(platform, screen, "交给电脑");
    CHECK(capture.calls == 3 && !strcmp(capture.action, "handoff") && !strcmp(capture.id, approval->id));
    click_label(platform, screen, "返回");
    click_label(platform, screen, "Question fixture");
    CHECK(has_label(screen, "回答问题") && has_label(screen, "Pick one"));
    click_label(platform, screen, "下一题");
    CHECK(has_label(screen, "Pick one") && capture.calls == 3);
    click_label(platform, screen, "Two");
    click_label(platform, screen, "下一题");
    CHECK(has_label(screen, "Pick several"));
    click_label(platform, screen, "Red");
    click_label(platform, screen, "Blue");
    click_label(platform, screen, "上一题");
    CHECK(lv_obj_has_state(lv_obj_get_parent(find_label(screen, "Two")), LV_STATE_CHECKED));
    click_label(platform, screen, "下一题");
    click_label(platform, screen, "提交");
    CHECK(capture.calls == 4 && capture.count == 2 && !strcmp(capture.id, questions->id));
    CHECK(!strcmp(capture.action, "answer") && capture.masks[0] == 2 && capture.masks[1] == 3);
    model->interaction_count = 0;
    agent_ui_set_interaction_callback(ui, NULL, NULL);
    CHECK(!has_label(screen, "回答问题") && !has_label(screen, "待处理 2"));
}

static size_t count_visible_labels(lv_obj_t *obj, const char *text)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return 0;
    if (lv_obj_check_type(obj, &lv_label_class)) return !strcmp(lv_label_get_text(obj), text);
    size_t count = 0;
    uint32_t children = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < children; ++i)
        count += count_visible_labels(lv_obj_get_child(obj, (int32_t)i), text);
    return count;
}

static bool has_metric_icon(lv_obj_t *obj)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return false;
    if (lv_obj_check_type(obj, &lv_canvas_class)) {
        const lv_draw_buf_t *buffer = lv_canvas_get_draw_buf(obj);
        if (!buffer || buffer->header.w != AGENT_CLOCK_METRIC_ICON_SIZE ||
            buffer->header.h != AGENT_CLOCK_METRIC_ICON_SIZE) return false;
        for (int y = 0; y < AGENT_CLOCK_METRIC_ICON_SIZE; ++y)
            for (int x = 0; x < AGENT_CLOCK_METRIC_ICON_SIZE; ++x)
                if (lv_canvas_get_px(obj, x, y).alpha != 0) return true;
        return false;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        if (has_metric_icon(lv_obj_get_child(obj, (int32_t)i))) return true;
    return false;
}

static void check_clock_metric_row(lv_obj_t *tile, lv_obj_t *title, lv_obj_t *value)
{
    lv_area_t tile_area, title_area, value_area;
    lv_obj_get_coords(tile, &tile_area);
    lv_obj_get_coords(title, &title_area);
    lv_obj_get_coords(value, &value_area);
    CHECK(title_area.x1 >= tile_area.x1 && title_area.x2 < value_area.x1 && value_area.x2 <= tile_area.x2);
    CHECK(title_area.y1 <= value_area.y2 && value_area.y1 <= title_area.y2);
    CHECK(value_area.y1 >= tile_area.y1 && value_area.y2 <= tile_area.y2);
    CHECK(lv_obj_get_style_text_align(value, LV_PART_MAIN) == LV_TEXT_ALIGN_RIGHT);
    const char *text = lv_label_get_text(value);
    CHECK(lv_text_get_width(text, (uint32_t)strlen(text), lv_obj_get_style_text_font(value, LV_PART_MAIN),
                           lv_obj_get_style_text_letter_space(value, LV_PART_MAIN)) <= lv_obj_get_content_width(value));
}

static void clock_behavior(agent_platform_t *platform, agent_model_t *model)
{
    memset(model, 0, sizeof(*model));
    model->session_count = 7;
    model->selected = 5;
    for (size_t i = 0; i < model->session_count; ++i) {
        agent_session_t *session = &model->sessions[i];
        snprintf(session->session_id, sizeof(session->session_id), "clock-test-%u", (unsigned)i);
        agent_session_transition(session, AGENT_IDLE, "", "", 0);
    }
    agent_session_t *overflow = &model->sessions[6];
    overflow->agent = AGENT_CLAUDE;
    agent_session_transition(overflow, AGENT_WORKING, "", "", 0);
    lv_obj_t *screen = lv_screen_active();
    agent_ui_t *ui = agent_ui_create(screen, model);
    CHECK(ui);
    agent_ui_update(ui, 60000, false);
    CHECK(agent_ui_session_page(ui) == 2 && agent_ui_session_on_page(ui, 0) == &model->sessions[5]);
    CHECK(!agent_ui_clock_visible(ui));

    struct tm local_time = {
        .tm_year = 126, .tm_mon = 10, .tm_mday = 26, .tm_wday = 4,
        .tm_hour = 23, .tm_min = 58, .tm_sec = 59
    };
    model->daily_completed = (agent_daily_completed_t){
        .date = "2026-11-26", .counts = {[AGENT_CODEX] = 17, [AGENT_CLAUDE] = 0}
    };
    model->daily_tokens = (agent_daily_tokens_t){.date = "2026-11-26", .total = 1234567};
    click(platform, 450, 19);
    CHECK(agent_ui_settings_visible(ui) && has_label(screen, "显示时间"));
    click_label(platform, screen, "显示时间");
    CHECK(agent_ui_clock_visible(ui) && count_visible_labels(screen, "--") == 6);
    CHECK(has_label(screen, "等待时间"));
    CHECK(!has_label(screen, "点此返回") && !has_label(screen, ":--"));
    lv_obj_t *tasks_title = find_label(screen, "今日完成");
    lv_obj_t *tokens_title = find_label(screen, "今日 Token");
    CHECK(tasks_title && tokens_title);
    lv_obj_t *tasks_tile = lv_obj_get_parent(tasks_title);
    lv_obj_t *tokens_tile = lv_obj_get_parent(tokens_title);
    CHECK(tasks_tile != tokens_tile && has_metric_icon(tasks_tile) && has_metric_icon(tokens_tile));
    agent_ui_set_clock_time(ui, &local_time);
    agent_ui_update(ui, 60001, false);
    CHECK(!has_label(screen, "--") && count_visible_labels(screen, "58") == 2);
    lv_obj_t *known_tasks = find_label(tasks_tile, "17");
    lv_obj_t *known_tokens = find_label(tokens_tile, "1.2m");
    CHECK(known_tasks && known_tokens);
    CHECK(lv_obj_get_style_text_font(known_tasks, LV_PART_MAIN) == &agent_pixel_14);
    CHECK(lv_obj_get_style_text_font(known_tokens, LV_PART_MAIN) == &agent_pixel_14);
    lv_obj_update_layout(screen);
    check_clock_metric_row(tasks_tile, tasks_title, known_tasks);
    check_clock_metric_row(tokens_tile, tokens_title, known_tokens);
    CHECK(!has_label(screen, ":59"));
    lv_obj_t *clock = lv_obj_get_parent(tasks_tile);
    lv_obj_t *dashboard = lv_obj_get_child(screen, 0);
    lv_color_t clock_background = lv_obj_get_style_bg_color(clock, LV_PART_MAIN);
    lv_color_t token_background = lv_obj_get_style_bg_color(tokens_tile, LV_PART_MAIN);
    CHECK(lv_color_eq(clock_background, lv_color_hex(agent_theme_clock_palette(AGENT_THEME_DEFAULT)->ink)));
    CHECK(!lv_color_eq(clock_background, lv_color_hex(agent_theme_get(AGENT_CODEX)->ink)));
    CHECK(!lv_color_eq(clock_background, lv_color_hex(agent_theme_get(AGENT_CLAUDE)->ink)));
    agent_session_t *selected = &model->sessions[model->selected];
    selected->agent = AGENT_CLAUDE;
    agent_ui_update(ui, 60001, false);
    CHECK(lv_color_eq(lv_obj_get_style_bg_color(clock, LV_PART_MAIN), clock_background));
    CHECK(lv_color_eq(lv_obj_get_style_bg_color(tokens_tile, LV_PART_MAIN), token_background));
    CHECK(lv_color_eq(lv_obj_get_style_bg_color(dashboard, LV_PART_MAIN),
                      lv_color_hex(agent_theme_get(AGENT_CLAUDE)->background)));
    selected->agent = AGENT_CODEX;
    agent_ui_set_clock_time(ui, NULL);
    agent_ui_update(ui, 60002, false);
    CHECK(!has_label(screen, "58") && count_visible_labels(screen, "--") == 6);
    swipe(platform, 120, 135, 360, 135);
    CHECK(agent_ui_clock_visible(ui));
    click(platform, 425, 26);
    CHECK(!agent_ui_clock_visible(ui) && agent_ui_settings_visible(ui));
    click(platform, 425, 26);
    CHECK(!agent_ui_settings_visible(ui));
    CHECK(agent_ui_fonts_cover("显示时间等待时间今日完成Token月日周四五"));

    agent_ui_set_clock_time(ui, &local_time);
    agent_ui_details(ui, true);
    CHECK(agent_ui_details_visible(ui));
    agent_ui_enter_clock(ui);
    agent_ui_update(ui, 120000, false);
    lv_obj_t *date = find_label(screen, "11月26日  周四");
    CHECK(agent_ui_clock_visible(ui) && date);
    CHECK(count_visible_labels(screen, "23") == 2 && count_visible_labels(screen, "58") == 2);
    lv_obj_t *hours = find_label(screen, "23");
    lv_obj_t *minutes = find_label(screen, "58");
    const lv_font_t *clock_font = lv_obj_get_style_text_font(hours, LV_PART_MAIN);
    CHECK(clock_font->line_height >= 98 && clock_font == lv_obj_get_style_text_font(minutes, LV_PART_MAIN));
    lv_obj_update_layout(screen);
    CHECK(lv_text_get_width("23", 2, clock_font, 0) <= lv_obj_get_content_width(hours));
    CHECK(lv_text_get_width("58", 2, clock_font, 0) <= lv_obj_get_content_width(minutes));
    lv_area_t date_area, hour_card, minute_card, task_metric, token_metric;
    lv_obj_get_coords(date, &date_area);
    lv_obj_get_coords(lv_obj_get_parent(lv_obj_get_parent(hours)), &hour_card);
    lv_obj_get_coords(lv_obj_get_parent(lv_obj_get_parent(minutes)), &minute_card);
    lv_obj_get_coords(tasks_tile, &task_metric);
    lv_obj_get_coords(tokens_tile, &token_metric);
    CHECK(hour_card.x1 + minute_card.x2 == 479 && date_area.x1 + date_area.x2 == 479);
    CHECK(hour_card.x2 < minute_card.x1 && hour_card.y1 == minute_card.y1 && hour_card.y2 == minute_card.y2);
    CHECK(hour_card.x1 == task_metric.x1 && hour_card.x2 == task_metric.x2);
    CHECK(minute_card.x1 == token_metric.x1 && minute_card.x2 == token_metric.x2);
    CHECK(date_area.y2 < hour_card.y1 && hour_card.y2 < task_metric.y1);
    CHECK(abs(date_area.y1 + task_metric.y2 - 271) <= 8);
    local_time.tm_min = 59;
    local_time.tm_sec = 0;
    agent_ui_set_clock_time(ui, &local_time);
    CHECK(count_visible_labels(clock, "58") == 2 && !has_label(clock, "59"));
    /* Advancing only LVGL must turn the card independently of model refreshes. */
    lv_tick_inc(96);
    lv_timer_handler();
    CHECK(count_visible_labels(screen, "23") == 2);
    CHECK(has_label(screen, "58") && has_label(screen, "59"));
    local_time.tm_sec = 1;
    agent_ui_set_clock_time(ui, &local_time);
    CHECK(has_label(clock, "58") && has_label(clock, "59"));
    lv_tick_inc(400);
    lv_timer_handler();
    CHECK(!has_label(screen, "58") && count_visible_labels(screen, "59") == 2);

    local_time.tm_sec = 59;
    agent_ui_set_clock_time(ui, &local_time);
    agent_ui_update(ui, 120800, false);
    local_time.tm_mday = 27;
    local_time.tm_wday = 5;
    local_time.tm_hour = 0;
    local_time.tm_min = 0;
    local_time.tm_sec = 0;
    agent_ui_set_clock_time(ui, &local_time);
    lv_tick_inc(96);
    lv_timer_handler();
    agent_ui_update(ui, 120900, false);
    CHECK(has_label(screen, "23") && has_label(screen, "59") && count_visible_labels(screen, "00") >= 2);
    lv_tick_inc(400);
    lv_timer_handler();
    agent_ui_update(ui, 121500, false);
    CHECK(!has_label(screen, "23") && !has_label(screen, "59") && count_visible_labels(screen, "00") == 4);
    CHECK(has_label(screen, "11月27日  周五"));
    CHECK(count_visible_labels(screen, "--") == 2);
    CHECK(!has_label(tasks_tile, "17") && !has_label(tokens_tile, "1.2m"));
    model->daily_completed = (agent_daily_completed_t){.date = "2026-11-27"};
    agent_ui_update(ui, 121501, false);
    CHECK(has_label(tasks_tile, "0") && count_visible_labels(screen, "--") == 1);
    model->daily_tokens = (agent_daily_tokens_t){.date = "2026-11-27"};
    agent_ui_update(ui, 121502, false);
    CHECK(has_label(tokens_tile, "0") && !has_label(screen, "--"));
    static const struct { uint64_t total; const char *text; } token_examples[] = {
        {999, "999"}, {1000, "1k"}, {1049, "1k"}, {1050, "1.1k"},
        {1250, "1.3k"}, {999949, "999.9k"}, {999950, "1m"},
        {1000000, "1m"}, {1050000, "1.1m"}, {12576341, "12.6m"}
    };
    uint64_t update_ms = 121503;
    for (size_t i = 0; i < sizeof(token_examples) / sizeof(token_examples[0]); ++i) {
        model->daily_tokens.total = token_examples[i].total;
        agent_ui_update(ui, update_ms++, false);
        CHECK(has_label(tokens_tile, token_examples[i].text));
    }
    model->daily_completed.counts[AGENT_CODEX] = UINT32_MAX;
    model->daily_completed.counts[AGENT_CLAUDE] = UINT32_MAX;
    model->daily_tokens.total = UINT64_C(9007199254740991);
    agent_ui_update(ui, update_ms, false);
    lv_obj_update_layout(screen);
    const char max_tasks[] = "8589934590";
    const char max_tokens[] = "9007199254.7m";
    lv_obj_t *tasks = find_label(tasks_tile, max_tasks);
    lv_obj_t *tokens = find_label(tokens_tile, max_tokens);
    CHECK(tasks && tokens);
    CHECK(lv_obj_get_style_text_font(tokens, LV_PART_MAIN) == &agent_pixel_7);
    check_clock_metric_row(tasks_tile, tasks_title, tasks);
    check_clock_metric_row(tokens_tile, tokens_title, tokens);
    lv_area_t task_area, token_area;
    lv_obj_get_coords(tasks, &task_area);
    lv_obj_get_coords(tokens, &token_area);
    CHECK(task_area.x1 >= 0 && task_area.x2 < token_area.x1 && token_area.x2 < 480);
    CHECK(task_area.y2 < 272 && token_area.y2 < 272);

    local_time.tm_min = 5;
    agent_ui_set_clock_time(ui, &local_time);
    CHECK(count_visible_labels(clock, "05") == 2 && count_visible_labels(clock, "00") == 2);
    local_time.tm_min = 6;
    agent_ui_set_clock_time(ui, &local_time);
    lv_tick_inc(96);
    lv_timer_handler();
    CHECK(has_label(clock, "05") && has_label(clock, "06"));
    local_time.tm_hour = 1;
    agent_ui_set_clock_time(ui, &local_time);
    CHECK(!has_label(clock, "05") && count_visible_labels(clock, "01") == 2 && count_visible_labels(clock, "06") == 2);
    local_time.tm_min = 7;
    agent_ui_set_clock_time(ui, &local_time);
    lv_tick_inc(96);
    lv_timer_handler();
    click(platform, 410, 45);
    CHECK(!agent_ui_clock_visible(ui) && agent_ui_details_visible(ui));
    agent_ui_enter_clock(ui);
    CHECK(!has_label(clock, "06") && count_visible_labels(clock, "07") == 2);
    click(platform, 410, 45);
    CHECK(!agent_ui_clock_visible(ui) && agent_ui_details_visible(ui));
    click(platform, 410, 45);
    CHECK(!agent_ui_details_visible(ui));

    agent_session_transition(overflow, AGENT_WAITING, "", "", 140000);
    agent_ui_update(ui, 140000, false);
    agent_ui_update(ui, 200000, false);
    CHECK(!agent_ui_clock_visible(ui));
    agent_session_transition(overflow, AGENT_DONE, "", "", 200000);
    agent_ui_update(ui, 200000, false);
    agent_ui_update(ui, 259999, false);
    CHECK(!agent_ui_clock_visible(ui));
    agent_ui_update(ui, 260000, false);
    CHECK(agent_ui_clock_visible(ui));
    lv_refr_now(NULL);
    click(platform, 420, 248);
    CHECK(!agent_ui_clock_visible(ui) && agent_ui_token_history_visible(ui));
    CHECK(has_label(screen, "等待用量数据"));
    click_label(platform, screen, "返回");
    CHECK(agent_ui_clock_visible(ui) && !agent_ui_token_history_visible(ui));
    click(platform, 120, 130);
    CHECK(!agent_ui_clock_visible(ui) && !agent_ui_settings_visible(ui));
    agent_ui_update(ui, 319999, false);
    CHECK(!agent_ui_clock_visible(ui));
    agent_ui_update(ui, 320000, false);
    CHECK(agent_ui_clock_visible(ui));
    agent_session_transition(overflow, AGENT_THINKING, "", "", 320001);
    agent_ui_update(ui, 320001, false);
    CHECK(!agent_ui_clock_visible(ui));
    agent_ui_destroy(ui);

    live_source_t live;
    live_source_init(&live, model, 1000000);
    ui = agent_ui_create(screen, model);
    CHECK(ui);
    agent_ui_set_theme(ui, AGENT_THEME_ORANGE);
    agent_ui_update(ui, 1000000, false);
    CHECK(!agent_ui_clock_visible(ui));
    agent_ui_update(ui, 1059999, false);
    CHECK(!agent_ui_clock_visible(ui));
    agent_ui_update(ui, 1060000, false);
    CHECK(agent_ui_clock_visible(ui));
    agent_ui_destroy(ui);
}

static void dashboard_shortcuts(agent_platform_t *platform, agent_model_t *model)
{
    lv_obj_t *screen = lv_screen_active();
    memset(model, 0, sizeof(*model));
    model->session_count = AGENT_SESSION_LIMIT;
    for (size_t i = 0; i < model->session_count; ++i) {
        agent_session_t *s = &model->sessions[i];
        snprintf(s->session_id, sizeof(s->session_id), "jump-%u", (unsigned)i);
        agent_session_transition(s, AGENT_WAITING, "", "", 0);
    }
    agent_ui_t *ui = agent_ui_create(screen, model);
    CHECK(ui);
    lv_obj_t *waiting = find_label(screen, "待确认 30");
    CHECK(waiting);
    lv_obj_update_layout(screen);
    CHECK(lv_obj_get_width(waiting) <= lv_obj_get_content_width(lv_obj_get_parent(waiting)));
    click_label(platform, screen, "出错 0");
    CHECK(model->selected == 0);
    for (size_t i = 1; i <= AGENT_SESSION_LIMIT; ++i) {
        click_label(platform, screen, "待确认 30");
        CHECK(model->selected == i % AGENT_SESSION_LIMIT);
        CHECK(agent_ui_session_page(ui) == model->selected / AGENT_SESSION_COUNT);
    }
    agent_session_transition(&model->sessions[1], AGENT_THINKING, "", "", 1);
    agent_session_transition(&model->sessions[6], AGENT_WORKING, "", "", 1);
    agent_session_transition(&model->sessions[11], AGENT_ERROR, "", "", 1);
    model->sessions[11].agent = AGENT_CLAUDE;
    model->sessions[12].connected = false;
    agent_ui_update(ui, 1, false);
    CHECK(has_label(screen, "待确认 26"));
    click_label(platform, screen, "运行 2");
    CHECK(model->selected == 1);
    click_label(platform, screen, "运行 2");
    CHECK(model->selected == 6 && agent_ui_session_page(ui) == 2);
    click_label(platform, screen, "出错 1");
    CHECK(model->selected == 11 && agent_ui_session_page(ui) == 9);
    CHECK(agent_ui_dashboard_shows_provider(ui, AGENT_CLAUDE));
    click_label(platform, screen, "待确认 26");
    CHECK(model->selected == 0 && agent_ui_session_page(ui) == 0);
    click_label(platform, screen, "全部");
    click_label(platform, screen, "出错 1");
    CHECK(agent_ui_hides_offline(ui) && model->selected == 11);
    agent_ui_destroy(ui);
}

static const agent_interaction_t *review_request(void *owner, const agent_session_t *s)
{
    agent_interaction_t *request = owner;
    return !strcmp(request->session_id, s->session_id) ? request : NULL;
}

static void review_journal(agent_model_t *model)
{
    live_source_t source;
    live_source_init(&source, model, 0);
    agent_session_t *cx = &model->sessions[0], *a = &model->sessions[1], *b = &model->sessions[2];
    strcpy(cx->session_id, "codex-one");
    strcpy(a->session_id, "claude-one");
    strcpy(b->session_id, "claude-two");
    strcpy(a->project, "desk");
    strcpy(b->project, "desk");
    agent_session_transition(cx, AGENT_DONE, "", "", 0);
    agent_session_transition(a, AGENT_ERROR, "", "", 0);
    agent_session_transition(b, AGENT_WORKING, "", "", 0);
    cx->last_completed_ms = 98000;
    model->generated_at_ms = 100000;
    static desk_review_t review;
    desk_review_begin(&review, model, 100, 1439);
    desk_review_update(&review, model, 140, 1439, NULL, NULL);
    CHECK(!review.count);
    agent_session_transition(a, AGENT_WORKING, "", "", 150);
    desk_review_update(&review, model, 150, 1439, NULL, NULL);
    agent_session_transition(a, AGENT_ERROR, "", "", 200);
    /* Stop and SessionEnd arrived in the same host frame. */
    cx->last_completed_ms = 100100;
    agent_session_transition(cx, AGENT_OFFLINE, "", "", 200);
    agent_interaction_t request;
    init_interaction(&request, 'a', "desk");
    strcpy(request.session_id, b->session_id);
    request.expires_ms = 300;
    agent_session_transition(b, AGENT_WAITING, "", "", 200);
    desk_review_update(&review, model, 200, 1439, review_request, &request);
    CHECK(review.count == 3 && review.totals[REVIEW_WAIT] == 1 && review.totals[REVIEW_ERROR] == 1);
    CHECK(!strcmp(review.entries[review.order[0]].id, "claude-two"));
    CHECK(review.entries[review.order[2]].kind == REVIEW_DONE && !review.entries[review.order[2]].live);
    /* The status hook may still say waiting after the touch prompt expired. */
    desk_review_update(&review, model, 300, 1439, review_request, &request);
    CHECK(review.count == 2 && !review.totals[REVIEW_WAIT]);
    agent_session_transition(a, AGENT_WORKING, "", "", 350);
    desk_review_update(&review, model, 120100, 1, review_request, &request);
    CHECK(review.count == 1 && review.duration == 120000 && review.end_minute == 1);
    review.frozen = true;
    agent_session_transition(a, AGENT_DONE, "", "", 120500);
    desk_review_update(&review, model, 180000, 2, NULL, NULL);
    CHECK(review.count == 1 && review.duration == 120000 && review.end_minute == 1);
}

static void studio_workflow(agent_platform_t *platform, agent_model_t *model)
{
    live_source_t live;
    live_source_init(&live, model, 0);
    model->session_count = AGENT_SESSION_LIMIT;
    for (unsigned i = 0; i < AGENT_SESSION_LIMIT; ++i) {
        agent_session_t *s = &model->sessions[i];
        s->agent = i % 2 ? AGENT_CODEX : AGENT_CLAUDE;
        snprintf(s->session_id, sizeof(s->session_id), "%s-%024x", i % 2 ? "codex" : "claude", i);
        strcpy(s->project, "long-repository-with-duplicate-terminals");
        agent_session_transition(s, AGENT_WORKING, "Run", "git status", 0);
    }
    agent_session_t *s = &model->sessions[0];
    s->worker_count = AGENT_WORKER_LIMIT;
    for (unsigned i = 0; i < AGENT_WORKER_LIMIT; ++i) {
        agent_worker_t *member = &s->workers[i];
        snprintf(member->id, sizeof(member->id), "%024x", 30 + i);
        strcpy(member->role, "Explore");
        strcpy(member->tool, "Read");
        strcpy(member->preview, "src/agent_model.h");
        member->state = AGENT_WORKING;
    }
    lv_obj_t *screen = lv_screen_active();
    agent_ui_t *ui = agent_ui_create(screen, model);
    interaction_capture_t capture = {.accept = true};
    agent_ui_set_interaction_callback(ui, capture_interaction, &capture);
    CHECK(ui);
    agent_ui_update(ui, 1000, false);
    CHECK(has_label(screen, "小队 8"));
    click(platform, 67, 86);
    CHECK(agent_ui_page(ui) == DESK_TEAM && !agent_ui_details_visible(ui));
    for (int i = 0; i < 5; ++i) {
        swipe(platform, 380, 115, 91, 115);
        click(platform, 365, 91);
        agent_ui_update(ui, 2000 + i * 100, false);
        CHECK(agent_ui_page(ui) == DESK_TEAM);
    }
    agent_worker_t swap = s->workers[3];
    s->workers[3] = s->workers[0];
    s->workers[0] = swap;
    s->workers[3].state = AGENT_DONE;
    agent_ui_update(ui, 3000, false);
    CHECK(agent_ui_page(ui) == DESK_TEAM);
    s->worker_count = 0;
    agent_ui_update(ui, 4000, false);
    CHECK(agent_ui_page(ui) == DESK_HOME && !has_label(screen, "小队 8"));
    click(platform, 450, 18);
    click_label(platform, screen, "街景");
    CHECK(agent_ui_page(ui) == DESK_CITY && !agent_ui_settings_visible(ui));
    agent_ui_update(ui, 122000, false);
    CHECK(!agent_ui_clock_visible(ui));
    /* Reorder under a held touch. Its release must never jump to a new window. */
    lv_tick_inc(40);
    agent_platform_pointer(platform, 240, 179, true);
    agent_session_t *a = &model->sessions[1], *b = &model->sessions[3];
    char id[64];
    strcpy(id, a->session_id);
    strcpy(a->session_id, b->session_id);
    strcpy(b->session_id, id);
    agent_ui_update(ui, 122040, false);
    lv_tick_inc(40);
    agent_platform_pointer(platform, 240, 179, false);
    CHECK(agent_ui_page(ui) == DESK_CITY && !model->selected);
    swipe(platform, 360, 164, 108, 164);
    click(platform, 375, 25);
    click(platform, 244, 165);
    CHECK(model->selected == 7 && agent_ui_session_page(ui) == 2 && agent_ui_page(ui) == DESK_HOME);

    struct tm local = {.tm_year=126, .tm_mon=11, .tm_mday=13, .tm_hour=23, .tm_min=58};
    agent_ui_set_clock_time(ui, &local);
    click(platform, 450, 19);
    click_label(platform, screen, "离席");
    CHECK(agent_ui_page(ui) == DESK_AWAY);
    agent_interaction_t *req = &model->interactions[0];
    init_interaction(req, 'a', "desk");
    strcpy(req->session_id, model->sessions[8].session_id);
    req->expires_ms = 280000;
    for (size_t i = 0; i < AGENT_SESSION_LIMIT; ++i) {
        agent_session_transition(&model->sessions[i], i == 6 ? AGENT_ERROR : AGENT_DONE, "", "", 262000);
    }
    model->interaction_count = 1;
    local.tm_mday = 14;
    local.tm_hour = 0;
    local.tm_min = 1;
    agent_ui_set_clock_time(ui, &local);
    agent_ui_update(ui, 262000, false);
    click(platform, 232, 240);
    CHECK(agent_ui_page(ui) == DESK_REVIEW);
    click(platform, 120, 113);
    CHECK(model->selected == 8 && !capture.calls && agent_ui_page(ui) == DESK_HOME);
    click(platform, 450, 19);
    click_label(platform, screen, "回顾");
    CHECK(agent_ui_page(ui) == DESK_REVIEW);
    lv_tick_inc(40);
    agent_platform_pointer(platform, 132, 112, true);
    req->id[0] = 'b';
    agent_ui_update(ui, 263000, false);
    lv_tick_inc(40);
    agent_platform_pointer(platform, 132, 112, false);
    CHECK(agent_ui_page(ui) == DESK_REVIEW && !capture.calls);
    click(platform, 120, 113);
    CHECK(model->selected == 6 && agent_ui_page(ui) == DESK_HOME && !capture.calls);
    click(platform, 450, 19);
    click_label(platform, screen, "回顾");
    swipe(platform, 345, 133, 100, 133);
    click(platform, 435, 25);
    CHECK(!capture.calls && agent_ui_page(ui) == DESK_HOME);
    click(platform, 450, 19);
    CHECK(has_label(screen, "离席") && !has_label(screen, "回顾"));
    agent_ui_settings(ui, false);
    agent_ui_destroy(ui);
}

static void claude_workflow(agent_platform_t *platform, agent_model_t *model)
{
    live_source_t source;
    live_source_init(&source, model, 0);
    lv_obj_t *screen = lv_screen_active();
    agent_ui_t *ui = agent_ui_create(screen, model);
    CHECK(ui);
    agent_ui_update(ui, 0, false);
    CHECK(!agent_ui_session_on_page(ui, 0) && has_label(screen, "等待会话"));

    agent_session_t *s = &model->sessions[1];
    strcpy(s->session_id, "claude-0123456789abcdef0123abcd");
    strcpy(s->project, "desk-demo");
    agent_session_transition(s, AGENT_WORKING, "运行命令", "git status", 1000);
    s->tool_count = 6;
    strcpy(s->last_tool, "Bash");
    agent_ui_update(ui, 1000, false);
    CHECK(has_label(screen, "等待同步") && !has_label(screen, "工具记录  ·  本轮 6 次"));
    s->previous_count = 1;
    strcpy(s->previous_tools[0].name, "Edit");
    strcpy(s->previous_tools[0].preview, "C:\\workspace\\desk-demo\\src\\panel.c");
    agent_ui_update(ui, 1000, false);
    CHECK(has_label(screen, "工具记录  ·  本轮 6 次") && has_label(screen, "src\\panel.c"));
    CHECK(count_visible_labels(screen, "git status") == 1);
    s->previous_count = 2;
    strcpy(s->previous_tools[1].name, "Read");
    strcpy(s->previous_tools[1].preview, "src/测试.c");
    agent_ui_update(ui, 1000, false);
    CHECK(model->selected == 1 && agent_ui_session_on_page(ui, 0) == s && !agent_ui_session_on_page(ui, 1));
    CHECK(has_label(screen, "会话 1") && has_label(screen, "Bash  ·  运行命令"));
    CHECK(has_label(screen, "src\\panel.c") && has_label(screen, "src/测试.c"));
    click_label(platform, screen, "详情");
    lv_obj_t *overlay = lv_obj_get_parent(lv_obj_get_parent(find_label(screen, "关闭")));
    CHECK(has_label(overlay, "调用详情") && has_label(overlay, "#6   Bash") && has_label(overlay, "git status"));
    CHECK(!has_label(overlay, "#5   Edit") && !has_label(overlay, s->previous_tools[0].preview));
    click_label(platform, overlay, "关闭");
    click_label(platform, screen, "工具记录  ·  本轮 6 次");
    CHECK(agent_ui_details_visible(ui) && has_label(screen, "#6   Bash") && has_label(screen, "#4   Read"));
    CHECK(!has_label(overlay, s->previous_tools[0].preview) && has_label(overlay, "最近 3 条  ·  本轮 6 次"));
    /* The row moves down while the finger is still on the screen. */
    lv_area_t edit_row = label_area(overlay, "#5   Edit");
    int x = (edit_row.x1 + edit_row.x2) / 2, y = (edit_row.y1 + edit_row.y2) / 2;
    lv_tick_inc(40);
    agent_platform_pointer(platform, x, y, true);
    s->previous_tools[2] = s->previous_tools[1];
    s->previous_tools[1] = s->previous_tools[0];
    s->previous_tools[0] = (agent_past_tool_t){"Bash", "git status", {0}};
    s->previous_count = 3;
    s->tool_count = 7;
    strcpy(s->detail, "git log");
    agent_ui_update(ui, 1200, false);
    lv_tick_inc(40);
    agent_platform_pointer(platform, x, y, false);
    lv_timer_handler();
    CHECK(has_label(overlay, "#5   Edit") && has_label(overlay, s->previous_tools[1].preview));
    CHECK(!has_label(overlay, "git status") && !has_label(overlay, "git log"));
    s->previous_tools[0] = s->previous_tools[1];
    s->previous_tools[1] = s->previous_tools[2];
    s->previous_count = 2;
    s->tool_count = 6;
    strcpy(s->detail, "git status");
    agent_ui_update(ui, 1300, false);
    CHECK(has_label(overlay, s->previous_tools[0].preview) && !has_label(overlay, "#6   Bash"));
    CHECK(!has_label(overlay, "git status") && !has_label(overlay, "#4   Read"));
    click_label(platform, overlay, "工具记录");
    strcpy(s->previous_tools[1].preview, "new.c");
    agent_ui_update(ui, 1500, false);
    CHECK(has_label(overlay, "new.c") && !has_label(overlay, "src/测试.c"));
    click_label(platform, screen, "关闭");
    CHECK(has_label(screen, "new.c") && !has_label(screen, "src/测试.c"));

    s->context = (agent_context_t){.samples = {0, 82, 26}, .count = 3, .has_before = true,
                                   .has_after = true, .before = 82, .after = 26};
    agent_ui_update(ui, 1550, false);
    CHECK(has_label(screen, "上下文") && has_label(screen, "26%"));
    click_label(platform, screen, "26%");
    CHECK(agent_ui_page(ui) == DESK_CONTEXT && !agent_ui_details_visible(ui));
    CHECK(!agent_ui_dashboard_shows_provider(ui, AGENT_CLAUDE));
    s->context.samples[2] = 0;
    agent_ui_update(ui, 1600, false);
    click(platform, 429, 23);
    CHECK(agent_ui_page(ui) == DESK_HOME && has_label(screen, "0%"));
    click(platform, 80, 115);
    CHECK(has_label(screen, "#6   Bash"));
    click_label(platform, screen, "关闭");
    click_label(platform, screen, "0%");
    memset(&s->context, 0, sizeof(s->context));
    agent_ui_update(ui, 1700, false);
    CHECK(agent_ui_page(ui) == DESK_CONTEXT);
    click(platform, 429, 23);
    CHECK(agent_ui_page(ui) == DESK_HOME && has_label(screen, "上下文"));

    s->context = (agent_context_t){.tokens = 70200, .peak = 108000, .samples = {25, 100, 65}, .count = 3};
    agent_ui_update(ui, 1750, false);
    CHECK(agent_ui_log_window(ui) == 1000000);
    CHECK(has_label(screen, "7%") && !has_label(screen, "65%"));
    CHECK(label_area(screen, "上下文").x2 < 353 && label_area(screen, "7%").x1 > 353);
    const lv_font_t *meter_font = lv_obj_get_style_text_font(find_label(screen, "上下文"), LV_PART_MAIN);
    lv_font_glyph_dsc_t glyph;
    CHECK(lv_font_get_glyph_dsc(meter_font, &glyph, 0x4e0a, 0) && !glyph.is_placeholder);
    CHECK(lv_font_get_glyph_dsc(meter_font, &glyph, 0x4e0b, 0) && !glyph.is_placeholder);
    CHECK(lv_font_get_glyph_dsc(meter_font, &glyph, 0x6587, 0) && !glyph.is_placeholder);
    click(platform, 353, 53); /* Directly on the segmented meter. */
    CHECK(agent_ui_page(ui) == DESK_CONTEXT);
    click(platform, 352, 228); /* Neither choice in the gap. */
    CHECK(agent_ui_log_window(ui) == 1000000);
    click(platform, 290, 228);
    CHECK(agent_ui_log_window(ui) == 200000);
    click(platform, 429, 23);
    CHECK(has_label(screen, "35%"));
    click_label(platform, screen, "35%");
    click(platform, 404, 227);
    CHECK(agent_ui_log_window(ui) == 1000000);
    click(platform, 290, 228);
    /* A live status line sample can replace the scale choices mid-tap. */
    lv_tick_inc(40);
    agent_platform_pointer(platform, 404, 227, true);
    s->context = (agent_context_t){.samples = {42}, .count = 1};
    agent_ui_update(ui, 1760, false);
    lv_tick_inc(40);
    agent_platform_pointer(platform, 404, 227, false);
    CHECK(agent_ui_log_window(ui) == 200000 && agent_ui_page(ui) == DESK_CONTEXT);
    click(platform, 404, 227); /* Reported percentages have no scale selector. */
    CHECK(agent_ui_log_window(ui) == 200000);
    click(platform, 429, 23);
    CHECK(has_label(screen, "42%") && !has_label(screen, "35%"));
    s->context = (agent_context_t){.tokens = 1999, .peak = 1999, .samples = {100}, .count = 1};
    agent_ui_update(ui, 1770, false);
    CHECK(has_label(screen, "<1%"));
    s->context.tokens = s->context.peak = 2000;
    agent_ui_update(ui, 1775, false);
    CHECK(has_label(screen, "1%"));
    s->context.tokens = s->context.peak = 200000;
    agent_ui_update(ui, 1780, false);
    CHECK(has_label(screen, "100%"));
    agent_ui_set_log_window(ui, 0);
    CHECK(agent_ui_log_window(ui) == 1000000);
    click_label(platform, screen, "上下文");
    s->context.peak = s->context.tokens = UINT32_MAX;
    agent_ui_update(ui, 1800, false);
    click(platform, 429, 23);
    CHECK(agent_ui_page(ui) == DESK_HOME && has_label(screen, ">100%"));
    memset(&s->context, 0, sizeof(s->context));

    agent_session_t *cx = &model->sessions[0], *other = &model->sessions[2];
    strcpy(cx->session_id, "codex-0123456789abcdef01234567");
    agent_session_transition(cx, AGENT_WORKING, "运行命令", "codex test", 2000);
    *other = *s;
    strcpy(other->session_id, "claude-0123456789abcdef01239876");
    agent_session_transition(other, AGENT_IDLE, "等待输入", "", 2000);
    agent_ui_update(ui, 2000, false);
    CHECK(has_label(screen, "CLAUDE CODE  abcd") && has_label(screen, "CLAUDE CODE  9876"));
    CHECK(has_label(screen, "运行 2") && has_label(screen, "上下文") && has_label(screen, "工具 6 次"));
    lv_obj_update_layout(screen);
    CHECK(label_area(screen, "工具 6 次").x2 < label_area(screen, "上下文").x1);
    click(platform, 450, 19);
    CHECK(has_label(screen, "Token 用量") && has_label(screen, "显示时间"));
    click_label(platform, screen, "返回");
    CHECK(has_label(screen, "会话 3") && has_label(screen, "CODEX") && has_label(screen, "运行 2"));
    CHECK(agent_ui_session_on_page(ui, 0) == cx && agent_ui_session_on_page(ui, 1) == s);
    agent_session_transition(s, AGENT_DONE, "本轮回复结束", s->detail, 3000);
    agent_ui_set_idle_seconds(ui, 30);
    agent_ui_update(ui, 3000, false);
    agent_ui_update(ui, 33000, false);
    CHECK(!agent_ui_clock_visible(ui)); /* A live Codex task keeps the shared dashboard awake. */
    agent_session_transition(cx, AGENT_DONE, "本轮回复结束", cx->detail, 33000);
    agent_ui_update(ui, 33000, false);
    agent_ui_update(ui, 63000, false);
    CHECK(agent_ui_clock_visible(ui));
    agent_session_transition(s, AGENT_WAITING, "请回到终端确认", s->detail, 64000);
    agent_ui_update(ui, 64000, false);
    CHECK(!agent_ui_clock_visible(ui) && has_label(screen, "请回到终端确认"));

    interaction_capture_t capture = {.accept = true};
    agent_interaction_t *r = &model->interactions[0];
    init_interaction(r, 'a', "desk-demo");
    strcpy(r->session_id, s->session_id);
    strcpy(r->preview, "git diff");
    r->expires_ms = 70100;
    model->interaction_count = 1;
    agent_ui_update(ui, 64100, false);
    CHECK(!has_label(screen, "审批")); /* Read-only simulator. */
    agent_ui_set_interaction_callback(ui, capture_interaction, &capture);
    agent_ui_update(ui, 64101, false);
    CHECK(has_label(screen, "Bash  ·  剩余 6 秒") && has_label(screen, "git diff"));
    click(platform, 80, 115);
    CHECK(agent_ui_details_visible(ui) && has_label(screen, "git status"));
    click_label(platform, screen, "关闭");
    CHECK(has_label(screen, "git diff"));
    /* Never redirect a touch in progress to a replacement request. */
    lv_tick_inc(40);
    agent_platform_pointer(platform, 396, 137, true);
    r->id[0] = 'b';
    agent_ui_update(ui, 65000, false);
    lv_tick_inc(40);
    agent_platform_pointer(platform, 396, 137, false);
    CHECK(!has_label(screen, "工具审批") && !capture.calls);
    agent_ui_update(ui, 66100, false);
    click_label(platform, screen, "审批");
    CHECK(has_label(screen, "desk-demo  abcd") && has_label(screen, "剩余 4 秒"));
    agent_ui_update(ui, 69101, false);
    CHECK(has_label(screen, "剩余 1 秒"));
    agent_ui_update(ui, 70100, false);
    click_label(platform, screen, "允许一次");
    CHECK(!capture.calls && has_label(screen, "请求已结束"));
    click_label(platform, screen, "返回");
    CHECK(!has_label(screen, "审批") && has_label(screen, "git status"));
    init_interaction(r, 'c', "desk-demo");
    strcpy(r->session_id, other->session_id);
    r->expires_ms = 95000;
    r->is_question = true;
    r->question_count = 1;
    r->questions[0].option_count = 2;
    strcpy(r->questions[0].text, "Pick a color");
    strcpy(r->questions[0].options[0].label, "Blue");
    strcpy(r->questions[0].options[1].label, "Red");
    agent_ui_update(ui, 71000, false);
    CHECK(!has_label(screen, "回答") && has_label(screen, "待处理 1") && has_label(screen, "待确认 2"));
    click_label(platform, screen, "待确认 2");
    CHECK(model->selected == 2 && has_label(screen, "回答") && has_label(screen, "Pick a color"));
    click_label(platform, screen, "回答");
    click_label(platform, screen, "Blue");
    click_label(platform, screen, "提交");
    CHECK(capture.calls == 1 && !strcmp(capture.id, r->id) && !strcmp(capture.action, "answer") && capture.masks[0] == 1);
    model->interaction_count = 0;
    agent_ui_update(ui, 72000, false);
    click_label(platform, screen, "返回");
    live_source_init(&source, model, 73000);
    strcpy(cx->session_id, "codex-0123456789abcdef01234567");
    agent_session_transition(cx, AGENT_WORKING, "运行命令", "codex test", 73000);
    agent_ui_update(ui, 73000, false);
    CHECK(has_label(screen, "会话 1") && has_label(screen, "已连接"));
    CHECK(agent_ui_dashboard_shows_provider(ui, AGENT_CODEX));
    CHECK(agent_ui_session_on_page(ui, 0) == cx && has_label(screen, "运行 1"));
    click_label(platform, screen, "上下文");
    CHECK(agent_ui_page(ui) == DESK_CONTEXT);
    cx->context = (agent_context_t){.samples = {0, 37}, .count = 2};
    agent_ui_update(ui, 73050, false);
    CHECK(agent_ui_page(ui) == DESK_CONTEXT);
    click(platform, 429, 23);
    CHECK(has_label(screen, "上下文") && has_label(screen, "37%"));
    click_label(platform, screen, "37%");
    agent_session_transition(cx, AGENT_OFFLINE, "", "", 73100);
    agent_ui_update(ui, 73100, false);
    CHECK(agent_ui_page(ui) == DESK_HOME && !has_label(screen, "37%") && !has_label(screen, "上下文"));
    agent_ui_destroy(ui);
}

static void count_display_flush(lv_event_t *event)
{
    ++*(unsigned *)lv_event_get_user_data(event);
}

static void review_workflow(agent_platform_t *platform, agent_model_t *model)
{
    live_source_t source;
    live_source_init(&source, model, 0);
    lv_obj_t *screen = lv_screen_active();
    agent_session_t *s = &model->sessions[1];
    strcpy(s->session_id, "claude-0123456789abcdef0123abcd");
    strcpy(s->project, "desk-demo");
    agent_session_transition(s, AGENT_WORKING, "运行命令", "git diff", 0);
    s->tool_count = 6;
    strcpy(s->last_tool, "Bash");
    s->previous_count = 2;
    s->previous_tools[0] = (agent_past_tool_t){"Edit", "src/main.c", {AGENT_RESULT_OK, 42, true}};
    s->previous_tools[1] = (agent_past_tool_t){"Bash", "pytest -q", {AGENT_RESULT_FAILED, 1280, true}};
    s->changed_count = 2;
    strcpy(s->changed_files[0], "src/main.c");
    strcpy(s->changed_files[1], "simulator\\src\\测试.c");
    agent_ui_t *ui = agent_ui_create(screen, model);
    CHECK(ui);
    agent_ui_update(ui, 0, false);
    CHECK(has_label(screen, "改动文件 2") && has_label(screen, "main.c"));
    CHECK(has_label(screen, LV_SYMBOL_OK) && has_label(screen, LV_SYMBOL_CLOSE));
    click(platform, 75, 225);
    CHECK(agent_ui_details_visible(ui) && has_label(screen, "本轮最近 2 个文件"));
    lv_obj_t *overlay = lv_obj_get_parent(lv_obj_get_parent(find_label(screen, "关闭")));
    CHECK(has_label(overlay, "测试.c") && has_label(overlay, "simulator\\src\\") && !has_label(overlay, "git diff"));
    click_label(platform, overlay, "工具记录");
    CHECK(has_label(overlay, "#6   Bash") && has_label(overlay, "成功  ·  42ms") && has_label(overlay, "失败  ·  1.2s"));
    s->last_outcome = (agent_tool_outcome_t){AGENT_RESULT_OK, 0, true};
    agent_ui_update(ui, 1250, false);
    CHECK(has_label(overlay, "成功  ·  0ms"));
    s->last_outcome = (agent_tool_outcome_t){.status = AGENT_RESULT_FAILED};
    agent_ui_update(ui, 1500, false);
    CHECK(has_label(overlay, "失败") && !has_label(overlay, "成功  ·  0ms"));

    /* The opaque sheet must not keep flushing the hidden timer and sprite. */
    lv_refr_now(NULL);
    unsigned flushes = 0;
    lv_display_t *display = lv_display_get_default();
    lv_display_add_event_cb(display, count_display_flush, LV_EVENT_FLUSH_START, &flushes);
    for (unsigned i = 0; i < 12; ++i) {
        lv_tick_inc(180);
        agent_ui_update(ui, 2000 + i * 180, false);
        lv_timer_handler();
        lv_refr_now(NULL);
    }
    CHECK(flushes == 0);
    CHECK(lv_display_remove_event_cb_with_user_data(display, count_display_flush, &flushes) == 1);

    click_label(platform, overlay, "改动文件 2");
    CHECK(has_label(overlay, "main.c") && !has_label(overlay, "失败"));
    strcpy(s->changed_files[0], "README.md");
    agent_ui_update(ui, 4500, false);
    CHECK(has_label(overlay, "README.md") && !has_label(overlay, "main.c"));
    click_label(platform, overlay, "关闭");
    agent_session_transition(s, AGENT_ERROR, "工具返回错误", "git diff", 4550);
    agent_ui_update(ui, 4550, false);
    CHECK(has_label(screen, "Bash  ·  失败"));
    s->last_outcome = (agent_tool_outcome_t){AGENT_RESULT_OK, 2540, true};
    agent_session_transition(s, AGENT_DONE, "本轮回复结束", "git diff", 4600);
    agent_ui_update(ui, 4600, false);
    CHECK(has_label(screen, "Bash  ·  成功  ·  2.5s"));
    /* A pending permission can replace the latest tool while files remain available. */
    s->last_tool[0] = 0;
    strcpy(s->changed_files[0], "README.txt");
    agent_session_transition(s, AGENT_WAITING, "请回到终端确认", "git add .", 4650);
    agent_ui_update(ui, 4650, false);
    CHECK(has_label(screen, "README.txt"));
    click(platform, 75, 225);
    CHECK(has_label(overlay, "README.txt"));
    agent_session_transition(s, AGENT_WORKING, "运行命令", "", 4700);
    s->changed_count = s->previous_count = s->tool_count = 0;
    s->last_tool[0] = s->detail[0] = 0;
    s->last_outcome = (agent_tool_outcome_t){0};
    agent_ui_update(ui, 4800, false);
    CHECK(has_label(overlay, "会话详情") && !has_label(overlay, "README.md"));
    click_label(platform, overlay, "关闭");
    CHECK(!has_label(screen, "改动文件 2") && !has_label(screen, "main.c") && !has_label(screen, "工具记录"));

    model->session_count = 5;
    for (size_t i = 0; i < model->session_count; ++i) {
        if (i == 1) continue;
        agent_session_t *other = &model->sessions[i];
        other->agent = AGENT_CODEX;
        snprintf(other->session_id, sizeof(other->session_id), "codex-%024x", (unsigned)i);
        snprintf(other->project, sizeof(other->project), "code-%u", (unsigned)i);
        agent_session_transition(other, AGENT_WORKING, "运行命令", "git status", 0);
    }
    model->selected = 0;
    agent_ui_update(ui, 5000, false);
    swipe(platform, 80, 92, 212, 92);
    CHECK(model->selected == 4 && agent_ui_session_page(ui) == 1 && !agent_ui_details_visible(ui));
    swipe(platform, 338, 91, 124, 91);
    CHECK(model->selected == 0 && agent_ui_session_page(ui) == 0);
    swipe(platform, 310, 135, 180, 135);
    CHECK(model->selected == 1 && !agent_ui_details_visible(ui));
    interaction_capture_t capture = {.accept = true};
    model->interaction_count = 1;
    agent_interaction_t *request = &model->interactions[0];
    init_interaction(request, 'a', s->project);
    strcpy(request->session_id, s->session_id);
    request->expires_ms = 30000;
    agent_ui_set_interaction_callback(ui, capture_interaction, &capture);
    agent_ui_update(ui, 5100, false);
    CHECK(has_label(screen, "审批"));
    swipe(platform, 401, 136, 196, 136);
    CHECK(model->selected == 2 && !has_label(screen, "工具审批") && !capture.calls);
    swipe(platform, 315, 139, 310, 65);
    CHECK(model->selected == 2 && !agent_ui_details_visible(ui));
    agent_ui_destroy(ui);
}

static void daily_shortcuts(agent_platform_t *platform, agent_model_t *model)
{
    live_source_t source;
    live_source_init(&source, model, 0);
    lv_obj_t *screen = lv_screen_active();
    agent_ui_t *ui = agent_ui_create(screen, model);
    CHECK(ui);
    struct tm now = {.tm_year = 126, .tm_mon = 11, .tm_mday = 13, .tm_hour = 9, .tm_min = 59};
    model->daily_tokens = (agent_daily_tokens_t){.date = "2026-12-13", .total = 143000};
    model->daily_completed = (agent_daily_completed_t){.date = "2026-12-13", .counts = {4, 14}};
    agent_ui_set_clock_time(ui, &now);
    agent_ui_update(ui, 0, false);
    CHECK(has_label(screen, "09:59") && has_label(screen, "今日用量  ·  143k Token"));
    CHECK(has_label(screen, "完成 14 轮") && has_label(screen, "完成 4 轮"));
    click_label(platform, screen, "桌面时钟");
    CHECK(agent_ui_clock_visible(ui));
    click(platform, 215, 102);
    CHECK(!agent_ui_clock_visible(ui));
    strcpy(model->sessions[0].session_id, "codex-0123456789abcdef01234567");
    agent_session_transition(&model->sessions[0], AGENT_IDLE, "等待输入", "", 0);
    agent_ui_update(ui, 500, false);
    CHECK(!has_label(screen, "桌面时钟") && has_label(screen, "今日用量  ·  143k Token"));
    click(platform, 243, 208);
    CHECK(agent_ui_token_history_visible(ui));
    click_label(platform, screen, "返回");
    CHECK(!agent_ui_settings_visible(ui) && has_label(screen, "完成 14 轮"));
    strcpy(model->sessions[1].session_id, "claude-0123456789abcdef01234567");
    agent_session_transition(&model->sessions[1], AGENT_THINKING, "分析任务", "", 0);
    agent_ui_update(ui, 750, false);
    CHECK(has_label(screen, "完成 18 轮") && has_label(screen, "143k Token"));
    CHECK(label_area(screen, "143k Token").x1 >= 320);
    click(platform, 395, 217);
    CHECK(agent_ui_token_history_visible(ui));
    click_label(platform, screen, "返回");
    CHECK(!agent_ui_settings_visible(ui));
    now.tm_mday = 14;
    agent_ui_set_clock_time(ui, &now);
    agent_ui_update(ui, 1000, false);
    CHECK(!has_label(screen, "完成 18 轮") && !has_label(screen, "143k Token"));
    strcpy(model->sessions[0].session_id, "offline-codex-1");
    agent_session_transition(&model->sessions[0], AGENT_OFFLINE, "", "", 1000);
    agent_ui_update(ui, 1200, false);
    CHECK(has_label(screen, "等待同步") && !has_label(screen, "完成 14 轮"));
    strcpy(model->daily_tokens.date, "2026-12-14");
    model->daily_tokens.total = 0;
    agent_ui_update(ui, 1500, false);
    CHECK(has_label(screen, "今日用量  ·  0 Token"));
    agent_ui_destroy(ui);
}

/* Exercise large previews after visiting a full model list. */
static void claude_capacity(agent_platform_t *platform, agent_ui_t *ui, agent_model_t *model)
{
    live_source_t source;
    live_source_init(&source, model, 0);
    model->session_count = AGENT_SESSION_LIMIT;
    for (size_t i = 0; i < model->session_count; ++i) {
        agent_session_t *s = &model->sessions[i];
        s->agent = AGENT_CLAUDE;
        snprintf(s->session_id, sizeof(s->session_id), "claude-%024x", (unsigned)i);
        strcpy(s->project, "shared-project");
        agent_session_transition(s, AGENT_WAITING, "请回到终端确认", "", 0);
        memset(s->detail, 'x', 1536);
        strcpy(s->last_tool, "Bash");
        s->tool_count = 1234;
        s->last_outcome = (agent_tool_outcome_t){AGENT_RESULT_OK, 102400, true};
        s->changed_count = AGENT_CHANGED_FILE_LIMIT;
        for (size_t j = 0; j < s->changed_count; ++j) {
            memset(s->changed_files[j], 'p', sizeof(s->changed_files[j]) - 1);
            strcpy(s->changed_files[j] + sizeof(s->changed_files[j]) - 10, "/sample.c");
        }
        s->previous_count = AGENT_PAST_TOOL_LIMIT;
        for (size_t j = 0; j < s->previous_count; ++j) {
            strcpy(s->previous_tools[j].name, "Read");
            s->previous_tools[j].outcome = (agent_tool_outcome_t){AGENT_RESULT_FAILED, 86400000, true};
            memset(s->previous_tools[j].preview, 'p', sizeof(s->previous_tools[j].preview) - 1);
        }
    }
    model->interaction_count = AGENT_INTERACTION_LIMIT;
    for (size_t i = 0; i < model->interaction_count; ++i) {
        agent_interaction_t *request = &model->interactions[i];
        init_interaction(request, (char)('1' + i), "shared-project");
        strcpy(request->session_id, model->sessions[i].session_id);
        memset(request->detail, 'y', sizeof(request->detail) - 1);
        request->expires_ms = 25000;
    }
    interaction_capture_t capture = {.accept = true};
    lv_obj_t *screen = lv_screen_active();
    agent_ui_set_interaction_callback(ui, capture_interaction, &capture);
    agent_ui_update(ui, 100, false);
    lv_refr_now(NULL);
    lv_mem_monitor_t before, after;
    lv_mem_monitor(&before);
    for (unsigned round = 1; round <= 4; ++round) {
        agent_ui_update(ui, round * 1000, false);
        click(platform, 80, 115);
        click_label(platform, screen, "工具记录");
        CHECK(has_label(screen, "本轮 1234 次") && has_label(screen, "#1230   Read"));
        CHECK(has_label(screen, "成功  ·  1m 42s") && has_label(screen, "失败  ·  24h 00m"));
        click_label(platform, screen, "改动文件 5");
        CHECK(has_label(screen, "本轮最近 5 个文件") && has_label(screen, "sample.c"));
        click_label(platform, screen, "关闭");
        click_label(platform, screen, "审批");
        CHECK(has_label(screen, "工具审批") && has_label(screen, model->interactions[0].detail));
        click_label(platform, screen, "返回");
        CHECK(has_label(screen, "待处理"));
        click_label(platform, screen, "返回");
        CHECK(has_label(screen, "待处理 8") && !capture.calls);
    }
    lv_refr_now(NULL);
    lv_mem_monitor(&after);
    CHECK(after.free_size + 2048 >= before.free_size);
    agent_ui_set_interaction_callback(ui, NULL, NULL);
}

typedef struct {
    desk_sound_command_t last;
    unsigned plays, stops;
} sound_capture_t;

static void capture_sound(void *context, desk_sound_command_t command)
{
    sound_capture_t *capture = context;
    capture->last = command;
    if (command.volume) ++capture->plays;
    else ++capture->stops;
}

static void sound_workflow(agent_platform_t *platform, agent_model_t *model)
{
    live_source_t source;
    live_source_init(&source, model, 0);
    lv_obj_t *screen = lv_screen_active();
    agent_ui_t *ui = agent_ui_create(screen, model);
    sound_capture_t capture = {0};
    CHECK(ui && agent_ui_sound_settings(ui).volume == 25);
    CHECK(agent_ui_fonts_cover("声音音量静音取消离席事件提醒试听提示音音频不可用待确认出错本轮结束"));
    click(platform, 450, 19);
    click_label(platform, screen, "声音");
    CHECK(has_label(screen, "音频不可用") && !has_label(screen, "空闲时钟"));
    CHECK(!agent_ui_preview_sound(ui, AGENT_CODEX, DESK_SOUND_DONE));
    agent_ui_set_sound_callback(ui, capture_sound, &capture);
    CHECK(has_label(screen, "试听提示音") && has_label(screen, "音量  25%"));
    for (int k = 0; k < DESK_SOUND_COUNT; ++k) {
        for (int p = 0; p < AGENT_PROVIDER_COUNT; ++p) {
            click(platform, 232 + p * 131, 146 + k * 48); /* Include the play icons. */
            CHECK(capture.plays == (unsigned)(k * 2 + p + 1));
            CHECK(capture.last.volume == 25 && capture.last.kind == (desk_sound_kind_t)k &&
                  capture.last.provider == (agent_kind_t)p);
        }
        click(platform, 175, 146 + k * 48);
        CHECK(!(agent_ui_sound_settings(ui).alerts & (1u << k)));
    }
    CHECK(!agent_ui_sound_settings(ui).alerts);
    click_label(platform, screen, "待确认");
    CHECK(agent_ui_sound_settings(ui).alerts == (1 << DESK_SOUND_WAIT));
    click(platform, 440, 71);
    CHECK(agent_ui_sound_settings(ui).volume == 30);
    click(platform, 132, 71);
    CHECK(agent_ui_sound_settings(ui).volume == 25);
    swipe(platform, 230, 71, 400, 71);
    CHECK(agent_ui_sound_settings(ui).volume == 100);
    click(platform, 440, 71);
    CHECK(agent_ui_sound_settings(ui).volume == 100);
    click(platform, 170, 71);
    CHECK(!agent_ui_sound_settings(ui).volume && has_label(screen, "音量为 0"));
    click(platform, 270, 242);
    CHECK(capture.plays == 6);
    click(platform, 287, 71);
    CHECK(agent_ui_sound_settings(ui).volume == 50);
    click(platform, 270, 242); /* Testing a disabled automatic event is allowed. */
    CHECK(capture.plays == 7 && capture.last.volume == 50 && capture.last.kind == DESK_SOUND_DONE);
    click_label(platform, screen, "静音");
    CHECK(!capture.last.volume && agent_ui_sound_settings(ui).muted && has_label(screen, "已静音"));
    click(platform, 270, 242);
    desk_sound_events_t wait = desk_sound_event(AGENT_CLAUDE, AGENT_WAITING);
    desk_sound_events_t done = desk_sound_event(AGENT_CODEX, AGENT_DONE);
    agent_ui_queue_sounds(ui, wait);
    agent_ui_update(ui, 1000, false);
    CHECK(capture.plays == 7);
    click_label(platform, screen, "取消静音");
    click_label(platform, screen, "离席静音  开");
    CHECK(!agent_ui_sound_settings(ui).quiet_away && agent_ui_sound_settings(ui).volume == 50);
    click_label(platform, screen, "返回设置");
    CHECK(has_label(screen, "50%") && has_label(screen, "空闲时钟"));
    click_label(platform, screen, "50%");
    CHECK(has_label(screen, "离席静音  关") && !has_label(screen, "空闲时钟"));
    agent_ui_settings_back(ui);
    agent_ui_settings_back(ui);
    CHECK(!agent_ui_settings_visible(ui));
    agent_ui_queue_sounds(ui, done);
    agent_ui_update(ui, 2000, false);
    CHECK(capture.plays == 7); /* No muted backlog, no disabled completion. */
    agent_ui_set_sound_settings(ui, desk_sound_defaults());
    agent_ui_queue_sounds(ui, done);
    agent_ui_update(ui, 3000, false);
    CHECK(capture.plays == 8 && capture.last.kind == DESK_SOUND_DONE);
    agent_ui_queue_sounds(ui, wait);
    agent_ui_update(ui, 3100, false); /* A request can interrupt a completion. */
    CHECK(capture.plays == 9 && capture.last.kind == DESK_SOUND_WAIT);
    agent_ui_queue_sounds(ui, wait | done);
    agent_ui_update(ui, 3200, false);
    CHECK(capture.plays == 9);
    click(platform, 450, 19);
    click_label(platform, screen, "离席");
    CHECK(agent_ui_page(ui) == DESK_AWAY && !capture.last.volume);
    agent_ui_queue_sounds(ui, wait);
    agent_ui_update(ui, 5000, false);
    CHECK(capture.plays == 9 && !agent_ui_preview_sound(ui, AGENT_CODEX, DESK_SOUND_DONE));
    click(platform, 235, 238);
    agent_ui_update(ui, 6000, false);
    CHECK(capture.plays == 9);
    agent_ui_destroy(ui);
}

static void radar_workflow(agent_platform_t *platform, agent_model_t *model)
{
    live_source_t source;
    live_source_init(&source, model, 0);
    agent_session_t *s = &model->sessions[0];
    strcpy(s->session_id, "codex-radar-0001");
    strcpy(s->project, "workspace");
    strcpy(s->session_name, "雷达测试");
    agent_session_transition(s, AGENT_WORKING, "Run", "ctest", 0);
    lv_obj_t *screen = lv_screen_active();
    agent_ui_t *ui = agent_ui_create(screen, model);
    CHECK(ui && agent_ui_radar_auto(ui));
    agent_ui_update(ui, 0, false);
    click(platform, 450, 19);
    CHECK(has_label(screen, "离线"));
    click_label(platform, screen, "离线"); /* The status belongs to the same tile. */
    CHECK(has_label(screen, "未连接") && has_label(screen, "自动离席  开"));
    CHECK(!has_label(screen, "空闲时钟") && !has_label(screen, "主题"));
    click_label(platform, screen, "标定座位");
    CHECK(!agent_radar_calibrated(agent_ui_get_radar_seat(ui)));
    const agent_radar_point_t people[] = {{980, 1910}, {-120, 700}, {50, 5200}};
    agent_ui_radar_sample(ui, AGENT_RADAR_SEATED, people, 3);
    CHECK(has_label(screen, "已入座") && has_label(screen, "检测目标  3"));
    click_label(platform, screen, "标定座位");
    agent_radar_point_t seat = agent_ui_get_radar_seat(ui);
    CHECK(seat.x == -120 && seat.y == 700 && has_label(screen, "座位已标定"));
    click_label(platform, screen, "恢复默认");
    CHECK(!agent_radar_calibrated(agent_ui_get_radar_seat(ui)));
    click_label(platform, screen, "自动离席  开");
    CHECK(!agent_ui_radar_auto(ui) && has_label(screen, "自动离席  关"));
    click_label(platform, screen, "返回设置");
    CHECK(has_label(screen, "在线") && !has_label(screen, "离线"));
    agent_ui_radar_sample(ui, AGENT_RADAR_OFFLINE, NULL, 0);
    CHECK(has_label(screen, "离线") && !has_label(screen, "在线"));
    click(platform, 340, 180);
    CHECK(has_label(screen, "毫米波雷达"));
    agent_ui_settings_back(ui);
    CHECK(has_label(screen, "雷达") && !has_label(screen, "毫米波雷达"));
    click_label(platform, screen, "返回");
    agent_ui_radar_sample(ui, AGENT_RADAR_AWAY, NULL, 0);
    agent_ui_update(ui, 100, false);
    CHECK(agent_ui_page(ui) == DESK_HOME);
    agent_ui_set_radar_auto(ui, true);
    agent_ui_update(ui, 200, false);
    CHECK(agent_ui_page(ui) == DESK_HOME);

    /* End-to-end: real LD2450 decoder, active task, empty reports, a
     * disconnect while away, and a completion on the last return frame. */
    ld2450_t radar = {0};
    for (uint64_t t = 300; t <= 16000; t += 100) {
        radar_demo_frame(ui, &radar, t <= 800, t);
        agent_ui_update(ui, t, false);
        CHECK(agent_ui_page(ui) == (t == 16000 ? DESK_AWAY : DESK_HOME));
    }
    CHECK(!agent_ui_clock_visible(ui));
    ld2450_update(&radar, NULL, 0, 18000);
    agent_ui_radar_sample(ui, radar.presence, radar.points, radar.targets);
    agent_ui_update(ui, 18000, false);
    CHECK(radar.presence == AGENT_RADAR_OFFLINE && agent_ui_page(ui) == DESK_AWAY);
    for (uint64_t t = 18100; t <= 18300; t += 100) {
        if (t == 18300) agent_session_transition(s, AGENT_DONE, "", "", t);
        radar_demo_frame(ui, &radar, true, t);
        agent_ui_update(ui, t, false);
        CHECK(agent_ui_page(ui) == (t == 18300 ? DESK_REVIEW : DESK_AWAY));
    }
    click(platform, 130, 113);
    CHECK(agent_ui_page(ui) == DESK_HOME && model->selected == 0);
    agent_ui_radar_sample(ui, AGENT_RADAR_AWAY, NULL, 0);
    agent_ui_update(ui, 20000, false);
    CHECK(agent_ui_page(ui) == DESK_HOME); /* Preserve the previous journal. */
    click(platform, 450, 19);
    click_label(platform, screen, "回顾");
    click(platform, 435, 25);
    agent_ui_update(ui, 21000, false);
    CHECK(agent_ui_page(ui) == DESK_HOME);

    /* Manual mode and the return button always win. */
    click(platform, 450, 19);
    click_label(platform, screen, "离席");
    agent_ui_radar_sample(ui, AGENT_RADAR_SEATED, people, 3);
    agent_ui_update(ui, 22000, false);
    CHECK(agent_ui_page(ui) == DESK_AWAY);
    click(platform, 235, 238);
    CHECK(agent_ui_page(ui) == DESK_REVIEW);
    click(platform, 435, 25);
    agent_ui_set_idle_seconds(ui, 30);
    agent_ui_update(ui, 23000, false);
    agent_ui_update(ui, 53000, false);
    CHECK(agent_ui_clock_visible(ui));
    agent_ui_radar_sample(ui, AGENT_RADAR_AWAY, NULL, 0);
    agent_ui_update(ui, 54000, false);
    CHECK(agent_ui_page(ui) == DESK_AWAY && !agent_ui_clock_visible(ui));
    click(platform, 235, 238);
    click(platform, 435, 25);
    agent_ui_update(ui, 55000, false);
    CHECK(agent_ui_page(ui) == DESK_HOME);
    agent_ui_radar_sample(ui, AGENT_RADAR_SEATED, people, 3);
    agent_ui_update(ui, 56000, false);
    agent_ui_details(ui, true);
    agent_ui_radar_sample(ui, AGENT_RADAR_AWAY, NULL, 0);
    agent_ui_update(ui, 57000, false);
    CHECK(agent_ui_details_visible(ui) && agent_ui_page(ui) == DESK_HOME);
    agent_ui_details(ui, false);
    agent_ui_update(ui, 58000, false);
    CHECK(agent_ui_page(ui) == DESK_AWAY);
    agent_ui_destroy(ui);
}

static void idle_preferences(agent_platform_t *platform, agent_model_t *model)
{
    lv_obj_t *screen = lv_screen_active();
    memset(model, 0, sizeof(*model));
    agent_ui_t *ui = agent_ui_create(screen, model);
    CHECK(ui && agent_ui_idle_seconds(ui) == 60);
    agent_ui_set_idle_seconds(ui, 42);
    CHECK(agent_ui_idle_seconds(ui) == 60);
    click(platform, 450, 19);
    click_label(platform, screen, "5 分钟");
    CHECK(agent_ui_idle_seconds(ui) == 300);
    click_label(platform, screen, "返回");
    agent_ui_update(ui, 0, false);
    agent_ui_update(ui, 299999, false);
    CHECK(!agent_ui_clock_visible(ui));
    agent_ui_update(ui, 300000, false);
    CHECK(agent_ui_clock_visible(ui));
    click(platform, 200, 140);
    click(platform, 450, 19);
    click_label(platform, screen, "30 秒");
    CHECK(agent_ui_idle_seconds(ui) == 30);
    agent_ui_update(ui, 0, false);
    agent_ui_update(ui, 60000, false);
    CHECK(!agent_ui_clock_visible(ui));
    click_label(platform, screen, "返回");
    agent_ui_update(ui, 60000, false);
    agent_ui_update(ui, 89999, false);
    CHECK(!agent_ui_clock_visible(ui));
    agent_ui_update(ui, 90000, false);
    CHECK(agent_ui_clock_visible(ui));
    model->interaction_count = 1;
    agent_ui_update(ui, 90001, false);
    CHECK(!agent_ui_clock_visible(ui));
    model->interaction_count = 0;
    click(platform, 450, 19);
    click_label(platform, screen, "手动");
    click_label(platform, screen, "返回");
    agent_ui_update(ui, 100000, false);
    agent_ui_update(ui, 900000, false);
    CHECK(!agent_ui_clock_visible(ui) && agent_ui_idle_seconds(ui) == 0);
    agent_ui_enter_clock(ui);
    swipe(platform, 340, 236, 110, 236);
    CHECK(agent_ui_clock_visible(ui));
    click_label(platform, screen, "今日 Token");
    CHECK(agent_ui_token_history_visible(ui));
    click_label(platform, screen, "返回");
    CHECK(agent_ui_clock_visible(ui));
    click(platform, 200, 130);
    CHECK(!agent_ui_clock_visible(ui));
    agent_ui_set_idle_seconds(ui, 30);
    agent_session_transition(&model->sessions[0], AGENT_ERROR, "Failed", "details", 900000);
    agent_ui_update(ui, 900000, false);
    agent_ui_update(ui, 929999, false);
    click_label(platform, screen, "出错 1");
    agent_ui_update(ui, 930000, false);
    CHECK(!agent_ui_clock_visible(ui));
    click(platform, 80, 115);
    agent_ui_update(ui, 960000, false);
    CHECK(agent_ui_details_visible(ui) && !agent_ui_clock_visible(ui));
    click_label(platform, screen, "关闭");
    agent_ui_update(ui, 960001, false);
    agent_ui_update(ui, 990001, false);
    CHECK(agent_ui_clock_visible(ui));
    click_label(platform, screen, "今日 Token");
    agent_session_transition(&model->sessions[0], AGENT_WORKING, "", "", 990002);
    agent_ui_update(ui, 990002, false);
    CHECK(agent_ui_token_history_visible(ui));
    click_label(platform, screen, "返回");
    CHECK(!agent_ui_clock_visible(ui) && !agent_ui_settings_visible(ui));
    agent_ui_destroy(ui);
}

static void theme_settings(agent_platform_t *platform, agent_ui_t *ui, const agent_model_t *model)
{
    static const struct { agent_theme_id_t theme; int x; const char *name; } choices[] = {
        {AGENT_THEME_ORANGE, 183, "胖橘"}, {AGENT_THEME_TABBY, 297, "山狸"},
        {AGENT_THEME_PANDA, 411, "墨团"}, {AGENT_THEME_DEFAULT, 69, "双子"}
    };
    lv_obj_t *screen = lv_screen_active();
    lv_obj_t *root = lv_obj_get_child(screen, 0);
    lv_color_t original = lv_obj_get_style_bg_color(root, LV_PART_MAIN);
    size_t selected = model->selected;

    CHECK(agent_ui_get_theme(ui) == AGENT_THEME_DEFAULT && !agent_ui_settings_visible(ui));
    click(platform, 450, 19);
    CHECK(agent_ui_settings_visible(ui) && !agent_ui_details_visible(ui));
    CHECK(has_label(screen, "设置") && has_label(screen, "主题") && has_label(screen, "返回"));
    CHECK(has_label(screen, "双子") && !has_label(screen, "胖橘"));
    CHECK(!has_label(screen, "山狸") && !has_label(screen, "墨团") && !has_label(screen, "已选"));
    static const char *const titles[] = {"显示时间", "街景", "离席", "主题", "Token 用量", "雷达"};
    lv_area_t tiles[6];
    for (size_t i = 0; i < 6; ++i) {
        lv_area_t text = label_area(screen, titles[i]);
        lv_obj_t *body = lv_obj_get_parent(find_label(screen, titles[i]));
        lv_obj_get_coords(body, &tiles[i]);
        CHECK(lv_obj_has_flag(body, LV_OBJ_FLAG_CLICKABLE));
        CHECK(lv_area_get_width(&tiles[i]) >= 140 && lv_area_get_height(&tiles[i]) >= 48);
        CHECK(tiles[i].y1 > 44 && tiles[i].y2 < 220 && tiles[i].x1 >= 12 && tiles[i].x2 < 468);
        CHECK(text.x1 > tiles[i].x1 && text.x2 < tiles[i].x2 && text.y2 < tiles[i].y2);
        if (i % 3) CHECK(tiles[i-1].x2 + 6 < tiles[i].x1 && tiles[i-1].y1 == tiles[i].y1);
        if (i >= 3) CHECK(tiles[i-3].x1 == tiles[i].x1 && tiles[i-3].y2 + 6 < tiles[i].y1);
    }
    click(platform, 164, 180); /* Gutter between theme and usage. */
    CHECK(has_label(screen, "空闲时钟") && !agent_ui_token_history_visible(ui));
    CHECK(agent_ui_fonts_cover("设置主题返回双子胖橘山狸墨团已选"));

    for (size_t i = 0; i < sizeof(choices) / sizeof(choices[0]); ++i) {
        if (i > 0) click(platform, 450, 19);
        if (i == 0) click_label(platform, screen, "双子");
        else if (i == 1) click(platform, 29, 178);
        else click_label(platform, screen, "主题");
        CHECK(has_label(screen, "主题") && has_label(screen, "返回设置") && !has_label(screen, "设置"));
        CHECK(has_label(screen, "双子") && has_label(screen, "胖橘") &&
              has_label(screen, "山狸") && has_label(screen, "墨团"));
        CHECK(!has_label(screen, "雷达") && !has_label(screen, "空闲时钟"));
        click(platform, choices[i].x, 176);
        CHECK(agent_ui_settings_visible(ui) && agent_ui_get_theme(ui) == choices[i].theme);
        CHECK(count_visible_labels(screen, "已选") == 1);
        CHECK(has_label(lv_obj_get_parent(find_label(screen, choices[i].name)), "已选"));
        if (i == 1) agent_ui_settings_back(ui);
        else click_label(platform, screen, "返回设置");
        CHECK(agent_ui_settings_visible(ui) && has_label(screen, "空闲时钟"));
        CHECK(has_label(screen, choices[i].name) && !has_label(screen, "已选"));
        click(platform, 425, 26);
        agent_ui_update(ui, 0, false);
        CHECK(!agent_ui_settings_visible(ui) && !has_label(screen, "墨团"));
        CHECK(model->selected == selected && !agent_ui_details_visible(ui));
        const agent_theme_t *palette = agent_theme_palette(choices[i].theme, model->sessions[selected].agent);
        CHECK(lv_color_eq(lv_obj_get_style_bg_color(root, LV_PART_MAIN), lv_color_hex(palette->background)));
    }
    CHECK(lv_color_eq(lv_obj_get_style_bg_color(root, LV_PART_MAIN), original));
}

static lv_area_t check_usage_option(lv_obj_t *screen, const char *model,
                                   const char *count, const char *share)
{
    lv_obj_t *name = find_label(screen, model);
    CHECK(name);
    lv_obj_t *row = lv_obj_get_parent(name);
    CHECK(has_label(row, count) && has_label(row, share));
    lv_area_t name_area = label_area(row, model);
    lv_area_t count_area = label_area(row, count);
    lv_area_t share_area = label_area(row, share);
    CHECK(name_area.x2 < count_area.x1 && count_area.x2 < share_area.x1);
    CHECK(share_area.x2 < AGENT_WIDTH && share_area.y2 < AGENT_HEIGHT);
    return name_area;
}

static void check_usage_day(lv_obj_t *screen, const char *date, const char *count)
{
    lv_obj_t *title = find_label(screen, "当日用量");
    lv_obj_t *date_label = find_label(screen, date);
    CHECK(title && date_label);
    lv_area_t count_area = label_area(lv_obj_get_parent(title), count);
    lv_area_t reset_area = label_area(screen, "返回汇总");
    CHECK(count_area.x2 < reset_area.x1 && reset_area.x2 < AGENT_WIDTH);
    const lv_font_t *font = lv_obj_get_style_text_font(date_label, LV_PART_MAIN);
    CHECK(lv_text_get_width(date, (uint32_t)strlen(date), font, 0) <= lv_obj_get_content_width(date_label));
}

static void token_history_settings(agent_platform_t *platform, agent_ui_t *ui, agent_model_t *model)
{
    lv_obj_t *screen = lv_screen_active();
    agent_token_history_t original = model->token_history;
    model->token_history = (agent_token_history_t){0};
    click(platform, 450, 19);
    CHECK(agent_ui_settings_visible(ui));
    click_label(platform, screen, "Token 用量");
    CHECK(agent_ui_token_history_visible(ui));
    CHECK(has_label(screen, "最近 7 天") && has_label(screen, "最近 30 天"));
    CHECK(has_label(screen, "等待用量数据"));
    CHECK(agent_ui_fonts_cover("Token 用量最近 7 天最近 30 天等待用量数据这段时间暂无用量"
                               "全部模型未知模型其他模型模型数占比当日用量返回汇总"));

    model->token_history.available = true;
    agent_ui_update(ui, 1, false);
    CHECK(has_label(screen, "这段时间暂无用量"));

    agent_token_history_t *history = &model->token_history;
    history->count = AGENT_TOKEN_HISTORY_DAYS;
    history->model_count = 3;
    snprintf(history->models[0], sizeof(history->models[0]), "gpt-5.6");
    snprintf(history->models[1], sizeof(history->models[1]), "claude-sonnet-4-6");
    for (size_t i = 0; i < history->count; ++i)
        snprintf(history->days[i].date, sizeof(history->days[i].date), "2026-11-%02u", (unsigned)(i + 1));
    history->days[0].tokens[0] = 2600000;
    history->days[0].tokens[1] = 400000;
    history->days[history->count - 1].tokens[0] = 12300;
    history->days[history->count - 1].tokens[1] = 45600;
    agent_ui_update(ui, 2, false);
    CHECK(has_label(screen, "全部模型") && has_label(screen, "模型数") && has_label(screen, "57.9k"));
    CHECK(has_label(screen, "29k"));
    CHECK(!has_label(screen, "这段时间暂无用量"));

    lv_area_t last_day = label_area(screen, "11-30");
    lv_area_t zero_day = label_area(screen, "11-26");
    int latest_x = (last_day.x1 + last_day.x2) / 2;
    int zero_x = (zero_day.x1 + zero_day.x2) / 2;
    int plot_y = last_day.y1 - 22;
    click(platform, latest_x + 12, plot_y);
    check_usage_day(screen, "2026-11-30", "57.9k");
    CHECK(has_label(screen, "claude-sonnet-4-6") && has_label(screen, "45.6k"));

    swipe(platform, latest_x, plot_y, zero_x, plot_y);
    check_usage_day(screen, "2026-11-26", "0");
    CHECK(!has_label(screen, "2026-11-30") && !has_label(screen, "45.6k"));
    click(platform, zero_x, plot_y);
    CHECK(!has_label(screen, "2026-11-26") && has_label(screen, "每日用量"));

    click_label(platform, screen, "全部模型");
    lv_area_t week_claude = check_usage_option(screen, "claude-sonnet-4-6", "45.6k", "78.8%");
    lv_area_t week_gpt = check_usage_option(screen, "gpt-5.6", "12.3k", "21.2%");
    CHECK(week_claude.y2 < week_gpt.y1);
    click_label(platform, screen, "全部模型");

    click(platform, latest_x, plot_y);
    check_usage_day(screen, "2026-11-30", "57.9k");
    click_label(platform, screen, "返回汇总");
    CHECK(!has_label(screen, "2026-11-30") && has_label(screen, "每日用量"));
    click(platform, latest_x, plot_y);
    check_usage_day(screen, "2026-11-30", "57.9k");
    click_label(platform, screen, "最近 30 天");
    CHECK(has_label(screen, "3.1m") && !has_label(screen, "57.9k"));
    CHECK(has_label(screen, "1.5m"));
    CHECK(!has_label(screen, "2026-11-30") && has_label(screen, "每日用量"));
    lv_area_t first_day = label_area(screen, "11-01");
    click(platform, (first_day.x1 + first_day.x2) / 2, first_day.y1 - 22);
    check_usage_day(screen, "2026-11-01", "3m");
    CHECK(has_label(screen, "gpt-5.6") && has_label(screen, "2.6m"));
    click_label(platform, screen, "返回汇总");
    click_label(platform, screen, "全部模型");
    lv_area_t month_gpt = check_usage_option(screen, "gpt-5.6", "2.6m", "85.4%");
    lv_area_t month_claude = check_usage_option(screen, "claude-sonnet-4-6", "445.6k", "14.6%");
    CHECK(month_gpt.y2 < month_claude.y1 && has_label(screen, "未知模型"));
    click_label(platform, screen, "gpt-5.6");
    CHECK(has_label(screen, "gpt-5.6") && has_label(screen, "占比") && has_label(screen, "2.6m"));
    CHECK(!has_label(screen, "3.1m") && !has_label(screen, "claude-sonnet-4-6"));
    click_label(platform, screen, "gpt-5.6");
    click_label(platform, screen, "全部模型");
    CHECK(has_label(screen, "3.1m"));
    click_label(platform, screen, "gpt-5.6");
    CHECK(has_label(screen, "占比") && has_label(screen, "2.6m") && !has_label(screen, "3.1m"));

    last_day = label_area(screen, "11-30");
    click(platform, (last_day.x1 + last_day.x2) / 2, last_day.y1 - 22);
    check_usage_day(screen, "2026-11-30", "12.3k");
    CHECK(!has_label(screen, "45.6k"));
    click_label(platform, screen, "gpt-5.6");
    click_label(platform, screen, "全部模型");
    check_usage_day(screen, "2026-11-30", "57.9k");
    click_label(platform, screen, "全部模型");
    click_label(platform, screen, "gpt-5.6");
    check_usage_day(screen, "2026-11-30", "12.3k");
    click_label(platform, screen, "最近 7 天");
    CHECK(has_label(screen, "gpt-5.6") && has_label(screen, "12.3k") && !has_label(screen, "2.6m"));
    CHECK(!has_label(screen, "2026-11-30") && !has_label(screen, "返回汇总"));

    snprintf(history->models[0], sizeof(history->models[0]), "gpt-5.5");
    snprintf(history->models[2], sizeof(history->models[2]),
             "demo-model-01-abcdefghijklmnopqrstuvwxyz-abcdefghijklmnopqrstuv");
    agent_ui_update(ui, 3, false);
    CHECK(has_label(screen, "全部模型") && has_label(screen, "57.9k") && !has_label(screen, "gpt-5.6"));
    click_label(platform, screen, "全部模型");
    lv_obj_t *long_model_share = find_label(screen, "0%");
    CHECK(long_model_share);
    lv_obj_t *long_model_name = lv_obj_get_child_by_type(lv_obj_get_parent(long_model_share), 0, &lv_label_class);
    CHECK(long_model_name);
    lv_obj_update_layout(screen);
    const lv_font_t *long_model_font = lv_obj_get_style_text_font(long_model_name, LV_PART_MAIN);
    CHECK(lv_obj_get_height(long_model_name) <= long_model_font->line_height);
    click_label(platform, screen, "全部模型");

    history->model_count = AGENT_TOKEN_HISTORY_MODELS;
    for (size_t i = 3; i < history->model_count; ++i)
        snprintf(history->models[i], sizeof(history->models[i]), "model-%02u", (unsigned)i);
    agent_ui_update(ui, 4, false);
    click_label(platform, screen, "全部模型");
    lv_obj_t *option_name = find_label(screen, "gpt-5.5");
    CHECK(option_name);
    lv_obj_t *list = lv_obj_get_parent(lv_obj_get_parent(option_name));
    lv_indev_t *pointer = lv_indev_get_next(NULL);
    agent_platform_pointer(platform, 160, 225, true);
    for (int y = 213; y >= 153; y -= 12) {
        lv_tick_inc(12);
        agent_platform_pointer(platform, 160, y, true);
        lv_timer_handler();
    }
    int32_t offset = lv_obj_get_scroll_y(list);
    CHECK(lv_indev_get_scroll_obj(pointer) == list && offset > 0);
    strcpy(history->models[0], "model-update");
    agent_ui_update(ui, 5, false);
    CHECK(lv_indev_get_scroll_obj(pointer) == list && lv_obj_get_scroll_y(list) == offset);
    CHECK(find_label(screen, "gpt-5.5") == option_name && !has_label(screen, "model-update"));
    agent_platform_pointer(platform, 160, 153, false);
    for (int step = 0; step < 60 && lv_obj_is_scrolling(list); ++step) {
        lv_tick_inc(16);
        lv_timer_handler();
    }
    CHECK(!lv_obj_is_scrolling(list));
    offset = lv_obj_get_scroll_y(list);
    agent_ui_update(ui, 6, false);
    CHECK(find_label(screen, "model-update") == option_name && lv_obj_get_scroll_y(list) == offset);
    click_label(platform, screen, "全部模型");
    click_label(platform, screen, "全部模型");
    CHECK(find_label(screen, "model-update") == option_name);
    click_label(platform, screen, "全部模型");

    /* Rows are recycled. Visit the last page and verify the tapped model,
     * restoring its position after closing, and then shrinking the list. */
    click_label(platform, screen, "全部模型");
    CHECK(lv_obj_get_child_count(list) <= 8);
    lv_obj_update_layout(list);
    /* First and last pages each show four complete rows without a sliver of the next label. */
    CHECK(lv_obj_get_scroll_y(list) == 0);
    int32_t height = lv_obj_get_content_height(list);
    lv_obj_scroll_to_y(list, 10000, LV_ANIM_OFF);
    lv_obj_update_layout(list);
    CHECK(lv_obj_get_scroll_y(list) > height * 5 && lv_obj_get_scroll_bottom(list) == 0);
    CHECK(has_label(screen, "model-31") && !has_label(screen, "model-update"));
    lv_area_t final_model = label_area(screen, "model-31");
    CHECK(final_model.y1 > 200 && final_model.y2 < 257);
    click_label(platform, screen, "model-31");
    CHECK(has_label(screen, "model-31") && lv_obj_has_flag(list, LV_OBJ_FLAG_HIDDEN));
    click_label(platform, screen, "model-31");
    CHECK(!lv_obj_has_flag(list, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_scroll_bottom(list) == 0);
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    lv_obj_update_layout(list);
    CHECK(has_label(screen, "model-update") && !has_label(list, "model-31"));
    click(platform, 200, 106);
    CHECK(lv_obj_has_flag(list, LV_OBJ_FLAG_HIDDEN) && has_label(screen, "全部模型"));

    /* The last model overtakes both others. Each displaced row must keep its own totals. */
    history->model_count = 3;
    strcpy(history->models[0], "model-a");
    strcpy(history->models[1], "model-b");
    strcpy(history->models[2], "model-c");
    history->days[history->count - 1].tokens[0] = 30000;
    history->days[history->count - 1].tokens[1] = 10000;
    history->days[history->count - 1].tokens[2] = 60000;
    agent_ui_update(ui, 7, false);
    click_label(platform, screen, "全部模型");
    lv_area_t first = check_usage_option(screen, "model-c", "60k", "60%");
    lv_area_t middle = check_usage_option(screen, "model-a", "30k", "30%");
    lv_area_t last = check_usage_option(screen, "model-b", "10k", "10%");
    CHECK(first.y2 < middle.y1 && middle.y2 < last.y1);
    click_label(platform, screen, "全部模型");
    click_label(platform, screen, "返回");
    CHECK(agent_ui_settings_visible(ui) && !agent_ui_token_history_visible(ui) && has_label(screen, "主题"));
    CHECK(!has_label(screen, "最近 7 天"));
    click_label(platform, screen, "返回");
    CHECK(!agent_ui_settings_visible(ui));
    model->token_history = original;
    agent_ui_update(ui, 4, false);
}

static void model_behavior(void)
{
    agent_session_t s = {.state = AGENT_IDLE, .connected = true, .demo = true};
    agent_session_transition(&s, AGENT_THINKING, "", "", 1000);
    CHECK(agent_session_elapsed(&s, 2000) == 1000);
    agent_session_transition(&s, AGENT_WAITING, "", "", 3000);
    CHECK(agent_session_elapsed(&s, 5000) == 4000);
    agent_session_transition(&s, AGENT_OFFLINE, "", "", 5000);
    CHECK(agent_session_elapsed(&s, 500000) == 4000);
    agent_session_transition(&s, AGENT_WORKING, "", "", 8000);
    CHECK(agent_session_elapsed(&s, 9000) == 5000);
    agent_session_transition(&s, AGENT_ERROR, "", "tool failed", 9000);
    CHECK(agent_session_elapsed(&s, 12000) == 5000);
    agent_session_transition(&s, AGENT_WORKING, "", "recovered", 12000);
    agent_session_transition(&s, AGENT_DONE, "", "", 13000);
    CHECK(s.state == AGENT_DONE && agent_session_elapsed(&s, 19000) == 6000);
    agent_session_transition(&s, AGENT_WORKING, "", "", 20000);
    CHECK(agent_session_elapsed(&s, 21000) == 1000);
    CHECK(agent_session_elapsed(&s, 19000) == 0);
    char out[16];
    agent_utf8_copy(out, 5, "中文abc");
    CHECK(!strcmp(out, "中") && agent_utf8_valid(out));
    agent_utf8_copy(out, sizeof(out), "a\xff\xe4\xb8");
    CHECK(agent_utf8_valid(out) && !strcmp(out, "a???"));
    CHECK(!agent_utf8_valid("\xed\xa0\x80"));
    CHECK(!agent_utf8_valid("\xc0\xaf"));
}

static void source_behavior(void)
{
    static agent_model_t model, original;
    char error[512];
    CHECK(demo_source_load(&model, AGENT_DEFAULT_FIXTURE, 1000, error, sizeof(error)));
    CHECK(model.sessions[0].state == AGENT_WORKING && model.sessions[1].state == AGENT_WAITING && model.sessions[2].state == AGENT_DONE);
    original = model;
    demo_source_t source;
    demo_source_init(&source, &model, 1000);
    demo_source_tick(&source, &model, 50000);
    CHECK(!memcmp(&model, &original, sizeof(model)));
    demo_source_play(&source, true, 50000);
    demo_source_tick(&source, &model, 55000);
    CHECK(model.sessions[0].state == AGENT_WAITING);
    CHECK(model.sessions[1].state == AGENT_WAITING);
    demo_source_play(&source, false, 55000);
    original = model;
    demo_source_tick(&source, &model, 999999);
    CHECK(!memcmp(&model, &original, sizeof(model)));
    model.selected = 1;
    demo_source_set_state(&source, &model, AGENT_ERROR, 999999);
    CHECK(model.sessions[1].state == AGENT_ERROR && model.sessions[0].state == AGENT_WAITING);
    demo_source_set_state(&source, &model, AGENT_WORKING, 1001000);
    CHECK(model.sessions[1].state == AGENT_WORKING);
    /* Invalid sources must leave the live model untouched. */
    original = model;
    FILE *file = fopen("invalid-fixture.json", "wb");
    CHECK(file);
    fputs("[{\"agent\":\"codex\"}]", file);
    fclose(file);
    CHECK(!demo_source_load(&model, "invalid-fixture.json", 0, error, sizeof(error)));
    CHECK(!memcmp(&model, &original, sizeof(model)));
    remove("invalid-fixture.json");
}

static void session_paging(agent_platform_t *platform, agent_ui_t *ui, agent_model_t *model)
{
    model->session_count = 7;
    for (size_t index = AGENT_SESSION_COUNT; index < model->session_count; ++index) {
        agent_session_t *session = &model->sessions[index];
        session->agent = index == 4 ? AGENT_CLAUDE : AGENT_CODEX;
        snprintf(session->session_id, sizeof(session->session_id), "page-test-%u", (unsigned)index);
        snprintf(session->project, sizeof(session->project), "Project %u", (unsigned)index + 1);
        agent_session_transition(session, AGENT_WORKING, "git status", "Inspect the workspace", 1000);
    }
    model->sessions[5].elapsed_known = true;
    model->sessions[5].elapsed_ms = 359999000;
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected == 0);

    /* A running card from the next page fills the gap when the selected turn ends. */
    agent_session_transition(&model->sessions[0], AGENT_DONE, "本轮回复结束", "Done", 1000);
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected == 0);
    CHECK(agent_ui_session_on_page(ui, 0) == &model->sessions[1]);
    CHECK(agent_ui_session_on_page(ui, 1) == &model->sessions[2]);
    CHECK(agent_ui_session_on_page(ui, 2) == &model->sessions[3]);
    agent_session_transition(&model->sessions[0], AGENT_THINKING, "分析任务", "", 1000);
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_on_page(ui, 0) == &model->sessions[0]);

    /* A slow swipe should turn the page before the next model update or release. */
    agent_platform_pointer(platform, 230, 221, true);
    for (int x = 228; x >= 200; x -= 2) {
        lv_tick_inc(12);
        agent_platform_pointer(platform, x, 221, true);
    }
    CHECK(agent_ui_session_page(ui) == 1 && model->selected == 0);
    CHECK(has_label(lv_screen_active(), "2/3"));
    agent_platform_pointer(platform, 200, 221, false);
    CHECK(model->selected == 0);
    swipe(platform, 230, 221, 375, 221);
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected == 0);
    swipe(platform, 230, 256, 230, 187);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected == 0);
    click(platform, 323, 19);
    CHECK(agent_ui_session_page(ui) == 0);
    click(platform, 367, 19);
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_page(ui) == 1 && model->selected == 0);
    lv_obj_t *root = lv_obj_get_child(lv_screen_active(), 0);
    CHECK(root && lv_color_eq(lv_obj_get_style_bg_color(root, LV_PART_MAIN),
                              lv_color_hex(agent_theme_get(AGENT_CODEX)->background)));
    lv_obj_t *total = find_label(root, "会话 7");
    lv_obj_t *page = find_label(root, "2/3");
    lv_obj_t *long_timer = find_label(root, "99:59:59");
    lv_obj_update_layout(root);
    CHECK(total && page);
    const char max_count[] = "会话29/30", max_page[] = "10/10";
    CHECK(lv_text_get_width(max_count, sizeof(max_count) - 1, lv_obj_get_style_text_font(total, LV_PART_MAIN), 0)
          <= lv_obj_get_width(total));
    CHECK(lv_text_get_width(max_page, sizeof(max_page) - 1, lv_obj_get_style_text_font(page, LV_PART_MAIN), 0)
          <= lv_obj_get_width(page));
    CHECK(long_timer &&
          lv_obj_get_height(long_timer) == lv_obj_get_style_text_font(long_timer, LV_PART_MAIN)->line_height);

    click(platform, 230, 235);
    CHECK(agent_ui_session_page(ui) == 1 && model->selected == 4);
    CHECK(!strcmp(model->sessions[model->selected].session_id, "page-test-4"));
    CHECK(lv_color_eq(lv_obj_get_style_bg_color(root, LV_PART_MAIN),
                      lv_color_hex(agent_theme_get(AGENT_CLAUDE)->background)));

    click(platform, 367, 19);
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_page(ui) == 2 && model->selected == 4);
    agent_session_transition(&model->sessions[4], AGENT_OFFLINE, "实时状态未知", "Lost connection", 1000);
    agent_ui_update(ui, 1000, false);
    CHECK(has_label(root, "Project 5") && has_label(root, "断线前耗时"));
    click(platform, 410, 134);
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_details_visible(ui) && has_label(root, "Lost connection"));
    click(platform, 410, 45);
    CHECK(!agent_ui_details_visible(ui));

    swipe(platform, 152, 221, 62, 221);
    CHECK(agent_ui_session_page(ui) == 2 && model->selected == 4);
    CHECK(agent_ui_session_on_page(ui, 0) == &model->sessions[4]);
    agent_session_transition(&model->sessions[4], AGENT_WORKING, "git status", "Reconnected", 1000);
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_on_page(ui, 0) == &model->sessions[6]);
    click(platform, 230, 235);
    click(platform, 400, 235);
    CHECK(model->selected == 4);
    click(platform, 75, 235);
    CHECK(model->selected == 6);
    agent_ui_update(ui, 1000, false);

    click(platform, 323, 19);
    CHECK(agent_ui_session_page(ui) == 1 && model->selected == 6);
    click(platform, 323, 19);
    click(platform, 323, 19);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected == 6);
    click(platform, 367, 19);
    click(platform, 367, 19);
    CHECK(agent_ui_session_page(ui) == 2);

    model->session_count = AGENT_SESSION_COUNT;
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected < AGENT_SESSION_COUNT);
    click(platform, 367, 19);
    CHECK(agent_ui_session_page(ui) == 0);
    CHECK(!agent_ui_details_visible(ui));
}

static void session_filtering(agent_platform_t *platform, agent_ui_t *ui, agent_model_t *model)
{
    model->session_count = 7;
    model->selected = 1;
    for (size_t i = 0; i < model->session_count; ++i) {
        agent_session_t *session = &model->sessions[i];
        session->demo = false;
        snprintf(session->project, sizeof(session->project), "Filter %u", (unsigned)i + 1);
        agent_session_transition(session, AGENT_IDLE, "等待输入", "Ready", 1000);
    }
    agent_session_transition(&model->sessions[1], AGENT_OFFLINE, "实时状态未知", "Kept offline detail", 1000);
    agent_session_transition(&model->sessions[4], AGENT_OFFLINE, "实时状态未知", "Offline", 1000);
    agent_session_transition(&model->sessions[5], AGENT_OFFLINE, "实时状态未知", "Offline", 1000);
    model->sessions[3].agent = AGENT_CLAUDE;
    model->sessions[6].agent = AGENT_CLAUDE;
    agent_session_transition(&model->sessions[3], AGENT_DONE, "本轮回复结束", "Done detail", 1000);
    agent_session_transition(&model->sessions[6], AGENT_DONE, "本轮回复结束", "Done detail", 1000);
    agent_ui_update(ui, 1000, false);
    lv_obj_t *screen = lv_screen_active();
    lv_obj_t *filter_label = find_label(screen, "全部");
    CHECK(!agent_ui_hides_offline(ui) && filter_label && has_label(screen, "会话 7"));
    CHECK(has_label(screen, "断线前耗时"));
    LV_FONT_DECLARE(agent_font_12);
    CHECK(lv_obj_get_style_text_font(filter_label, LV_PART_MAIN) == &agent_font_12);
    lv_obj_t *switch_track = lv_obj_get_parent(filter_label);
    lv_obj_t *switch_thumb = lv_obj_get_child(switch_track, 0);
    lv_obj_update_layout(screen);
    CHECK(lv_obj_get_x(switch_thumb) < lv_obj_get_x(filter_label));

    click(platform, 264, 194);
    CHECK(!agent_ui_hides_offline(ui) && model->selected == 2);
    model->selected = 1;
    click(platform, 185, 19);
    agent_ui_update(ui, 1000, false);
    CHECK(lv_obj_has_state(switch_track, LV_STATE_CHECKED) && find_label(screen, "仅在线") == filter_label);
    lv_obj_update_layout(screen);
    CHECK(lv_obj_get_x(filter_label) + lv_obj_get_width(filter_label) <= lv_obj_get_x(switch_thumb));
    CHECK(model->selected == 0 && has_label(screen, "会话4/7") && has_label(screen, "1/2"));
    CHECK(!has_label(screen, "Filter 2") && has_label(screen, "Filter 4") && has_label(screen, "已完成"));
    CHECK(agent_ui_session_on_page(ui, 1) == &model->sessions[2]);
    CHECK(agent_ui_session_on_page(ui, 2) == &model->sessions[3]);
    click(platform, 400, 235);
    strcpy(model->sessions[3].project, "Claude Desk integration test");
    agent_ui_update(ui, 1000, false);
    CHECK(model->selected == 3 && has_label(screen, "本轮结束"));
    CHECK(has_label(screen, "Claude Desk integration test"));
    strcpy(model->sessions[3].session_name, "Desk / tests");
    agent_ui_update(ui, 1000, false);
    CHECK(count_visible_labels(screen, "Desk / tests") == 2 && !has_label(screen, "Claude Desk integration test"));
    strcpy(model->sessions[3].session_name, "串口诊断");
    agent_ui_update(ui, 1000, false);
    CHECK(count_visible_labels(screen, "串口诊断") == 2 && !has_label(screen, "Desk / tests"));
    agent_ui_details(ui, true);
    agent_ui_update(ui, 1000, false);
    CHECK(count_visible_labels(screen, "串口诊断") == 3);
    agent_ui_details(ui, false);
    model->sessions[3].session_name[0] = '\0';
    agent_ui_update(ui, 1000, false);
    CHECK(!has_label(screen, "串口诊断") && has_label(screen, "Claude Desk integration test"));

    click(platform, 367, 19);
    agent_ui_update(ui, 1000, false);
    CHECK(has_label(screen, "2/2") && agent_ui_session_on_page(ui, 0) == &model->sessions[6]);
    CHECK(!agent_ui_session_on_page(ui, 1));
    click(platform, 230, 235);
    CHECK(model->selected == 3);
    click(platform, 75, 235);
    agent_ui_update(ui, 1000, false);
    CHECK(model->selected == 6);
    click(platform, 80, 115);
    CHECK(agent_ui_details_visible(ui));

    agent_session_transition(&model->sessions[6], AGENT_OFFLINE, "会话已结束", "Offline", 2000);
    agent_ui_update(ui, 2000, false);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected == 0 && !agent_ui_details_visible(ui));
    CHECK(has_label(screen, "会话3/7") && !has_label(screen, "2/2"));
    for (size_t i = 0; i < model->session_count; ++i)
        if (model->sessions[i].connected)
            agent_session_transition(&model->sessions[i], AGENT_OFFLINE, "实时状态未知", "Offline", 2000);
    agent_ui_update(ui, 2000, false);
    CHECK(has_label(screen, "暂无在线会话") && has_label(screen, "会话0/7"));
    CHECK(!agent_ui_session_on_page(ui, 0) && !has_label(screen, "Filter 1"));
    click(platform, 80, 115);
    CHECK(!agent_ui_details_visible(ui));

    click(platform, 236, 19);
    agent_ui_update(ui, 2000, false);
    CHECK(!agent_ui_hides_offline(ui) && find_label(screen, "全部") == filter_label);
    CHECK(has_label(screen, "会话 7") && has_label(screen, "Filter 2"));
    click(platform, 230, 235);
    click(platform, 80, 115);
    CHECK(agent_ui_details_visible(ui) && count_visible_labels(screen, "Kept offline detail") == 2);
    click(platform, 410, 45);
    click(platform, 226, 19);
    agent_ui_update(ui, 2000, false);
    agent_session_transition(&model->sessions[1], AGENT_IDLE, "等待输入", "Reconnected", 3000);
    agent_ui_update(ui, 3000, false);
    CHECK(model->selected == 1 && has_label(screen, "会话1/7") && has_label(screen, "Filter 2"));
    CHECK(agent_ui_session_on_page(ui, 0) == &model->sessions[1]);

    click(platform, 226, 19);
    live_source_t live;
    live_source_init(&live, model, 0);
    agent_ui_update(ui, 0, false);
    CHECK(!agent_ui_hides_offline(ui) && has_label(screen, "会话 0"));
    strcpy(model->sessions[0].session_id, "real-offline");
    agent_ui_update(ui, 0, false);
    CHECK(has_label(screen, "会话 1") && !model->sessions[0].connected);
    char error[512];
    CHECK(demo_source_load(model, AGENT_DEFAULT_FIXTURE, 0, error, sizeof(error)));
    agent_ui_update(ui, 0, false);
    CHECK(!agent_ui_hides_offline(ui));
}

static void pixel_animations(void)
{
    /* Animation must stay within the canvas, visibly advance in online states,
     * and remain static offline in each theme. */
    enum { PIXELS = AGENT_PIXEL_WIDTH * AGENT_PIXEL_HEIGHT };
    struct { uint32_t before; uint32_t pixels[PIXELS]; uint32_t after; } canvas;
    uint32_t initial[PIXELS], codex[PIXELS];
    for (agent_theme_id_t theme = AGENT_THEME_DEFAULT; theme < AGENT_THEME_COUNT; ++theme) {
        for (int provider = 0; provider < AGENT_PROVIDER_COUNT; ++provider) {
            for (int state = 0; state < AGENT_STATE_COUNT; ++state) {
                canvas.before = 0x12345678;
                canvas.after = 0x87654321;
                agent_pixel_render_themed(initial, (agent_kind_t)provider, (agent_state_t)state, 0, theme);
                bool changed = false;
                for (unsigned frame = 1; frame < 24; ++frame) {
                    agent_pixel_render_themed(canvas.pixels, (agent_kind_t)provider, (agent_state_t)state,
                                              frame, theme);
                    CHECK(canvas.before == 0x12345678 && canvas.after == 0x87654321);
                    changed |= memcmp(initial, canvas.pixels, sizeof(initial)) != 0;
                }
                CHECK(changed == (state != AGENT_OFFLINE));
                if (state == AGENT_OFFLINE) {
                    for (size_t i = 0; i < PIXELS; ++i) {
                        uint32_t blue = initial[i] & 255U;
                        CHECK(((initial[i] >> 8) & 255U) == blue && ((initial[i] >> 16) & 255U) == blue);
                    }
                }
            }
        }
        agent_pixel_render_themed(canvas.pixels, AGENT_CODEX, AGENT_WORKING, 0, theme);
        agent_pixel_render_themed(initial, AGENT_CLAUDE, AGENT_WORKING, 0, theme);
        CHECK(memcmp(canvas.pixels, initial, sizeof(initial)) != 0);
    }
    agent_pixel_render(codex, AGENT_CODEX, AGENT_WORKING, 0);
    bool has_codex_blue = false;
    for (size_t i = 0; i < PIXELS; ++i) has_codex_blue |= codex[i] == 0xFF5783F4U;
    CHECK(has_codex_blue);
    agent_pixel_render_themed(initial, AGENT_CODEX, AGENT_WORKING, 0, AGENT_THEME_DEFAULT);
    CHECK(!memcmp(codex, initial, sizeof(codex)));
    for (agent_theme_id_t current = AGENT_THEME_ORANGE; current < AGENT_THEME_COUNT; ++current) {
        agent_pixel_render_themed(canvas.pixels, AGENT_CODEX, AGENT_WORKING, 0, current);
        for (agent_theme_id_t other = AGENT_THEME_DEFAULT; other < current; ++other) {
            agent_pixel_render_themed(initial, AGENT_CODEX, AGENT_WORKING, 0, other);
            CHECK(memcmp(initial, canvas.pixels, sizeof(initial)) != 0);
        }
    }
}

static void clock_animations(void)
{
    enum { PIXELS = AGENT_CLOCK_SPRITE_WIDTH * AGENT_CLOCK_SPRITE_HEIGHT };
    struct { uint32_t before; uint32_t pixels[PIXELS]; uint32_t after; } canvas;
    uint32_t initial[PIXELS];
    for (agent_theme_id_t theme = AGENT_THEME_DEFAULT; theme < AGENT_THEME_COUNT; ++theme) {
        for (unsigned side = 0; side < 2; ++side) {
            canvas.before = 0x12345678;
            canvas.after = 0x87654321;
            agent_pixel_render_clock(initial, side != 0, theme, 0);
            size_t opaque = 0;
            for (size_t i = 0; i < PIXELS; ++i) opaque += (initial[i] >> 24) != 0;
            CHECK(opaque > 0 && opaque < PIXELS);
            bool changed = false;
            for (unsigned frame = 1; frame < 40; ++frame) {
                agent_pixel_render_clock(canvas.pixels, side != 0, theme, frame);
                CHECK(canvas.before == 0x12345678 && canvas.after == 0x87654321);
                changed |= memcmp(initial, canvas.pixels, sizeof(initial)) != 0;
            }
            CHECK(changed);
        }
    }
    for (unsigned side = 0; side < 2; ++side) {
        agent_pixel_render_clock(initial, side != 0, AGENT_THEME_PANDA, 0);
        for (agent_theme_id_t theme = AGENT_THEME_DEFAULT; theme < AGENT_THEME_PANDA; ++theme) {
            agent_pixel_render_clock(canvas.pixels, side != 0, theme, 0);
            CHECK(memcmp(initial, canvas.pixels, sizeof(initial)) != 0);
        }
    }
}

/* Optional deterministic capture. These are the same LVGL pixels and mono
 * samples as the firmware, not overlays added to a pre-rendered screenshot. */
typedef struct {
    const char *path;
    agent_platform_t *platform;
    agent_ui_t *ui;
    FILE *pcm;
    desk_sound_synth_t synth;
    unsigned frame, cues;
} hub_demo_t;

static void demo_cue(void *owner, desk_sound_command_t command)
{
    hub_demo_t *d = owner;
    if (command.volume) ++d->cues;
    desk_sound_start(&d->synth, command);
}

static void advance_hub(hub_demo_t *d, unsigned frames)
{
    for (unsigned i = 0; i < frames; ++i) {
        agent_ui_update(d->ui, 1000 + 100 * d->frame, false);
        lv_tick_inc(100);
        lv_timer_handler();
        if (d->path) {
            char path[512];
            int len = snprintf(path, sizeof(path), "%s/%03u.ppm", d->path, d->frame);
            CHECK(len > 0 && len < (int)sizeof(path) && agent_platform_snapshot(d->platform, path));
            int16_t samples[DESK_SOUND_RATE / 10];
            desk_sound_render(&d->synth, samples, DESK_SOUND_RATE / 10);
            CHECK(fwrite(samples, sizeof(samples), 1, d->pcm) == 1);
        }
        ++d->frame;
    }
}

static void hub_workflow(agent_platform_t *platform, agent_model_t *model)
{
    uint64_t generated = 0;
    char error[256];
    CHECK(agent_source_load_file(model, AGENT_HUB_FIXTURE, 0, true, &generated, error, sizeof(error)));
    CHECK(model->hub.size[HUB_IN] == 4 && model->hub.size[HUB_OUT] == 3);
    CHECK(model->hub.rows[HUB_IN][1].stage == HUB_WORKING);
    CHECK(model->hub.rows[HUB_IN][0].visitor.visible);
    CHECK(!model->hub.rows[HUB_IN][0].visitor.role[0]);
    CHECK(memcmp(model->hub.rows[HUB_IN][0].visitor.avatar, model->hub.rows[HUB_IN][0].avatar, 128));
    CHECK(!memcmp(model->hub.rows[HUB_IN][0].visitor.avatar, model->hub.rows[HUB_OUT][0].visitor.avatar, 128));
    CHECK(!strcmp(model->hub.rows[HUB_IN][1].visitor.role, "研究员松果"));
    CHECK(!memcmp(model->hub.slots[1].visitor.avatar, model->hub.rows[HUB_OUT][1].avatar, 128));
    CHECK(!model->hub.rows[HUB_IN][3].visitor.visible); /* existing single-portrait rows */
    CHECK(strstr(model->hub.rows[HUB_IN][0].mission, "产品发布清单") != NULL);
    agent_ui_t *ui = agent_ui_create(lv_screen_active(), model);
    CHECK(ui);
    hub_demo_t d = {.ui = ui, .platform = platform, .path = getenv("AGENT_HUB_CAPTURES")};
    if (d.path) {
        char path[512];
        int len = snprintf(path, sizeof(path), "%s/desk.s16le", d.path);
        CHECK(len > 0 && len < (int)sizeof(path));
        d.pcm = fopen(path, "wb");
        CHECK(d.pcm);
    }
    agent_ui_set_sound_settings(ui, desk_sound_defaults());
    agent_ui_set_sound_callback(ui, demo_cue, &d);
    advance_hub(&d, 6);
    agent_ui_queue_sounds(ui, DESK_NEW_QUESTION);
    advance_hub(&d, 18);
    CHECK(d.cues == 1);
    click(platform, 210, 225); /* toast -> sender, agent and full title */
    CHECK(agent_ui_page(ui) == DESK_HUB);
    advance_hub(&d, 16);
    model->hub.rows[HUB_IN][0].stage = HUB_ACCEPTED;
    advance_hub(&d, 11);
    model->hub.rows[HUB_IN][0].stage = HUB_WORKING;
    advance_hub(&d, 12);
    click(platform, 430, 21);
    CHECK(agent_ui_page(ui) == DESK_HUB);
    advance_hub(&d, 16);
    click(platform, 170, 155); /* Agent visitor: show sender, courier and target together */
    CHECK(agent_ui_page(ui) == DESK_HUB);
    advance_hub(&d, 18);
    click(platform, 430, 21);
    CHECK(agent_ui_page(ui) == DESK_HUB);
    advance_hub(&d, 5);
    swipe(platform, 370, 120, 110, 120);
    click(platform, 210, 155); /* second page has just one item */
    click(platform, 430, 21);
    CHECK(agent_ui_page(ui) == DESK_HOME);
    agent_ui_open_hub(ui);
    click(platform, 205, 23);
    advance_hub(&d, 16);
    click(platform, 180, 90);
    advance_hub(&d, 9);
    click(platform, 430, 21);
    CHECK(agent_ui_page(ui) == DESK_HUB);
    click(platform, 430, 21);
    CHECK(agent_ui_page(ui) == DESK_HOME);
    advance_hub(&d, 5);
    agent_hub_question_t *answer = &model->hub.rows[HUB_OUT][0];
    answer->stage = HUB_REPLIED;
    strcpy(model->hub.notice, answer->key);
    agent_ui_queue_sounds(ui, DESK_NEW_ANSWER);
    advance_hub(&d, 17);
    CHECK(d.cues == 2);
    click(platform, 245, 225);
    CHECK(agent_ui_page(ui) == DESK_HUB);
    advance_hub(&d, 14);
    answer->stage = HUB_DONE;
    advance_hub(&d, 14);
    CHECK(d.cues == 2 && !model->interaction_count);
    if (d.pcm) CHECK(!fclose(d.pcm));
    d.path = NULL;
    /* Tap a long description, swipe to page 2, close back to the same
       question, and verify that a compact display no longer expands. */
    memset(answer->mission, 0, sizeof(answer->mission));
    for (int i = 0; i < 240; ++i) strcat(answer->mission, "问");
    advance_hub(&d, 1);
    click(platform, 290, 81);
    swipe(platform, 360, 178, 100, 178);
    click(platform, 430, 21);
    CHECK(agent_ui_page(ui) == DESK_HUB);
    click(platform, 430, 21);
    CHECK(agent_ui_page(ui) == DESK_HUB);
    answer->mission[0] = '\0';
    click(platform, 180, 90);
    click(platform, 290, 81);
    CHECK(agent_ui_page(ui) == DESK_HUB);
    /* An update cannot redirect the open detail. Remove it entirely, then
       revoke the grant and check that a single back returns to the dashboard. */
    model->hub.size[HUB_OUT] = 0;
    advance_hub(&d, 1);
    model->hub.stream[0] = '\0';
    advance_hub(&d, 1);
    if (getenv("AGENT_HUB_CAPTURES")) {
        char path[512];
        int len = snprintf(path, sizeof(path), "%s/compact.ppm", getenv("AGENT_HUB_CAPTURES"));
        CHECK(len > 0 && len < (int)sizeof(path) && agent_platform_snapshot(platform, path));
    }
    memset(&model->hub, 0, sizeof(model->hub));
    advance_hub(&d, 1);
    click(platform, 430, 21);
    CHECK(agent_ui_page(ui) == DESK_HOME);
    agent_ui_destroy(ui);

    /* A broken optional peer grid must not suppress a valid question, keep
     * the last face on screen, or attach an Agent label to another avatar. */
    FILE *file = fopen(AGENT_HUB_FIXTURE, "rb");
    char raw[16384];
    CHECK(file);
    size_t size = fread(raw, 1, sizeof(raw) - 1, file);
    CHECK(feof(file) && !fclose(file));
    raw[size] = '\0';
    char *peer = strstr(raw, "\"peer_avatar\"");
    unsigned fields = 0;
    while (peer) {
        char *pixels = strchr(peer + strlen("\"peer_avatar\""), '"');
        CHECK(pixels && pixels[1]);
        pixels[1] = 'X';
        ++fields;
        peer = strstr(pixels + 1, "\"peer_avatar\"");
    }
    CHECK(fields >= 4);
    CHECK(agent_source_parse_live_frame(model, raw, 0, &generated, error, sizeof(error)));
    CHECK(model->hub.available && model->hub.count == 2 && model->hub.size[HUB_IN] == 4);
    CHECK(!model->hub.rows[HUB_IN][1].visitor.visible && !model->hub.rows[HUB_IN][1].visitor.role[0]);
    CHECK(!model->hub.slots[1].visitor.visible && !model->hub.slots[1].visitor.role[0]);
}

int main(void)
{
    pixel_animations();
    clock_animations();
    model_behavior();
    source_behavior();
    lv_init();
    lv_log_register_print_cb(fail_on_display_error);
    agent_platform_t *platform = agent_platform_create(true, 1);
    CHECK(platform);
    /* The 30-session model is too large for several stack copies on Windows. */
    static agent_model_t model;
    char error[512];
    CHECK(demo_source_load(&model, AGENT_DEFAULT_FIXTURE, 0, error, sizeof(error)));
    demo_source_t source;
    demo_source_init(&source, &model, 0);
    agent_ui_t *ui = agent_ui_create(lv_screen_active(), &model);
    CHECK(ui);
    agent_ui_update(ui, 0, false);
    lv_refr_now(NULL);
    theme_settings(platform, ui, &model);
    token_history_settings(platform, ui, &model);
    /* Render both flips with the 32-model picker still cached in the LVGL heap. */
    struct tm rollover = {.tm_year = 126, .tm_mon = 10, .tm_mday = 27, .tm_wday = 5, .tm_hour = 9, .tm_min = 59};
    agent_ui_set_clock_time(ui, &rollover);
    agent_ui_enter_clock(ui);
    rollover.tm_hour = 10;
    rollover.tm_min = 0;
    agent_ui_set_clock_time(ui, &rollover);
    for (unsigned frame = 0; frame < 32; ++frame) {
        lv_tick_inc(16);
        lv_timer_handler();
    }
    CHECK(count_visible_labels(lv_screen_active(), "10") == 2);
    CHECK(count_visible_labels(lv_screen_active(), "00") == 2);
    click(platform, 450, 19);
    CHECK(!agent_ui_clock_visible(ui));
    agent_session_t first = model.sessions[0];
    click(platform, 230, 235);
    CHECK(model.selected == 1);
    agent_ui_update(ui, 1000, false);
    click(platform, 410, 134);
    CHECK(agent_ui_details_visible(ui));
    click(platform, 410, 45);
    CHECK(!agent_ui_details_visible(ui));
    click(platform, 80, 115);
    CHECK(agent_ui_details_visible(ui));
    click(platform, 410, 45);
    CHECK(!agent_ui_details_visible(ui));
    click(platform, 280, 140);
    CHECK(agent_ui_details_visible(ui));
    click(platform, 65, 245);
    CHECK(model.selected == 1 && agent_ui_details_visible(ui));
    click(platform, 75, 258);
    CHECK(model.selected == 1 && agent_ui_details_visible(ui));
    /* Decorative panel children must not steal a long detail's drag gesture. */
    agent_session_t second = model.sessions[1];
    snprintf(model.sessions[1].detail, sizeof(model.sessions[1].detail),
        "01 command\n02 command\n03 command\n04 command\n05 command\n06 command\n"
        "07 command\n08 command\n09 command\n10 command\n11 command\n12 command");
    agent_ui_update(ui, 1000, false);
    lv_refr_now(NULL);
    lv_tick_inc(40);
    agent_platform_pointer(platform, 290, 210, true);
    for (int y = 194; y >= 130; y -= 16) {
        lv_tick_inc(40);
        agent_platform_pointer(platform, 290, y, true);
        lv_timer_handler();
    }
    lv_obj_t *scroll = lv_indev_get_scroll_obj(lv_indev_get_next(NULL));
    CHECK(scroll && lv_obj_get_scroll_y(scroll) > 0);
    agent_platform_pointer(platform, 290, 130, false);
    lv_obj_scroll_to_y(scroll, 0, LV_ANIM_OFF);
    model.sessions[1] = second;
    agent_ui_update(ui, 1000, false);
    click(platform, 410, 45);
    CHECK(!agent_ui_details_visible(ui));
    click(platform, 400, 235);
    CHECK(model.selected == 2 && model.sessions[2].state == AGENT_DONE);
    agent_ui_update(ui, 1000, false);
    click(platform, 80, 115);
    CHECK(agent_ui_details_visible(ui) && model.sessions[2].state == AGENT_DONE);
    click(platform, 410, 45);
    CHECK(!agent_ui_details_visible(ui));
    CHECK(!memcmp(&first, &model.sessions[0], sizeof(first)));
    click(platform, 75, 235);
    CHECK(model.selected == 0);
    /* Switching provider in the same slot refreshes its palette and character. */
    model.sessions[1].agent = AGENT_CLAUDE;
    click(platform, 230, 235);
    CHECK(model.selected == 1 && model.sessions[1].agent == AGENT_CLAUDE);
    agent_ui_update(ui, 1000, false);
    click(platform, 75, 235);

    /* Completed turns keep their status and elapsed time while viewing details. */
    model.sessions[2].demo = false;
    model.sessions[2].elapsed_known = true;
    model.sessions[2].elapsed_ms = 21000;
    agent_session_transition(&model.sessions[2], AGENT_DONE, "本轮回复结束", "CLI Stop", 1000);
    click(platform, 400, 235);
    agent_ui_update(ui, 1000, false);
    lv_obj_t *screen = lv_screen_active();
    CHECK(has_label(screen, "本轮结束") && has_label(screen, "已完成"));
    CHECK(has_label(screen, "本轮耗时") && has_label(screen, "00:21"));
    CHECK(!has_label(screen, "点击角色确认") && !has_label(screen, "本轮已停止"));
    click(platform, 80, 115);
    agent_ui_update(ui, 5000, false);
    CHECK(agent_ui_details_visible(ui) && has_label(screen, "CLI Stop"));
    click(platform, 410, 45);
    CHECK(!agent_ui_details_visible(ui));
    CHECK(model.sessions[2].state == AGENT_DONE && agent_session_elapsed(&model.sessions[2], 5000) == 21000);
    CHECK(has_label(screen, "本轮结束") && has_label(screen, "已完成") && has_label(screen, "00:21"));
    agent_session_transition(&model.sessions[2], AGENT_WORKING, "git status", "CLI Working", 6000);
    agent_ui_update(ui, 7000, false);
    CHECK(has_label(screen, "正在执行") && has_label(screen, "执行") && has_label(screen, "00:01"));
    click(platform, 75, 235);
    session_paging(platform, ui, &model);
    session_filtering(platform, ui, &model);
    interaction_behavior(platform, ui, &model);

    FILE *corpus = fopen(AGENT_FONT_CORPUS, "rb");
    CHECK(corpus);
    char corpus_text[16384] = {0};
    size_t size = fread(corpus_text, 1, sizeof(corpus_text) - 1, corpus);
    CHECK(size && feof(corpus));
    fclose(corpus);
    CHECK(agent_ui_fonts_cover(corpus_text));
    CHECK(!agent_ui_fonts_cover("\xF0\x9F\xA6\x84"));
    LV_FONT_DECLARE(agent_font_16);
    char safe[64];
    agent_ui_display_text(safe, sizeof(safe), "显示\xF0\x9F\xA6\x84", &agent_font_16);
    CHECK(!strcmp(safe, "显示?"));
    agent_ui_fit_text(safe, sizeof(safe), "中文测试中文测试中文测试", 75, &agent_font_16);
    CHECK(agent_utf8_valid(safe) && strstr(safe, "..."));
    CHECK(lv_text_get_width(safe, (uint32_t)strlen(safe), &agent_font_16, 0) <= 75);

    char prod_name[128], dev_name[128];
    agent_ui_fit_project_name(safe, sizeof(safe), "Desk", 128);
    CHECK(!strcmp(safe, "Desk"));
    agent_ui_fit_project_name(prod_name, sizeof(prod_name),
                              "agent-buddy-esp32-desktop-firmware-prod", 128);
    agent_ui_fit_project_name(dev_name, sizeof(dev_name),
                              "agent-buddy-esp32-desktop-firmware-dev", 128);
    CHECK(strstr(prod_name, "…") && strstr(dev_name, "…"));
    CHECK(strlen(prod_name) >= 4 && !strcmp(prod_name + strlen(prod_name) - 4, "prod"));
    CHECK(strlen(dev_name) >= 3 && !strcmp(dev_name + strlen(dev_name) - 3, "dev"));
    CHECK(lv_text_get_width(prod_name, (uint32_t)strlen(prod_name), &agent_font_16, 0) <= 128);
    CHECK(lv_text_get_width(dev_name, (uint32_t)strlen(dev_name), &agent_font_16, 0) <= 128);
    agent_ui_fit_project_name(safe, sizeof(safe), "中文测试中文测试中文测试", 128);
    CHECK(agent_utf8_valid(safe) && strstr(safe, "…"));
    CHECK(lv_text_get_width(safe, (uint32_t)strlen(safe), &agent_font_16, 0) <= 128);
    char tiny[] = {'x', 'y', '\0'};
    agent_ui_fit_project_name(tiny, 0, "Desk", 128);
    CHECK(tiny[0] == 'x');
    agent_ui_fit_project_name(tiny, 1, "Desk", 128);
    CHECK(tiny[0] == '\0' && tiny[1] == 'y');

    /* Exercise every state, including error recovery and disconnect/reconnect. */
    for (int state = 0; state < AGENT_STATE_COUNT; ++state) {
        demo_source_set_state(&source, &model, (agent_state_t)state, 2000);
        CHECK(agent_ui_fonts_cover(agent_state_title((agent_state_t)state)));
        CHECK(agent_ui_fonts_cover(model.sessions[0].action));
        CHECK(agent_ui_fonts_cover(model.sessions[0].detail));
        agent_ui_update(ui, 2000, false);
        lv_refr_now(NULL);
    }
    lv_mem_monitor_t before, after;
    lv_mem_monitor(&before);
    for (unsigned i = 0; i < 400; ++i) {
        demo_source_set_state(&source, &model, (agent_state_t)(i % AGENT_STATE_COUNT), 3000 + i * 100);
        agent_ui_details(ui, i % 2);
        agent_ui_update(ui, 3000 + i * 100, false);
        lv_tick_inc(100);
        lv_timer_handler();
    }
    agent_ui_details(ui, false);
    demo_source_set_state(&source, &model, AGENT_OFFLINE, 2000);
    agent_ui_update(ui, 2000, false);
    lv_refr_now(NULL);
    lv_mem_monitor(&after);
    CHECK(after.free_size + 4096 >= before.free_size);
    claude_capacity(platform, ui, &model);
    agent_ui_destroy(ui);
    clock_behavior(platform, &model);
    dashboard_shortcuts(platform, &model);
    idle_preferences(platform, &model);
    sound_workflow(platform, &model);
    radar_workflow(platform, &model);
    claude_workflow(platform, &model);
    review_journal(&model);
    studio_workflow(platform, &model);
    review_workflow(platform, &model);
    daily_shortcuts(platform, &model);
    hub_workflow(platform, &model);
    agent_platform_destroy(platform);
    lv_deinit();
    puts("PASS: clock display and idle timeout, elapsed time, recovery, independent sessions, paging, fixture validation, UTF-8, font maps, LVGL pointer interactions, theme settings, token history, modal scrolling, repeated UI updates");
    return 0;
}
