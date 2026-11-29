#include "agent_ui.h"
#include "agent_theme.h"
#include "demo_source.h"
#include "live_source.h"
#include "platform.h"
#include "utf8.h"
#include "pixel_animation.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

LV_FONT_DECLARE(agent_pixel_7)
LV_FONT_DECLARE(agent_pixel_14)

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); exit(1); } } while (0)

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
    click(platform, 327, 26);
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
    CHECK(!agent_ui_clock_visible(ui));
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

static void theme_settings(agent_platform_t *platform, agent_ui_t *ui, const agent_model_t *model)
{
    static const struct { agent_theme_id_t theme; int x; } choices[] = {
        {AGENT_THEME_ORANGE, 183}, {AGENT_THEME_TABBY, 297},
        {AGENT_THEME_PANDA, 411}, {AGENT_THEME_DEFAULT, 69}
    };
    lv_obj_t *screen = lv_screen_active();
    lv_obj_t *root = lv_obj_get_child(screen, 0);
    lv_color_t original = lv_obj_get_style_bg_color(root, LV_PART_MAIN);
    size_t selected = model->selected;

    CHECK(agent_ui_get_theme(ui) == AGENT_THEME_DEFAULT && !agent_ui_settings_visible(ui));
    click(platform, 450, 19);
    CHECK(agent_ui_settings_visible(ui) && !agent_ui_details_visible(ui));
    CHECK(has_label(screen, "设置") && has_label(screen, "主题") && has_label(screen, "返回"));
    CHECK(has_label(screen, "双子") && has_label(screen, "胖橘"));
    CHECK(has_label(screen, "山狸") && has_label(screen, "墨团"));
    CHECK(agent_ui_fonts_cover("设置主题返回双子胖橘山狸墨团已选"));

    for (size_t i = 0; i < sizeof(choices) / sizeof(choices[0]); ++i) {
        if (i > 0) click(platform, 450, 19);
        click(platform, choices[i].x, 176);
        CHECK(agent_ui_settings_visible(ui) && agent_ui_get_theme(ui) == choices[i].theme);
        CHECK(count_visible_labels(screen, "已选") == 1);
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
        snprintf(history->models[i], sizeof(history->models[i]), "model-%u", (unsigned)i);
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

static agent_model_t source_behavior(void)
{
    agent_model_t model;
    char error[512];
    CHECK(demo_source_load(&model, AGENT_DEFAULT_FIXTURE, 1000, error, sizeof(error)));
    CHECK(model.sessions[0].state == AGENT_WORKING && model.sessions[1].state == AGENT_WAITING && model.sessions[2].state == AGENT_DONE);
    agent_model_t original = model;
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
    return original;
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

int main(void)
{
    pixel_animations();
    clock_animations();
    model_behavior();
    (void)source_behavior();
    lv_init();
    agent_platform_t *platform = agent_platform_create(true, 1);
    CHECK(platform);
    agent_model_t model;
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
    agent_ui_destroy(ui);
    clock_behavior(platform, &model);
    agent_platform_destroy(platform);
    lv_deinit();
    puts("PASS: clock display and idle timeout, elapsed time, recovery, independent sessions, paging, fixture validation, UTF-8, font maps, LVGL pointer interactions, theme settings, token history, modal scrolling, repeated UI updates");
    return 0;
}
