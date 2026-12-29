/* Headless Desk/1 tests. The optional --wire driver has no real port; it
 * connects a test's JSON lines and pointer input to the production LVGL UI. */
#include "agent_ui.h"
#include "demo_source.h"
#include "desk_draft.h"
#include "live_source.h"
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #c); exit(1); } } while (0)
#define FIRST "0123456789abcdef0123456789abcdef"
#define REVIEW "23456789abcdef0123456789abcdef01"
#define SEND "3456789abcdef0123456789abcdef012"
LV_FONT_DECLARE(agent_font_16)
LV_FONT_DECLARE(agent_session_cjk_16)

static agent_model_t model, next;
static agent_ui_t *ui;
static agent_platform_t *display;
static live_source_t live;
static uint64_t now;
static char response[64];
static unsigned sent;
static bool wire;

static void fail_on_error(lv_log_level_t level, const char *message)
{
    if (level >= LV_LOG_LEVEL_ERROR) {
        fprintf(stderr, "LVGL: %s\n", message);
        exit(1);
    }
}

static bool submit(void *unused, const char *ticket, const char *action)
{
    (void)unused;
    CHECK(!live.stale && now < live.expires_ms && !model.interaction_count);
    CHECK(agent_hub_allows(&model.hub, ticket, action));
    snprintf(response, sizeof(response), "team %s %s", ticket, action);
    ++sent;
    return true;
}

static void tick(unsigned ms)
{
    now += ms;
    if (live_source_expire(&live, &model, now)) CHECK(!model.hub.available);
    agent_ui_update(ui, now, false);
    lv_tick_inc(ms);
    lv_timer_handler();
    lv_refr_now(NULL);
}

static void tap(int x, int y)
{
    response[0] = '\0';
    lv_tick_inc(40);
    agent_platform_pointer(display, x, y, true);
    lv_tick_inc(40);
    agent_platform_pointer(display, x, y, false);
    tick(100);
}

static void capture(const char *name)
{
    const char *folder = getenv("AGENT_HUB_CAPTURES");
    if (!folder) return;
    char file[512];
    CHECK(snprintf(file, sizeof(file), "%s/%s.ppm", folder, name) < (int)sizeof(file));
    CHECK(agent_platform_snapshot(display, file));
}

static void commit(void)
{
    CHECK(live_source_accept(&live, &model, &next, live.generated_at_ms + 1, 0, now));
    agent_ui_queue_sounds(ui, live.sound_events);
    live.sound_events = 0;
    tick(150);
}

static void drive(void)
{
    /* Only test code can read these local commands. Input frames still use
     * the firmware parser. stdout contains the actual touch response or ok. */
    static char line[128 * 1024 + 2];
    while (fgets(line, sizeof(line), stdin)) {
        char error[512];
        int x, y;
        response[0] = '\0';
        if (line[0] == '{') {
            CHECK(agent_source_parse_live_frame(&next, line, now, NULL, error, sizeof(error)));
            commit();
        } else if (!strncmp(line, "hub", 3)) {
            agent_ui_open_hub(ui);
            tick(120);
        } else if (sscanf(line, "tap %d %d", &x, &y) == 2) {
            CHECK(x >= 0 && x < 480 && y >= 0 && y < 272);
            tap(x, y);
        } else if (!strncmp(line, "quit", 4)) break;
        else CHECK(false);
        puts(response[0] ? response : "ok");
        fflush(stdout);
    }
}

static void text_cases(void)
{
    desk_draft_t layout;
    agent_hub_review_t *d = &next.hub.review;
    lv_font_t font = agent_font_16;
    font.fallback = &agent_session_cjk_16;
    strcpy(d->answer, "第一行\tAB\n\n第三行\n");
    strcpy(d->source, "执行清单");
    CHECK(desk_draft_layout(&layout, d, &font));
    CHECK(layout.count == 2 && layout.source == 1 && !layout.escaped);
    char line[DESK_DRAFT_LINE_BYTES];
    const char *p = desk_draft_line(d->answer, &font, line, NULL);
    CHECK(!strcmp(line, "第一行    AB"));
    p = desk_draft_line(p, &font, line, NULL);
    CHECK(!*line);
    p = desk_draft_line(p, &font, line, NULL);
    CHECK(!strcmp(line, "第三行") && !*p);
    strcpy(d->answer, "x\xf0\x9f\x8c\x99y");
    CHECK(desk_draft_layout(&layout, d, &font) && layout.escaped);
    desk_draft_line(d->answer, &font, line, NULL);
    CHECK(!strcmp(line, "x[U+1F319]y"));
    for (size_t i = 0; i < 4000; ++i) memcpy(d->answer + 4 * i, "\xf0\x9f\x8c\x99", 4);
    d->answer[16000] = '\0';
    memset(d->source, '\n', 300);
    d->source[300] = '\0';
    CHECK(desk_draft_layout(&layout, d, &font) && layout.escaped && layout.source > 5);
    p = d->answer;
    for (unsigned page = 0; page < layout.source; ++page) {
        CHECK(p == d->answer + layout.offset[page]);
        for (unsigned i = 0; i < DESK_DRAFT_LINES && *p; ++i) {
            p = desk_draft_line(p, &font, line, NULL);
            CHECK(lv_text_get_width(line, (uint32_t)strlen(line), &font, 0) <= 428);
        }
    }
    CHECK(p == d->answer + 16000);
    memset(d->answer, '\n', 4000);
    d->answer[4000] = '\0';
    CHECK(desk_draft_layout(&layout, d, &font));
    CHECK(layout.count == 615 && layout.source == 572);
}

static void workflow(void)
{
    char error[512];
    uint64_t generation;
    CHECK(agent_source_load_file(&next, AGENT_HUB_FIXTURE, now, true, &generation, error, sizeof(error)));
    agent_hub_question_t *q = &next.hub.rows[HUB_IN][0];
    q->op = HUB_OP_START;
    strcpy(q->ticket, FIRST);
    commit();
    agent_ui_open_hub(ui);
    tick(150);
    tap(170, 81);
    CHECK(!sent && agent_ui_page(ui) == DESK_HUB);
    capture("wake-01-start");
    CHECK(!agent_hub_allows(&model.hub, FIRST, "send"));
    /* A replacement between press and release may never change the target. */
    agent_platform_pointer(display, 372, 236, true);
    strcpy(q->ticket, REVIEW);
    commit();
    agent_platform_pointer(display, 372, 236, false);
    tick(100);
    CHECK(!sent);
    strcpy(q->ticket, FIRST);
    commit();
    tap(367, 236);
    CHECK(!strcmp(response, "team " FIRST " start") && sent == 1);
    tap(367, 236);
    CHECK(sent == 1);
    q->op = HUB_OP_STARTING;
    q->ticket[0] = '\0';
    commit();
    capture("wake-02-starting");
    q->stage = HUB_WORKING;
    q->op = HUB_OP_NONE;
    commit();
    tap(430, 20);
    tap(430, 20);
    CHECK(agent_ui_page(ui) == DESK_HOME);
    q->op = HUB_OP_REVIEW;
    strcpy(q->ticket, REVIEW);
    commit();
    CHECK(!strcmp(model.hub.draft, q->key));
    tick(400);
    capture("wake-03-alert");
    tap(200, 226);
    CHECK(agent_ui_page(ui) == DESK_HUB && sent == 1);
    capture("wake-04-review");
    tap(369, 237);
    CHECK(!strcmp(response, "team " REVIEW " review") && sent == 2);
    CHECK(!agent_hub_allows(&model.hub, REVIEW, "send"));
    q->op = HUB_OP_LOADING;
    q->ticket[0] = '\0';
    commit();
    q->op = HUB_OP_REVIEW;
    strcpy(q->ticket, REVIEW);
    agent_hub_review_t *review = &next.hub.review;
    strcpy(review->ticket, REVIEW);
    strcpy(review->send, SEND);
    strcpy(review->answer,
           "小林，周五可以演示批量导出。\n"
           "建议用演示账号选中三份报表，点击「批量导出」，"
           "再打开下载记录展示结果。\n\n"
           "演示前请确认两件事：\n"
           "1. 账号已开通导出权限。\n"
           "2. 报表里只保留演示数据。\n\n"
           "这次先展示 CSV，暂不承诺 PDF 的上线时间。");
    strcpy(review->source, "产品发布清单 · 周五演示版\n导出功能验收记录，第 3 项");
    commit();
    capture("wake-05-answer");
    tap(231, 242);
    CHECK(sent == 2); /* no send from first page */
    tap(390, 242);
    capture("wake-06-continue");
    tap(240, 242);
    CHECK(sent == 2); /* source is still unread */
    tap(389, 242);
    capture("wake-07-source");
    tap(390, 242);
    CHECK(sent == 2); /* a double-tap on next page cannot send */
    tap(60, 242);
    tap(231, 242);
    CHECK(sent == 2);
    tap(390, 242);
    tap(430, 18);
    CHECK(!strcmp(response, "team " SEND " close") && sent == 3);
    memset(review, 0, sizeof(*review));
    commit();
    tap(369, 237);
    CHECK(!strcmp(response, "team " REVIEW " review") && sent == 4);
    strcpy(review->ticket, REVIEW);
    strcpy(review->send, SEND);
    strcpy(review->answer, "小林，周五可以演示批量导出。");
    commit();
    capture("wake-08-short");
    tap(280, 237); /* same coordinates as open preview, cannot send */
    CHECK(sent == 4);
    model.interaction_count = 1;
    tap(231, 242);
    CHECK(sent == 4); /* approval priority */
    model.interaction_count = 0;
    agent_platform_pointer(display, 235, 243, true);
    strcpy(review->answer, "小林，周五可以演示批量导出，请用演示账号。");
    strcpy(review->send, FIRST);
    commit();
    agent_platform_pointer(display, 235, 243, false);
    tick(110);
    CHECK(sent == 4);
    tap(231, 242);
    CHECK(!strcmp(response, "team " FIRST " send") && sent == 5);
    tap(231, 242);
    CHECK(sent == 5);
    memset(review, 0, sizeof(*review));
    q->op = HUB_OP_SENDING;
    q->ticket[0] = '\0';
    commit();
    capture("wake-09-sending");
    q->op = HUB_OP_NONE;
    q->stage = HUB_REPLIED;
    commit();
    capture("wake-10-sent");
    CHECK(!agent_hub_allows(&model.hub, FIRST, "send"));
    q->op = HUB_OP_QUEUE;
    q->stage = HUB_OPEN;
    strcpy(q->ticket, FIRST);
    commit();
    capture("wake-11-queue");
    tap(367, 236);
    CHECK(!strcmp(response, "team " FIRST " start") && sent == 6);
    q->op = HUB_OP_QUEUED;
    q->ticket[0] = '\0';
    commit();
    capture("wake-12-queued");
    tick(AGENT_LIVE_STALE_MS + 1);
    tap(372, 236);
    CHECK(sent == 6 && !model.hub.available);
    model.interaction_count = 1;
    tick(100);
    CHECK(agent_ui_page(ui) == DESK_HOME && sent == 6);
    model.interaction_count = 0;
}

int main(int argc, char **argv)
{
    wire = argc == 2 && !strcmp(argv[1], "--wire");
    lv_init();
    lv_log_register_print_cb(fail_on_error);
    display = agent_platform_create(true, 1);
    CHECK(display);
    live_source_init(&live, &model, 0);
    ui = agent_ui_create(lv_screen_active(), &model);
    CHECK(ui);
    agent_ui_set_hub_callback(ui, submit, NULL);
    tick(1000);
    if (wire) drive();
    else {
        text_cases();
        workflow();
        puts("PASS: draft pagination, full Unicode, stale touches, preview, close and single send");
    }
    agent_ui_destroy(ui);
    agent_platform_destroy(display);
    lv_deinit();
    return 0;
}
