#include "agent_ui.h"
#include "agent_filter_labels.h"
#include "utf8.h"
#include "pixel_animation.h"
#include "agent_theme.h"
#include <stdio.h>
#include <string.h>

#if LVGL_VERSION_MAJOR != 9 || LVGL_VERSION_MINOR != 2 || LVGL_VERSION_PATCH != 2
#error "Agent Desk requires exactly LVGL 9.2.2"
#endif

LV_FONT_DECLARE(agent_font_12)
LV_FONT_DECLARE(agent_font_16)
LV_FONT_DECLARE(agent_font_24)
LV_FONT_DECLARE(agent_pixel_7)
LV_FONT_DECLARE(agent_pixel_14)

/* Creation defaults; apply_theme updates all chrome when the provider changes. */
#define BG 0x101010
#define PANEL 0x1B1B1B
#define TEXT 0xFFFFFF
#define MUTED 0xAFAFAF
#define EDGE 0x414141
#define INK 0x080808
#define CONNECTED 0xB7E994

enum {
    STAGE_GRID_COLUMNS = 7,
    STAGE_GRID_ROWS = 6,
    SESSION_PROJECT_WIDTH = 128,
    SESSION_COUNT_WIDTH = 65,
    SESSION_PAGER_WIDTH = 68,
    SESSION_HEADER_HEIGHT = 26,
    SESSION_CARD_HEIGHT = 81,
    HERO_CONTEXT_WIDTH = 294,
    ACTION_WIDTH = 210,
    PREVIEW_WIDTH = 270,
    DIALOG_CONTEXT_WIDTH = 420
};

typedef struct {
    lv_obj_t *body, *provider, *project, *state, *elapsed;
} session_card_t;

struct agent_ui {
    agent_model_t *model;
    lv_obj_t *root, *brand, *brand_prompt, *brand_title, *connection, *connection_dot, *demo_mode;
    lv_obj_t *hero, *stage, *robot, *stage_floor;
    lv_obj_t *stage_grid[STAGE_GRID_COLUMNS + STAGE_GRID_ROWS];
    lv_obj_t *context, *title, *clock_label, *elapsed, *clock_rule;
    lv_obj_t *action_button, *action, *preview, *action_details, *action_arrow;
    lv_obj_t *session_summary, *sessions, *offline_filter, *offline_filter_thumb, *offline_filter_text;
    lv_obj_t *pager, *page_divider, *page_prev, *page_next, *page_index, *prev_arrow, *next_arrow;
    session_card_t cards[AGENT_SESSION_COUNT];
    lv_obj_t *overlay, *dialog, *dialog_title, *modal_context, *modal_detail, *modal_scroll;
    lv_obj_t *modal_close, *modal_close_text;
    uint32_t pixels[AGENT_PIXEL_WIDTH * AGENT_PIXEL_HEIGHT];
    uint64_t last_frame;
    int last_state, last_provider;
    size_t visible_indices[AGENT_SESSION_LIMIT];
    size_t session_total, visible_count, session_page;
    bool show_initial_selection;
};

static bool glyph_exists(const lv_font_t *font, uint32_t cp)
{
    lv_font_glyph_dsc_t dsc;
    return font->get_glyph_dsc(font, &dsc, cp, 0);
}

bool agent_ui_fonts_cover(const char *text)
{
    while (*text) {
        uint32_t cp;
        text += agent_utf8_next(text, &cp);
        if (cp == '\n' || cp == '\r' || cp == '\t') continue;
        if (!glyph_exists(&agent_font_16, cp) || !glyph_exists(&agent_font_24, cp)) return false;
    }
    return true;
}

void agent_ui_display_text(char *out, size_t capacity, const char *text, const lv_font_t *font)
{
    if (!capacity) return;
    size_t used = 0;
    while (*text) {
        uint32_t cp;
        size_t n = agent_utf8_next(text, &cp);
        bool space = cp == '\t' || cp == '\r';
        bool supported = !space && (cp == '\n' || glyph_exists(font, cp));
        size_t bytes = supported ? n : 1;
        if (used + bytes >= capacity) break;
        if (supported) memcpy(out + used, text, n);
        else out[used] = space ? ' ' : '?';
        used += bytes;
        text += n;
    }
    out[used] = '\0';
}

void agent_ui_fit_text(char *out, size_t capacity, const char *text, int width, const lv_font_t *font)
{
    char safe[AGENT_DETAIL_CAPACITY];
    agent_ui_display_text(safe, sizeof(safe), text, font);
    char *newline = strchr(safe, '\n');
    bool shortened = newline != NULL;
    if (newline) *newline = '\0';
    if (!shortened && strlen(safe) < capacity && lv_text_get_width(safe, (uint32_t)strlen(safe), font, 0) <= width) {
        agent_utf8_copy(out, capacity, safe); return;
    }
    if (!capacity) return;
    out[0] = '\0';
    size_t used = 0;
    int dots_width = lv_text_get_width("...", 3, font, 0);
    for (const char *p = safe; *p;) {
        uint32_t cp;
        size_t n = agent_utf8_next(p, &cp);
        if (used + n + 4 > capacity) break;
        memcpy(out + used, p, n);
        out[used + n] = '\0';
        if (lv_text_get_width(out, (uint32_t)(used + n), font, 0) + dots_width > width) {
            out[used] = '\0'; break;
        }
        used += n;
        p += n;
    }
    if (used + 4 <= capacity && dots_width <= width) memcpy(out + used, "...", 4);
}

void agent_ui_fit_project_name(char *out, size_t capacity, const char *text, int width)
{
    if (!capacity) return;
    out[0] = '\0';
    char safe[sizeof(((agent_session_t *)0)->project)];
    agent_ui_display_text(safe, sizeof(safe), text, &agent_font_16);
    for (char *p = strchr(safe, '\n'); p; p = strchr(p + 1, '\n')) *p = ' ';

    size_t bytes = strlen(safe);
    if (bytes < capacity && lv_text_get_width(safe, (uint32_t)bytes, &agent_font_16, 0) <= width) {
        memcpy(out, safe, bytes + 1);
        return;
    }

    static const char ellipsis[] = "…";
    int room = width - lv_text_get_width(ellipsis, sizeof(ellipsis) - 1, &agent_font_16, 0);
    if (room < 0 || capacity < sizeof(ellipsis)) return;

    const char *end = safe + bytes, *prefix = safe, *suffix = end;
    int prefix_width = 0;
    size_t prefix_bytes = (capacity - sizeof(ellipsis)) / 2;
    while (prefix < end) {
        uint32_t cp;
        const char *next = prefix + agent_utf8_next(prefix, &cp);
        size_t length = (size_t)(next - safe);
        int pixels = lv_text_get_width(safe, (uint32_t)length, &agent_font_16, 0);
        if (pixels > room / 2 || length > prefix_bytes) break;
        prefix_width = pixels;
        prefix = next;
    }

    size_t kept = (size_t)(prefix - safe);
    while (suffix > prefix) {
        const char *previous = suffix - 1;
        while (((unsigned char)*previous & 0xc0) == 0x80) --previous;
        size_t length = (size_t)(end - previous);
        int pixels = lv_text_get_width(previous, (uint32_t)length, &agent_font_16, 0);
        if (pixels + prefix_width > room || kept + length + sizeof(ellipsis) > capacity) break;
        suffix = previous;
    }

    memcpy(out, safe, kept);
    memcpy(out + kept, ellipsis, sizeof(ellipsis) - 1);
    memcpy(out + kept + sizeof(ellipsis) - 1, suffix, (size_t)(end - suffix) + 1);
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

static void set_style_color(lv_obj_t *obj, lv_style_prop_t prop, uint32_t color, lv_style_selector_t selector)
{
    lv_style_value_t previous;
    lv_style_value_t next = {.color = lv_color_hex(color)};
    if (lv_obj_get_local_style_prop(obj, prop, &previous, selector) == LV_STYLE_RES_FOUND &&
        lv_color_eq(previous.color, next.color)) return;
    lv_obj_set_local_style_prop(obj, prop, next, selector);
}

static void border(lv_obj_t *obj, uint32_t color)
{
    if (lv_obj_get_style_border_width(obj, LV_PART_MAIN) != 1) lv_obj_set_style_border_width(obj, 1, 0);
    set_style_color(obj, LV_STYLE_BORDER_COLOR, color, 0);
}

static lv_obj_t *panel(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color)
{
    lv_obj_t *obj = box(parent, x, y, w, h, color);
    border(obj, EDGE);
    lv_obj_set_style_radius(obj, 6, 0);
    return obj;
}

static lv_obj_t *label(lv_obj_t *parent, int x, int y, int w, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_width(obj, w);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_label_set_text(obj, text);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

static void set_text(lv_obj_t *label_obj, const char *text)
{
    if (strcmp(lv_label_get_text(label_obj), text)) lv_label_set_text(label_obj, text);
}

static void set_color(lv_obj_t *label_obj, uint32_t color)
{
    set_style_color(label_obj, LV_STYLE_TEXT_COLOR, color, 0);
}

static void set_bg(lv_obj_t *obj, uint32_t color)
{
    set_style_color(obj, LV_STYLE_BG_COLOR, color, 0);
}

static void set_visible(lv_obj_t *obj, bool visible)
{
    bool hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (visible && hidden) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else if (!visible && !hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void set_project_name(lv_obj_t *obj, const agent_session_t *session, int width)
{
    char project[sizeof(session->project)];
    const char *name = session->project[0] ? session->project : "未知项目";
    agent_ui_fit_project_name(project, sizeof(project), name, width);
    set_text(obj, project);
}

static void apply_theme(agent_ui_t *ui, const agent_theme_t *theme)
{
    uint32_t accent = agent_theme_mix(theme->brand, theme->text, 168);
    uint32_t edge = agent_theme_mix(theme->edge, theme->panel, 122);
    uint32_t pressed = agent_theme_mix(theme->brand, theme->panel, 46);
    uint32_t grid = agent_theme_mix(theme->grid, theme->stage, 156);
    set_bg(ui->root, theme->background);
    set_bg(ui->brand, agent_theme_mix(theme->brand, theme->panel, 36));
    set_color(ui->brand_prompt, accent);
    set_color(ui->brand_title, theme->text);
    set_bg(ui->hero, theme->panel);
    border(ui->hero, edge);
    set_bg(ui->stage, theme->stage);
    for (unsigned i = 0; i < STAGE_GRID_COLUMNS + STAGE_GRID_ROWS; ++i) set_bg(ui->stage_grid[i], grid);
    set_bg(ui->stage_floor, theme->grid);
    set_style_color(ui->stage, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(ui->context, theme->muted);
    set_color(ui->clock_label, theme->muted);
    set_color(ui->elapsed, theme->text);
    set_bg(ui->clock_rule, edge);
    set_bg(ui->action_button, theme->background);
    border(ui->action_button, edge);
    set_style_color(ui->action_button, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(ui->action, theme->text);
    set_color(ui->preview, theme->muted);
    set_color(ui->action_details, accent);
    set_color(ui->action_arrow, accent);
    set_bg(ui->session_summary, theme->panel);
    border(ui->session_summary, edge);
    set_color(ui->sessions, theme->text);
    set_bg(ui->page_divider, edge);
    set_bg(ui->offline_filter, theme->panel);
    border(ui->offline_filter, theme->edge);
    set_style_color(ui->offline_filter, LV_STYLE_BG_COLOR,
                    agent_theme_mix(theme->brand, theme->panel, 72), LV_STATE_CHECKED);
    set_style_color(ui->offline_filter, LV_STYLE_BORDER_COLOR, theme->brand, LV_STATE_CHECKED);
    set_style_color(ui->offline_filter, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_style_color(ui->offline_filter, LV_STYLE_BG_COLOR,
                    agent_theme_mix(theme->brand, theme->panel, 104), LV_STATE_CHECKED | LV_STATE_PRESSED);
    set_bg(ui->offline_filter_thumb, agent_theme_mix(theme->text, theme->brand, 190));
    set_color(ui->offline_filter_text, theme->text);
    set_style_color(ui->page_prev, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_style_color(ui->page_next, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(ui->page_index, theme->text);
    set_bg(ui->overlay, theme->ink);
    set_bg(ui->dialog, theme->panel);
    border(ui->dialog, theme->edge);
    set_color(ui->dialog_title, theme->text);
    set_bg(ui->modal_close, theme->background);
    border(ui->modal_close, edge);
    set_style_color(ui->modal_close, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(ui->modal_close_text, accent);
    set_color(ui->modal_context, theme->muted);
    set_bg(ui->modal_scroll, theme->background);
    border(ui->modal_scroll, edge);
    set_style_color(ui->modal_scroll, LV_STYLE_BG_COLOR, theme->muted, LV_PART_SCROLLBAR);
    set_color(ui->modal_detail, theme->text);
}

static size_t last_session_page(const agent_ui_t *ui)
{
    return ui->visible_count ? (ui->visible_count - 1) / AGENT_SESSION_COUNT : 0;
}

static void on_card(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    for (size_t i = 0; i < AGENT_SESSION_COUNT; ++i) {
        if (lv_event_get_target(event) == ui->cards[i].body) {
            const agent_session_t *session = agent_ui_session_on_page(ui, i);
            if (session && (!agent_ui_hides_offline(ui) || session->connected))
                ui->model->selected = (size_t)(session - ui->model->sessions);
            return;
        }
    }
}

static void step_session_page(agent_ui_t *ui, bool forward)
{
    if (forward && ui->session_page < last_session_page(ui)) ++ui->session_page;
    if (!forward && ui->session_page) --ui->session_page;
}

static void on_page(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    step_session_page(ui, lv_event_get_target(event) == ui->page_next);
}

static void on_card_swipe(lv_event_t *event)
{
    lv_indev_t *indev = lv_event_get_param(event);
    if (!indev) return;
    lv_dir_t direction = lv_indev_get_gesture_dir(indev);
    if (direction == LV_DIR_LEFT || direction == LV_DIR_RIGHT)
        step_session_page(lv_event_get_user_data(event), direction == LV_DIR_LEFT);
    lv_indev_wait_release(indev);
}

static void update_filter_switch(agent_ui_t *ui)
{
    bool online = agent_ui_hides_offline(ui);
    set_text(ui->offline_filter_text, online ? AGENT_FILTER_LABEL_ONLINE : AGENT_FILTER_LABEL_ALL);
    lv_obj_align(ui->offline_filter_thumb, online ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, online ? -3 : 3, 0);
    lv_obj_align(ui->offline_filter_text, online ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, online ? 2 : -2, 0);
}

static void on_filter(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    update_filter_switch(ui);
    ui->session_page = 0;
}

static void on_open(lv_event_t *event) { agent_ui_details(lv_event_get_user_data(event), true); }
static void on_close(lv_event_t *event) { agent_ui_details(lv_event_get_user_data(event), false); }

static void clickable(lv_obj_t *obj, lv_event_cb_t callback, agent_ui_t *ui)
{
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(obj, callback, LV_EVENT_CLICKED, ui);
    lv_obj_set_style_bg_color(obj, lv_color_hex(0x353535), LV_STATE_PRESSED);
}

static void draw_robot(agent_ui_t *ui, agent_state_t state, uint64_t frame)
{
    agent_pixel_render(ui->pixels, ui->model->sessions[ui->model->selected].agent, state, frame);
    lv_obj_invalidate(ui->robot);
}

agent_ui_t *agent_ui_create(lv_obj_t *parent, agent_model_t *model)
{
    agent_ui_t *ui = lv_malloc_zeroed(sizeof(*ui));
    if (!ui) return NULL;
    ui->model = model;
    ui->last_state = -1;
    ui->last_provider = -1;
    ui->show_initial_selection = model->selected != 0;
    ui->last_frame = UINT64_MAX;
    ui->root = box(parent, 0, 0, 480, 272, BG);
    ui->brand = box(ui->root, 12, 8, 24, 22, PANEL);
    lv_obj_set_style_radius(ui->brand, 4, 0);
    ui->brand_prompt = label(ui->brand, 0, 7, 24, &agent_pixel_7, TEXT, ">_");
    lv_obj_set_style_text_align(ui->brand_prompt, LV_TEXT_ALIGN_CENTER, 0);
    ui->brand_title = label(ui->root, 44, 12, 126, &agent_pixel_14, TEXT, "AGENT DESK");
    ui->offline_filter = panel(ui->root, 176, 6, 86, 26, PANEL);
    lv_obj_set_style_radius(ui->offline_filter, 9, 0);
    lv_obj_set_ext_click_area(ui->offline_filter, 4);
    lv_obj_add_flag(ui->offline_filter, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_CHECKABLE);
    lv_obj_add_event_cb(ui->offline_filter, on_filter, LV_EVENT_VALUE_CHANGED, ui);
    ui->offline_filter_thumb = box(ui->offline_filter, 0, 0, 16, 16, TEXT);
    lv_obj_set_style_radius(ui->offline_filter_thumb, 5, 0);
    ui->offline_filter_text = label(ui->offline_filter, 0, 0, 58, &agent_font_12, TEXT, "");
    lv_obj_set_style_text_align(ui->offline_filter_text, LV_TEXT_ALIGN_CENTER, 0);
    update_filter_switch(ui);

    ui->session_summary = panel(ui->root, 270, 6, SESSION_COUNT_WIDTH, SESSION_HEADER_HEIGHT, PANEL);
    ui->sessions = label(ui->session_summary, 2, 0, SESSION_COUNT_WIDTH - 4, &agent_font_12, TEXT, "");
    lv_obj_set_style_text_align(ui->sessions, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui->sessions, LV_ALIGN_LEFT_MID, 2, 0);
    ui->pager = box(ui->session_summary, SESSION_COUNT_WIDTH - 2, 0,
                    SESSION_PAGER_WIDTH, SESSION_HEADER_HEIGHT - 2, BG);
    lv_obj_set_style_bg_opa(ui->pager, LV_OPA_TRANSP, 0);
    ui->page_divider = box(ui->pager, 0, 5, 1, 14, EDGE);
    ui->page_prev = box(ui->pager, 1, 0, 16, SESSION_HEADER_HEIGHT - 2, PANEL);
    ui->page_next = box(ui->pager, 51, 0, 17, SESSION_HEADER_HEIGHT - 2, PANEL);
    lv_obj_set_style_bg_opa(ui->page_prev, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(ui->page_next, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(ui->page_prev, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ui->page_next, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(ui->page_prev, 4);
    lv_obj_set_ext_click_area(ui->page_next, 4);
    ui->prev_arrow = label(ui->page_prev, 0, 0, 16, &agent_font_12, TEXT, "<");
    ui->next_arrow = label(ui->page_next, 0, 0, 17, &agent_font_12, TEXT, ">");
    lv_obj_set_style_text_align(ui->prev_arrow, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(ui->next_arrow, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(ui->prev_arrow);
    lv_obj_center(ui->next_arrow);
    clickable(ui->page_prev, on_page, ui);
    clickable(ui->page_next, on_page, ui);
    ui->page_index = label(ui->pager, 17, 0, 34, &agent_font_12, TEXT, "");
    lv_obj_set_style_text_align(ui->page_index, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui->page_index, LV_ALIGN_LEFT_MID, 17, 0);

    ui->connection_dot = box(ui->root, 408, 17, 5, 5, CONNECTED);
    lv_obj_set_style_radius(ui->connection_dot, LV_RADIUS_CIRCLE, 0);
    ui->connection = label(ui->root, 392, 8, 76, &agent_font_16, CONNECTED, "已连接");
    lv_obj_set_style_text_align(ui->connection, LV_TEXT_ALIGN_RIGHT, 0);
    ui->hero = panel(ui->root, 12, 38, 456, 140, PANEL);
    ui->stage = box(ui->hero, 4, 4, 130, 130, PANEL);
    lv_obj_set_style_radius(ui->stage, 4, 0);
    for (int i = 0; i < STAGE_GRID_COLUMNS; ++i)
        ui->stage_grid[i] = box(ui->stage, 11 + i * 18, 13, 1, 105, EDGE);
    for (int i = 0; i < STAGE_GRID_ROWS; ++i)
        ui->stage_grid[STAGE_GRID_COLUMNS + i] = box(ui->stage, 11, 22 + i * 18, 109, 1, EDGE);
    ui->stage_floor = box(ui->stage, 38, 123, 54, 2, EDGE);
    ui->robot = lv_canvas_create(ui->stage);
    lv_canvas_set_buffer(ui->robot, ui->pixels, AGENT_PIXEL_WIDTH, AGENT_PIXEL_HEIGHT, LV_COLOR_FORMAT_ARGB8888);
    lv_obj_set_pos(ui->robot, 17, 5);
    lv_obj_remove_flag(ui->robot, LV_OBJ_FLAG_CLICKABLE);
    clickable(ui->stage, on_open, ui);

    ui->context = label(ui->hero, 149, 3, HERO_CONTEXT_WIDTH, &agent_font_16, MUTED, "");
    ui->demo_mode = label(ui->hero, 343, 3, 100, &agent_font_16, MUTED, "");
    lv_obj_set_style_text_align(ui->demo_mode, LV_TEXT_ALIGN_RIGHT, 0);
    ui->title = label(ui->hero, 149, 30, 169, &agent_font_24, TEXT, "");
    ui->clock_rule = box(ui->hero, 324, 31, 1, 34, EDGE);
    ui->clock_label = label(ui->hero, 332, 24, 111, &agent_font_16, MUTED, "");
    ui->elapsed = label(ui->hero, 332, 52, 111, &agent_pixel_14, TEXT, "");
    lv_obj_set_style_text_align(ui->clock_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_align(ui->elapsed, LV_TEXT_ALIGN_RIGHT, 0);
    ui->action_button = panel(ui->hero, 149, 79, 294, 53, BG);
    ui->action_details = label(ui->action_button, 226, 4, 39, &agent_font_16, TEXT, "详情");
    lv_obj_set_style_text_align(ui->action_details, LV_TEXT_ALIGN_RIGHT, 0);
    ui->action_arrow = label(ui->action_button, 272, 9, 12, &agent_pixel_14, TEXT, ">");
    ui->action = label(ui->action_button, 10, 4, ACTION_WIDTH, &agent_font_16, TEXT, "");
    ui->preview = label(ui->action_button, 10, 26, PREVIEW_WIDTH, &agent_font_16, MUTED, "");
    clickable(ui->action_button, on_open, ui);

    lv_obj_t *card_strip = box(ui->root, 12, 184, 456, SESSION_CARD_HEIGHT, BG);
    lv_obj_set_style_bg_opa(card_strip, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(card_strip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(card_strip, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card_strip, on_card_swipe, LV_EVENT_GESTURE, ui);

    for (size_t i = 0; i < AGENT_SESSION_COUNT; ++i) {
        int x = (int)i * 154;
        session_card_t *card = &ui->cards[i];
        card->body = panel(card_strip, x, 0, 148, SESSION_CARD_HEIGHT, PANEL);
        card->provider = label(card->body, 9, 9, SESSION_PROJECT_WIDTH, &agent_pixel_7, MUTED, "");
        card->project = label(card->body, 9, 21, SESSION_PROJECT_WIDTH, &agent_font_16, TEXT, "");
        card->state = label(card->body, 9, 53, 56, &agent_font_16, TEXT, "");
        card->elapsed = label(card->body, 66, 53, 71, &agent_font_16, MUTED, "");
        lv_obj_set_style_text_align(card->elapsed, LV_TEXT_ALIGN_RIGHT, 0);
        clickable(card->body, on_card, ui);
    }

    ui->overlay = box(ui->root, 0, 0, 480, 272, INK);
    lv_obj_set_style_bg_opa(ui->overlay, LV_OPA_80, 0);
    lv_obj_add_flag(ui->overlay, LV_OBJ_FLAG_CLICKABLE);
    ui->dialog = panel(ui->overlay, 16, 16, 448, 240, PANEL);
    ui->dialog_title = label(ui->dialog, 13, 7, 310, &agent_font_24, TEXT, "会话详情");
    ui->modal_close = panel(ui->dialog, 349, 8, 84, 40, BG);
    ui->modal_close_text = label(ui->modal_close, 0, 7, 82, &agent_font_16, TEXT, "关闭");
    lv_obj_set_style_text_align(ui->modal_close_text, LV_TEXT_ALIGN_CENTER, 0);
    clickable(ui->modal_close, on_close, ui);
    ui->modal_context = label(ui->dialog, 13, 46, DIALOG_CONTEXT_WIDTH, &agent_font_16, MUTED, "");
    lv_obj_t *scroll = panel(ui->dialog, 13, 73, 420, 152, BG);
    ui->modal_scroll = scroll;
    lv_obj_add_flag(scroll, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(scroll, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_all(scroll, 12, 0);
    lv_obj_set_style_bg_opa(scroll, LV_OPA_60, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_all(scroll, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(scroll, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(scroll, LV_RADIUS_CIRCLE, LV_PART_SCROLLBAR);
    ui->modal_detail = label(scroll, 0, 0, 392, &agent_font_16, TEXT, "");
    lv_label_set_long_mode(ui->modal_detail, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(ui->modal_detail, 6, 0);
    lv_obj_add_flag(ui->overlay, LV_OBJ_FLAG_HIDDEN);
    agent_ui_update(ui, 0, false);
    return ui;
}

typedef enum { CARD_RUNNING, CARD_ONLINE, CARD_DONE, CARD_OFFLINE } card_priority_t;

static card_priority_t card_priority(const agent_session_t *session)
{
    if (!session->connected || session->state == AGENT_OFFLINE) return CARD_OFFLINE;
    if (agent_session_running(session)) return CARD_RUNNING;
    if (session->state == AGENT_DONE) return CARD_DONE;
    return CARD_ONLINE;
}

static void update_session_view(agent_ui_t *ui)
{
    size_t count = agent_model_session_count(ui->model);
    if (ui->model->selected >= count) ui->model->selected = 0;
    size_t selected_position = AGENT_SESSION_LIMIT;
    ui->visible_count = 0;
    ui->session_total = 0;
    card_priority_t priorities[AGENT_SESSION_LIMIT];
    for (size_t i = 0; i < count; ++i) {
        const agent_session_t *session = &ui->model->sessions[i];
        if (session->session_id[0] && strncmp(session->session_id, "offline-", 8)) ++ui->session_total;
        priorities[i] = card_priority(session);
    }
    card_priority_t last_priority = agent_ui_hides_offline(ui) ? CARD_DONE : CARD_OFFLINE;
    for (card_priority_t priority = CARD_RUNNING; priority <= last_priority; ++priority) {
        for (size_t i = 0; i < count; ++i) {
            if (priorities[i] != priority) continue;
            if (i == ui->model->selected) selected_position = ui->visible_count;
            ui->visible_indices[ui->visible_count++] = i;
        }
    }

    if (ui->show_initial_selection && selected_position < ui->visible_count)
        ui->session_page = selected_position / AGENT_SESSION_COUNT;
    ui->show_initial_selection = false;
    size_t last_page = last_session_page(ui);
    if (ui->session_page > last_page) ui->session_page = last_page;
    if (selected_position == AGENT_SESSION_LIMIT) {
        agent_ui_details(ui, false);
        if (ui->visible_count) ui->model->selected = ui->visible_indices[ui->session_page * AGENT_SESSION_COUNT];
    }
}

static void update_session_cards(agent_ui_t *ui, uint64_t now, const agent_theme_t *theme)
{
    size_t last_page = last_session_page(ui);
    char page_text[24];
    if (agent_ui_hides_offline(ui) && ui->visible_count != ui->session_total)
        snprintf(page_text, sizeof(page_text), "会话%u/%u", (unsigned)ui->visible_count, (unsigned)ui->session_total);
    else snprintf(page_text, sizeof(page_text), "会话 %u", (unsigned)ui->session_total);
    set_text(ui->sessions, page_text);
    int summary_width = SESSION_COUNT_WIDTH + (last_page ? SESSION_PAGER_WIDTH : 0);
    if (lv_obj_get_width(ui->session_summary) != summary_width) lv_obj_set_width(ui->session_summary, summary_width);
    set_visible(ui->pager, last_page > 0);
    if (last_page) {
        snprintf(page_text, sizeof(page_text), "%u/%u", (unsigned)ui->session_page + 1, (unsigned)last_page + 1);
        set_text(ui->page_index, page_text);
        set_color(ui->prev_arrow, ui->session_page > 0 ? theme->text : theme->edge);
        set_color(ui->next_arrow, ui->session_page < last_page ? theme->text : theme->edge);
    }

    for (size_t i = 0; i < AGENT_SESSION_COUNT; ++i) {
        const agent_session_t *session = agent_ui_session_on_page(ui, i);
        session_card_t *card = &ui->cards[i];
        set_visible(card->body, session != NULL);
        if (!session) continue;
        const agent_theme_t *card_theme = agent_theme_get(session->agent);
        bool focused = session == &ui->model->sessions[ui->model->selected];
        char elapsed[32];
        agent_format_elapsed(elapsed, sizeof(elapsed), session, now);
        set_text(card->provider, session->agent == AGENT_CLAUDE ? "CLAUDE CODE" : "CODEX");
        set_project_name(card->project, session, SESSION_PROJECT_WIDTH);
        set_text(card->state, agent_state_short(session->state));
        set_text(card->elapsed, elapsed);

        uint32_t state_color = agent_theme_state_color(session->agent, session->state);
        uint32_t surface = agent_theme_mix(card_theme->panel, card_theme->background, 184);
        set_color(card->state, agent_theme_mix(state_color, card_theme->text, 184));
        set_color(card->provider, agent_theme_mix(card_theme->brand, card_theme->text, 168));
        set_color(card->project, card_theme->text);
        set_color(card->elapsed, focused ? card_theme->text : card_theme->muted);
        border(card->body, focused ? card_theme->brand : agent_theme_mix(card_theme->edge, surface, 112));
        set_bg(card->body, focused ? agent_theme_mix(card_theme->brand, card_theme->panel, 22) : surface);
        set_style_color(card->body, LV_STYLE_BG_COLOR,
                        agent_theme_mix(card_theme->brand, card_theme->panel, 46), LV_STATE_PRESSED);
    }
}

void agent_ui_update(agent_ui_t *ui, uint64_t now, bool playing)
{
    update_session_view(ui);
    bool has_session = ui->visible_count != 0;
    const agent_session_t *s = &ui->model->sessions[ui->model->selected];
    const agent_theme_t *theme = agent_theme_get(s->agent);
    agent_state_t state = s->state;
    uint32_t accent = agent_theme_state_color(s->agent, state);
    if (ui->last_provider != (int)s->agent) apply_theme(ui, theme);
    set_visible(ui->context, has_session);
    set_visible(ui->clock_rule, has_session);
    set_visible(ui->clock_label, has_session);
    set_visible(ui->elapsed, has_session);
    set_visible(ui->action_button, has_session);
    set_text(ui->title, has_session ? agent_state_title(state) : "暂无在线会话");
    set_color(ui->title, agent_theme_mix(accent, theme->text, 184));
    const char *connection_text = s->connected ? "已连接" : "已断线";
    uint32_t connection_color = s->connected ? CONNECTED : agent_theme_state_color(s->agent, AGENT_OFFLINE);
    set_text(ui->connection, connection_text);
    set_color(ui->connection, connection_color);
    set_bg(ui->connection_dot, connection_color);
    int dot_x = 458 - lv_text_get_width(connection_text, (uint32_t)strlen(connection_text), &agent_font_16, 0);
    if (lv_obj_get_x(ui->connection_dot) != dot_x) lv_obj_set_x(ui->connection_dot, dot_x);
    set_visible(ui->demo_mode, s->demo);
    if (s->demo) {
        set_text(ui->demo_mode, playing ? "模拟 · 播放" : "模拟 · 暂停");
        set_color(ui->demo_mode, playing ? agent_theme_mix(theme->brand, theme->text, 168) : theme->muted);
    }
    if (has_session) {
        char compact[512], elapsed[32];
        set_project_name(ui->context, s, s->demo ? HERO_CONTEXT_WIDTH - 106 : HERO_CONTEXT_WIDTH);
        const char *action = s->action[0] ? s->action : "未知";
        if (!s->action[0] && state == AGENT_WAITING) action = "请回到终端";
        agent_ui_fit_text(compact, sizeof(compact), action, ACTION_WIDTH, &agent_font_16);
        set_text(ui->action, compact);
        agent_ui_fit_text(compact, sizeof(compact), s->detail[0] ? s->detail : "暂无详情", PREVIEW_WIDTH, &agent_font_16);
        set_text(ui->preview, compact);
        agent_format_elapsed(elapsed, sizeof(elapsed), s, now);
        set_text(ui->elapsed, elapsed);
        set_text(ui->clock_label, s->connected ? "本轮耗时" : "断线前耗时");
    }

    update_session_cards(ui, now, theme);

    uint64_t frame = state == AGENT_OFFLINE ? 0 : now / 180;
    if (frame != ui->last_frame || ui->last_state != (int)state || ui->last_provider != (int)s->agent) {
        draw_robot(ui, state, frame);
        ui->last_frame = frame;
        ui->last_state = (int)state;
        ui->last_provider = (int)s->agent;
    }
    if (agent_ui_details_visible(ui)) {
        char text[AGENT_DETAIL_CAPACITY];
        set_project_name(ui->modal_context, s, DIALOG_CONTEXT_WIDTH);
        agent_ui_display_text(text, sizeof(text), s->detail[0] ? s->detail : "暂无详情", &agent_font_16);
        set_text(ui->modal_detail, text);
    }
}

void agent_ui_details(agent_ui_t *ui, bool visible)
{
    if (visible && ui->visible_count) {
        if (!agent_ui_details_visible(ui)) lv_obj_scroll_to_y(ui->modal_scroll, 0, LV_ANIM_OFF);
        lv_obj_remove_flag(ui->overlay, LV_OBJ_FLAG_HIDDEN);
    }
    else lv_obj_add_flag(ui->overlay, LV_OBJ_FLAG_HIDDEN);
}

bool agent_ui_details_visible(const agent_ui_t *ui)
{
    return !lv_obj_has_flag(ui->overlay, LV_OBJ_FLAG_HIDDEN);
}

size_t agent_ui_session_page(const agent_ui_t *ui)
{
    return ui->session_page;
}

const agent_session_t *agent_ui_session_on_page(const agent_ui_t *ui, size_t slot)
{
    size_t position = ui->session_page * AGENT_SESSION_COUNT + slot;
    if (slot >= AGENT_SESSION_COUNT || position >= ui->visible_count) return NULL;
    size_t index = ui->visible_indices[position];
    return index < agent_model_session_count(ui->model) ? &ui->model->sessions[index] : NULL;
}

bool agent_ui_hides_offline(const agent_ui_t *ui)
{
    return lv_obj_has_state(ui->offline_filter, LV_STATE_CHECKED);
}

void agent_ui_destroy(agent_ui_t *ui)
{
    if (!ui) return;
    lv_obj_delete(ui->root);
    lv_free(ui);
}
