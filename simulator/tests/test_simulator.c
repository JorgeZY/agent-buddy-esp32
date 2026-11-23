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

    swipe(platform, 230, 221, 85, 221);
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_page(ui) == 1 && model->selected == 0);
    swipe(platform, 230, 221, 375, 221);
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected == 0);
    swipe(platform, 230, 256, 230, 187);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected == 0);
    click(platform, 342, 19);
    CHECK(agent_ui_session_page(ui) == 0);
    click(platform, 393, 19);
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
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_page(ui) == 1 && model->selected == 4);
    CHECK(!strcmp(model->sessions[model->selected].session_id, "page-test-4"));
    CHECK(lv_color_eq(lv_obj_get_style_bg_color(root, LV_PART_MAIN),
                      lv_color_hex(agent_theme_get(AGENT_CLAUDE)->background)));

    click(platform, 393, 19);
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

    click(platform, 342, 19);
    CHECK(agent_ui_session_page(ui) == 1 && model->selected == 6);
    click(platform, 342, 19);
    click(platform, 342, 19);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected == 6);
    click(platform, 393, 19);
    click(platform, 393, 19);
    CHECK(agent_ui_session_page(ui) == 2);

    model->session_count = AGENT_SESSION_COUNT;
    agent_ui_update(ui, 1000, false);
    CHECK(agent_ui_session_page(ui) == 0 && model->selected < AGENT_SESSION_COUNT);
    click(platform, 393, 19);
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

    click(platform, 393, 19);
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

    click(platform, 250, 19);
    agent_ui_update(ui, 2000, false);
    CHECK(!agent_ui_hides_offline(ui) && find_label(screen, "全部") == filter_label);
    CHECK(has_label(screen, "会话 7") && has_label(screen, "Filter 2"));
    click(platform, 230, 235);
    click(platform, 80, 115);
    agent_ui_update(ui, 2000, false);
    CHECK(agent_ui_details_visible(ui) && has_label(screen, "Kept offline detail"));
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

int main(void)
{
    /* Animation must stay within the canvas, visibly advance in online states,
     * and remain static offline. The two providers must look different. */
    struct { uint32_t before; uint32_t pixels[96*117]; uint32_t after; } canvas;
    uint32_t initial[96*117], codex[96*117];
    for (int provider = 0; provider < AGENT_PROVIDER_COUNT; ++provider) {
        for (int state = 0; state < AGENT_STATE_COUNT; ++state) {
            canvas.before = 0x12345678; canvas.after = 0x87654321;
            agent_pixel_render(initial, (agent_kind_t)provider, (agent_state_t)state, 0);
            bool changed = false;
            for (unsigned frame = 1; frame < 24; ++frame) {
                agent_pixel_render(canvas.pixels, (agent_kind_t)provider, (agent_state_t)state, frame);
                CHECK(canvas.before == 0x12345678 && canvas.after == 0x87654321);
                changed |= memcmp(initial, canvas.pixels, sizeof(initial)) != 0;
            }
            CHECK(changed == (state != AGENT_OFFLINE));
            if (state == AGENT_OFFLINE) {
                for (size_t i = 0; i < sizeof(initial) / sizeof(initial[0]); ++i) {
                    uint32_t blue = initial[i] & 255U;
                    CHECK(((initial[i] >> 8) & 255U) == blue && ((initial[i] >> 16) & 255U) == blue);
                }
            }
        }
    }
    agent_pixel_render(codex, AGENT_CODEX, AGENT_WORKING, 0);
    bool has_codex_blue = false;
    for (size_t i = 0; i < sizeof(codex) / sizeof(codex[0]); ++i) has_codex_blue |= codex[i] == 0xFF5783F4U;
    CHECK(has_codex_blue);
    agent_pixel_render(initial, AGENT_CLAUDE, AGENT_WORKING, 0);
    CHECK(memcmp(codex, initial, sizeof(codex)) != 0);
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
    agent_platform_destroy(platform);
    lv_deinit();
    puts("PASS: clocks, recovery, independent sessions, paging, fixture validation, UTF-8, both font maps, real LVGL pointer interactions, modal scrolling and input blocking, repeated UI updates");
    return 0;
}
