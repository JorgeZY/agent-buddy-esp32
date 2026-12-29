#include "agent_ui.h"
#include "desk_views.h"
#include "agent_filter_labels.h"
#include "utf8.h"
#include "pixel_animation.h"
#include "agent_theme.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#if LVGL_VERSION_MAJOR != 9 || LVGL_VERSION_MINOR != 2 || LVGL_VERSION_PATCH != 2
#error "Agent Desk requires exactly LVGL 9.2.2"
#endif

LV_FONT_DECLARE(agent_font_12)
LV_FONT_DECLARE(agent_font_16)
LV_FONT_DECLARE(agent_font_24)
LV_FONT_DECLARE(agent_session_cjk_16)
LV_FONT_DECLARE(agent_pixel_7)
LV_FONT_DECLARE(agent_pixel_14)
LV_FONT_DECLARE(agent_pixel_98)

/* Creation defaults; apply_theme updates the chrome for the active palette. */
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
    SESSION_NAME_WIDTH = 128,
    SESSION_COUNT_WIDTH = 62,
    SESSION_PAGER_WIDTH = 64,
    SESSION_HEADER_HEIGHT = 26,
    SESSION_CARD_HEIGHT = 81,
    SESSION_SWIPE_DISTANCE = 24,
    BUTTON_TEXT_Y_OFFSET = 1, /* Center the ink of the 16px Chinese font. */
    HERO_CONTEXT_WIDTH = 294,
    USAGE_WIDTH = 174,
    USAGE_WAIT_WIDTH = 64,
    ACTION_WIDTH = 210,
    PREVIEW_WIDTH = 270,
    DIALOG_CONTEXT_WIDTH = 448,
    DETAIL_ROW_WIDTH = 424,
    DETAIL_ROW_COUNT = 1 + AGENT_PAST_TOOL_LIMIT,
    SETTING_WIDTH = 144,
    SETTING_STEP = 152,
    THEME_CARD_WIDTH = 106,
    THEME_CARD_GAP = 8,
    THEME_STAGE_WIDTH = THEME_CARD_WIDTH - 12,
    THEME_PREVIEW_WIDTH = AGENT_PIXEL_COLUMNS,
    THEME_PREVIEW_HEIGHT = AGENT_PIXEL_ROWS,
    RADAR_PLOT_WIDTH = 226,
    RADAR_PLOT_HEIGHT = 198,
    RADAR_PX_PER_METER = 57,
    RADAR_ORIGIN_BOTTOM = 16,
    CLOCK_CENTER_X = 240,
    CLOCK_CARD_WIDTH = 210,
    CLOCK_CARD_HEIGHT = 140,
    CLOCK_CARD_GAP = 22,
    CLOCK_LEFT_X = CLOCK_CENTER_X - CLOCK_CARD_GAP / 2 - CLOCK_CARD_WIDTH,
    CLOCK_RIGHT_X = CLOCK_CENTER_X + CLOCK_CARD_GAP / 2,
    CLOCK_CARD_Y = 70,
    CLOCK_HALF_HEIGHT = CLOCK_CARD_HEIGHT / 2 - 1,
    CLOCK_BOTTOM_Y = CLOCK_CARD_HEIGHT - CLOCK_HALF_HEIGHT,
    CLOCK_FACE_HEIGHT = CLOCK_HALF_HEIGHT - 1,
    CLOCK_FACE_WIDTH = CLOCK_CARD_WIDTH - 2,
    CLOCK_DIGIT_ROWS = 7,
    CLOCK_DIGIT_COLUMNS = 5,
    CLOCK_DIGIT_CELL = 14,
    CLOCK_DIGIT_ADVANCE = (CLOCK_DIGIT_COLUMNS + 1) * CLOCK_DIGIT_CELL,
    CLOCK_DIGIT_Y = (CLOCK_CARD_HEIGHT - CLOCK_DIGIT_ROWS * CLOCK_DIGIT_CELL) / 2,
    CLOCK_SPRITE_LEFT_X = CLOCK_LEFT_X + 34,
    CLOCK_SPRITE_RIGHT_X = CLOCK_CENTER_X * 2 - CLOCK_SPRITE_LEFT_X - AGENT_CLOCK_SPRITE_WIDTH,
    CLOCK_FLIP_MS = 480,
    CLOCK_EDGE_ON_HEIGHT = 5,
    CLOCK_FLIP_SHADOW_HEIGHT = 3,
    CLOCK_SPRITE_FRAME_MS = 240,
    CLOCK_METRIC_Y = CLOCK_CARD_Y + CLOCK_CARD_HEIGHT + 7,
    CLOCK_METRIC_HEIGHT = 36,
    CLOCK_METRIC_TITLE_X = 38,
    CLOCK_METRIC_TEXT_GAP = 4,
    CLOCK_METRIC_RIGHT_PAD = 6,
    CLOCK_METRIC_LETTER_SPACING = -1,
    HISTORY_PERIOD_COUNT = 2,
    HISTORY_TICK_COUNT = 7,
    HISTORY_SHARE_WIDTH = 420,
    HISTORY_PLOT_X = 57,
    HISTORY_PLOT_Y = 32,
    HISTORY_PLOT_WIDTH = 367,
    HISTORY_PLOT_HEIGHT = 56,
    HISTORY_METRIC_WIDTH = 164,
    HISTORY_DATE_WIDTH = 44,
    HISTORY_SCALE_WIDTH = 43,
    HISTORY_DAY_LEFT = 112,
    HISTORY_DAY_RIGHT = 433,
    HISTORY_DRAG_SLOP = 5,
    HISTORY_OPTION_HEIGHT = 39,
    HISTORY_OPTION_STRIDE = HISTORY_OPTION_HEIGHT + 3,
    HISTORY_OPTION_PAD = 2,
    HISTORY_OPTION_SLOTS = 8, /* A 171px list shows at most six partial or full rows. */
    HISTORY_OPTION_VALUE_WIDTH = 126,
    HISTORY_OPTION_SHARE_WIDTH = 63
};

typedef enum { CLOCK_HIDDEN, CLOCK_MANUAL, CLOCK_AUTOMATIC } clock_mode_t;
typedef enum { SHORTCUT_NONE, SHORTCUT_FILES, SHORTCUT_CLOCK, SHORTCUT_TODAY } shortcut_t;
typedef enum { DETAIL_CALL, DETAIL_HISTORY, DETAIL_FILES } detail_mode_t;
typedef enum { JUMP_RUNNING, JUMP_WAITING, JUMP_ERROR, JUMP_COUNT } session_jump_t;
static const char *const theme_names[AGENT_THEME_COUNT] = {"双子", "胖橘", "山狸", "墨团"};
static const struct { unsigned seconds; const char *label; } idle_choices[] = {
    {30, "30 秒"}, {AGENT_CLOCK_DEFAULT_SECONDS, "1 分钟"}, {300, "5 分钟"}, {0, "手动"}
};
#define IDLE_CHOICE_COUNT (sizeof(idle_choices) / sizeof(idle_choices[0]))
typedef enum { CLOCK_TOP, CLOCK_BOTTOM, CLOCK_HALF_COUNT } clock_half_t;

extern const uint8_t agent_clock_digit_rows[10][CLOCK_DIGIT_ROWS];

typedef struct {
    lv_obj_t *shadow, *case_body, *hinges[CLOCK_HALF_COUNT], *flap;
    lv_obj_t *base[CLOCK_HALF_COUNT], *base_digits[CLOCK_HALF_COUNT];
    uint32_t face_color[CLOCK_HALF_COUNT], digit_color[CLOCK_HALF_COUNT], fold_shadow, edge_color;
    int32_t angle;
    char value[3], previous[3];
} clock_card_t;

typedef struct {
    lv_obj_t *body, *badge, *icon, *title, *value;
    int32_t value_width;
    uint32_t pixels[AGENT_CLOCK_METRIC_ICON_SIZE * AGENT_CLOCK_METRIC_ICON_SIZE];
} clock_metric_t;

typedef struct {
    char source[AGENT_SESSION_LABEL_CAPACITY];
    int width;
} name_cache_t;

typedef struct {
    lv_obj_t *body, *provider, *name, *state, *elapsed, *indicator;
    name_cache_t label;
    const agent_theme_t *theme;
    agent_kind_t agent;
    agent_state_t status;
    bool focused;
    char suffix[5];
} session_card_t;

typedef struct {
    lv_obj_t *heading, *name, *outcome, *summary, *arrow, *preview;
} detail_row_t;

_Static_assert(AGENT_CHANGED_FILE_LIMIT <= DETAIL_ROW_COUNT, "Tool and file views share rows");

typedef struct {
    lv_obj_t *body, *name, *selected_text;
} theme_card_t;

typedef struct {
    lv_obj_t *body, *text;
} ui_button_t;

typedef struct {
    lv_obj_t *page, *icon, *summary, *volume, *slider, *heading, *hint;
    ui_button_t entry, mute, away, minus, plus;
    ui_button_t alerts[DESK_SOUND_COUNT], preview[DESK_SOUND_COUNT][AGENT_PROVIDER_COUNT];
    lv_obj_t *enabled[DESK_SOUND_COUNT], *stripe[DESK_SOUND_COUNT];
    desk_sound_settings_t settings;
    desk_sound_events_t events;
    agent_sound_callback_t callback;
    void *context;
    uint64_t quiet_until;
    desk_sound_kind_t last;
} sound_view_t;

typedef struct {
    lv_obj_t *view, *title, *status, *plot, *scale[3], *summary;
    lv_obj_t *target_count, *target_position, *seat_status, *hint;
    ui_button_t back, toggle, calibrate, reset;
    const agent_theme_t *theme;
    agent_radar_point_t points[AGENT_RADAR_TARGET_LIMIT], seat;
    size_t count;
    agent_radar_presence_t presence;
    bool automatic, auto_entered, consumed;
} radar_view_t;

typedef struct {
    lv_obj_t *body, *key, *name, *count, *share;
    size_t rank;
} history_option_t;

typedef struct {
    lv_obj_t *body, *label, *description;
    char id[AGENT_INTERACTION_ID_BYTES];
    unsigned seconds;
} interaction_row_t;

typedef struct {
    lv_obj_t *screen, *title, *project, *progress, *status, *scroll, *text, *timer;
    ui_button_t entry, back, handoff, secondary, primary;
    interaction_row_t rows[AGENT_INTERACTION_LIMIT];
    agent_interaction_callback_t callback;
    void *context;
    char entry_id[AGENT_INTERACTION_ID_BYTES], active_id[AGENT_INTERACTION_ID_BYTES];
    char shortcut_id[AGENT_INTERACTION_ID_BYTES];
    char submitted[AGENT_INTERACTION_LIMIT][AGENT_INTERACTION_ID_BYTES];
    uint8_t masks[AGENT_INTERACTION_QUESTION_LIMIT];
    size_t question;
    bool from_list, content_supported, send_failed;
} interaction_view_t;

typedef struct {
    lv_obj_t *view, *title, *back_arrow, *summary, *chart, *chart_title, *empty, *plot;
    ui_button_t back, periods[HISTORY_PERIOD_COUNT];
    lv_obj_t *selector, *model_name, *model_key, *selector_arrow, *selector_rule, *model_list;
    history_option_t options[HISTORY_OPTION_SLOTS];
    size_t first_option;
    lv_obj_t *total_title, *total_value, *extra_title, *extra_value, *share, *bars;
    lv_obj_t *day_keys[2], *day_names[2], *day_values[2];
    ui_button_t day_reset;
    lv_obj_t *legend_buttons[2], *legend_keys[2], *legend_names[2];
    lv_obj_t *grid[3], *scale[3], *dates[HISTORY_TICK_COUNT];
    const agent_theme_t *theme;
    agent_token_history_t displayed;
    uint64_t model_totals[AGENT_TOKEN_HISTORY_MODELS];
    size_t model_order[AGENT_TOKEN_HISTORY_MODELS];
    uint64_t day_totals[AGENT_TOKEN_HISTORY_DAYS];
    uint64_t total, peak;
    size_t first_day, day_count, choice;
    size_t day_focus;
    char day_date[11];
    int32_t day_press_x;
    bool day_dragged, picker_dirty;
    unsigned period;
} token_history_view_t;

static void refresh_token_history(agent_ui_t *ui, bool force);
static void select_history_day(token_history_view_t *view, size_t day);
static void update_history_picker(agent_ui_t *ui, bool reveal_selected);
static void on_history_list(lv_event_t *event);
static void update_dashboard(agent_ui_t *ui, uint64_t now, bool playing);
static void apply_interaction_theme(agent_ui_t *ui);
static void update_details(agent_ui_t *ui, const agent_session_t *session);

struct agent_ui {
    agent_model_t *model;
    lv_obj_t *root, *connection, *connection_dot, *demo_mode;
    ui_button_t jumps[JUMP_COUNT], idle_buttons[IDLE_CHOICE_COUNT];
    unsigned jump_counts[JUMP_COUNT];
    const agent_theme_t *jump_theme;
    lv_obj_t *idle_label;
    unsigned idle_seconds;
    lv_obj_t *hero, *stage, *robot, *stage_floor;
    lv_obj_t *stage_grid[STAGE_GRID_COLUMNS + STAGE_GRID_ROWS];
    lv_obj_t *context, *title, *clock_label, *elapsed, *clock_rule;
    lv_obj_t *action_button, *action, *preview, *action_details, *action_arrow, *action_mark;
    name_cache_t hero_label, modal_label;
    char action_source[sizeof(((agent_session_t *)0)->action) + AGENT_TOOL_NAME_CAPACITY + 8];
    lv_obj_t *session_summary, *sessions, *offline_filter, *offline_filter_thumb, *offline_filter_text;
    lv_obj_t *pager, *page_divider, *page_prev, *page_next, *page_index, *prev_arrow, *next_arrow;
    session_card_t cards[AGENT_SESSION_COUNT];
    lv_obj_t *overlay, *dialog_title, *modal_context, *modal_scroll, *modal_count;
    ui_button_t call_tab, tools_tab, files_tab;
    detail_mode_t detail_mode;
    uint32_t detail_number; /* Zero follows the latest call. */
    uint32_t pressed_tool_number;
    detail_row_t rows[DETAIL_ROW_COUNT];
    lv_obj_t *recent_panel, *recent_heading, *recent_arrow, *recent_tools[2], *recent_previews[2];
    lv_obj_t *recent_results[2];
    lv_obj_t *shortcut_panel, *shortcut_caption, *shortcut_title, *shortcut_value, *shortcut_arrow;
    shortcut_t shortcut;
    bool daily_panel, history_return_dashboard;
    uint64_t daily_tokens;
    uint32_t daily_claude, daily_codex;
    unsigned daily_minute;
    bool daily_has_tokens, daily_has_counts;
    size_t displayed_changed_count;
    char displayed_files[AGENT_CHANGED_FILE_LIMIT][AGENT_CHANGED_FILE_CAPACITY];
    uint32_t displayed_tool_count;
    agent_tool_outcome_t displayed_outcome;
    size_t displayed_previous_count;
    char displayed_tool[AGENT_TOOL_NAME_CAPACITY];
    agent_past_tool_t displayed_previous[AGENT_PAST_TOOL_LIMIT];
    lv_obj_t *modal_close, *modal_close_text;
    lv_obj_t *settings_button, *settings_icon;
    lv_obj_t *hub_dot;
    ui_button_t hub_entry;
    lv_obj_t *settings, *settings_title, *settings_mark, *settings_menu, *theme_page;
    lv_obj_t *settings_back, *settings_back_text, *settings_back_arrow;
    ui_button_t settings_tiles[SETTING_COUNT];
    lv_obj_t *theme_name, *radar_connection, *idle_divider;
    lv_obj_t *clock, *clock_date, *clock_token_arrow;
    lv_obj_t *clock_colon[2], *clock_sprites[2];
    clock_card_t clock_cards[2];
    clock_metric_t clock_completed, clock_tokens;
    theme_card_t theme_cards[AGENT_THEME_COUNT];
    sound_view_t sound;
    radar_view_t radar;
    token_history_view_t token_history;
    interaction_view_t interaction;
    desk_views_t *views;
    lv_obj_t *usage_entry, *usage_label, *usage_arrow, *usage_value, *team_badge, *team_text;
    uint32_t usage_fill, usage_track, log_window;
    uint8_t usage_percent;
    /* Clock and dashboard canvases are mutually exclusive. Rebuild the
     * first frame when ownership switches, then update only changed cells. */
    union {
        struct {
            uint32_t pixels[AGENT_PIXEL_WIDTH * AGENT_PIXEL_HEIGHT];
            uint32_t grid[AGENT_PIXEL_COLUMNS * AGENT_PIXEL_ROWS];
        } desk;
        uint32_t clock[2][AGENT_CLOCK_SPRITE_WIDTH * AGENT_CLOCK_SPRITE_HEIGHT];
        desk_sprites_t views;
    } sprites;
    uint32_t theme_pixels[AGENT_THEME_COUNT + 1][THEME_PREVIEW_WIDTH * THEME_PREVIEW_HEIGHT];
    uint64_t last_frame, now_ms;
    uint64_t clock_idle_since, clock_sprite_frame;
    unsigned clock_minute;
    int last_state, last_provider;
    lv_point_t card_press;
    char clock_day[11];
    char detail_source[AGENT_DETAIL_CAPACITY];
    agent_theme_id_t theme;
    clock_mode_t clock_mode;
    clock_mode_t history_return_clock;
    size_t visible_indices[AGENT_SESSION_LIMIT];
    size_t session_total, visible_count, session_page;
    bool show_initial_selection, playing, clock_idle_counting, clock_swiped, clock_time_known;
    bool modal_detail_current, recent_current, preview_current;
};

static bool glyph_exists(const lv_font_t *font, uint32_t cp)
{
    lv_font_glyph_dsc_t dsc;
    return lv_font_get_glyph_dsc(font, &dsc, cp, 0) && !dsc.is_placeholder;
}

static const lv_font_t *session_title_font(void)
{
    static lv_font_t font;
    if (!font.fallback) {
        font = agent_font_16;
        font.fallback = &agent_session_cjk_16;
    }
    return &font;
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

static bool display_text(char *out, size_t capacity, const char *text, const lv_font_t *font, bool single_line)
{
    if (!capacity) return false;
    size_t used = 0;
    while (*text) {
        uint32_t cp;
        size_t n = agent_utf8_next(text, &cp);
        if (single_line && cp == '\n') break;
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
    return *text == '\0';
}

void agent_ui_display_text(char *out, size_t capacity, const char *text, const lv_font_t *font)
{
    display_text(out, capacity, text, font, false);
}

void agent_ui_fit_text(char *out, size_t capacity, const char *text, int width, const lv_font_t *font)
{
    if (!capacity) return;
    /* Use the caller's buffer, including in nested LVGL input callbacks on the board. */
    if (display_text(out, capacity, text, font, true) &&
        lv_text_get_width(out, (uint32_t)strlen(out), font, 0) <= width) return;
    size_t used = 0;
    int pixels = 0;
    int dots_width = lv_text_get_width("...", 3, font, 0);
    while (out[used]) {
        uint32_t cp;
        size_t n = agent_utf8_next(out + used, &cp);
        if (used + n + 4 > capacity) break;
        pixels += lv_text_get_width(out + used, (uint32_t)n, font, 0);
        if (pixels + dots_width > width) break;
        used += n;
    }
    out[used] = '\0';
    if (used + 4 <= capacity && dots_width <= width) memcpy(out + used, "...", 4);
}

void agent_ui_fit_project_name(char *out, size_t capacity, const char *text, int width)
{
    if (!capacity) return;
    out[0] = '\0';
    const lv_font_t *font = session_title_font();
    char safe[AGENT_CHANGED_FILE_CAPACITY];
    agent_ui_display_text(safe, sizeof(safe), text, font);
    for (char *p = strchr(safe, '\n'); p; p = strchr(p + 1, '\n')) *p = ' ';

    size_t bytes = strlen(safe);
    if (bytes < capacity && lv_text_get_width(safe, (uint32_t)bytes, font, 0) <= width) {
        memcpy(out, safe, bytes + 1);
        return;
    }

    static const char ellipsis[] = "…";
    int room = width - lv_text_get_width(ellipsis, sizeof(ellipsis) - 1, font, 0);
    if (room < 0 || capacity < sizeof(ellipsis)) return;

    const char *end = safe + bytes, *prefix = safe, *suffix = end;
    int prefix_width = 0;
    size_t prefix_bytes = (capacity - sizeof(ellipsis)) / 2;
    while (prefix < end) {
        uint32_t cp;
        const char *next = prefix + agent_utf8_next(prefix, &cp);
        size_t length = (size_t)(next - safe);
        int pixels = prefix_width + lv_text_get_width(prefix, (uint32_t)(next - prefix), font, 0);
        if (pixels > room / 2 || length > prefix_bytes) break;
        prefix_width = pixels;
        prefix = next;
    }

    size_t kept = (size_t)(prefix - safe);
    int suffix_width = 0;
    while (suffix > prefix) {
        const char *previous = suffix - 1;
        while (((unsigned char)*previous & 0xc0) == 0x80) --previous;
        size_t length = (size_t)(end - previous);
        suffix_width += lv_text_get_width(previous, (uint32_t)(suffix - previous), font, 0);
        if (suffix_width + prefix_width > room || kept + length + sizeof(ellipsis) > capacity) break;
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

static void set_session_name(lv_obj_t *obj, name_cache_t *cache, const agent_session_t *session, int width)
{
    const char *name = agent_session_label(session);
    if (cache->width == width && !strcmp(name, cache->source)) return;
    cache->width = width;
    strcpy(cache->source, name);
    char visible_name[AGENT_SESSION_LABEL_CAPACITY];
    agent_ui_fit_project_name(visible_name, sizeof(visible_name), name[0] ? name : "未知项目", width);
    set_text(obj, visible_name);
}

/* Use only the bridge's short opaque suffix for two identically named Claude terminals. */
static const char *session_suffix(const agent_ui_t *ui, const agent_session_t *session)
{
    const char *id = session->session_id;
    if (session->agent != AGENT_CLAUDE || strncmp(id, "claude-", 7) ||
        strlen(id) != 31 || strspn(id + 7, "0123456789abcdef") != 24) return "";
    for (size_t i = 0; i < ui->visible_count; ++i) {
        const agent_session_t *other = &ui->model->sessions[ui->visible_indices[i]];
        if (other != session && other->agent == AGENT_CLAUDE &&
            !strcmp(agent_session_label(session), agent_session_label(other)))
            return id + 27;
    }
    return "";
}

static void update_theme_cards(agent_ui_t *ui)
{
    set_text(ui->theme_name, theme_names[ui->theme]);
    for (int i = 0; i < AGENT_THEME_COUNT; ++i) {
        theme_card_t *card = &ui->theme_cards[i];
        const agent_theme_t *palette = agent_theme_palette((agent_theme_id_t)i, AGENT_CODEX);
        bool selected = ui->theme == (agent_theme_id_t)i;
        lv_obj_set_state(card->body, LV_STATE_CHECKED, selected);
        set_bg(card->body, selected ? agent_theme_mix(palette->brand, palette->panel, 26) : palette->panel);
        border(card->body, selected ? palette->brand : palette->edge);
        set_visible(card->selected_text, selected);
    }
}

static void apply_clock_metric_theme(clock_metric_t *metric, const agent_theme_t *theme, bool tokens)
{
    const uint32_t token_gold = 0xE7B548U;
    uint32_t accent = tokens ? token_gold : agent_theme_palette_state_color(theme, AGENT_DONE);
    set_bg(metric->body, agent_theme_mix(theme->stage, theme->ink, 170));
    border(metric->body, agent_theme_mix(theme->edge, theme->ink, 132));
    set_bg(metric->badge, agent_theme_mix(accent, theme->ink, 48));
    set_color(metric->title, theme->muted);
    set_color(metric->value, theme->text);
    agent_pixel_render_clock_metric(metric->pixels, tokens,
                                    agent_theme_mix(accent, theme->text, 202),
                                    agent_theme_mix(accent, theme->ink, 142));
    lv_obj_invalidate(metric->icon);
}

static void apply_clock_theme(agent_ui_t *ui)
{
    const agent_theme_t *theme = agent_theme_clock_palette(ui->theme);
    uint32_t hinge = agent_theme_mix(theme->edge, theme->panel, 145);
    uint32_t upper = agent_theme_mix(theme->panel, theme->text, 233);
    uint32_t lower = agent_theme_mix(theme->panel, theme->ink, 217);
    set_bg(ui->clock, theme->ink);
    set_color(ui->clock_date, theme->muted);
    apply_clock_metric_theme(&ui->clock_completed, theme, false);
    apply_clock_metric_theme(&ui->clock_tokens, theme, true);
    set_color(ui->clock_token_arrow, theme->muted);
    for (unsigned i = 0; i < 2; ++i) {
        clock_card_t *card = &ui->clock_cards[i];
        set_bg(ui->clock_colon[i], hinge);
        set_bg(card->shadow, agent_theme_mix(theme->ink, 0, 104));
        set_bg(card->case_body, agent_theme_mix(theme->ink, 0, 172));
        card->face_color[CLOCK_TOP] = upper;
        card->face_color[CLOCK_BOTTOM] = lower;
        card->fold_shadow = theme->ink;
        card->edge_color = agent_theme_mix(hinge, theme->text, 195);
        for (unsigned half = 0; half < CLOCK_HALF_COUNT; ++half) {
            card->digit_color[half] = half == CLOCK_TOP ? theme->text : agent_theme_mix(theme->text, theme->muted, 227);
            set_bg(card->hinges[half], hinge);
            set_bg(card->base[half], card->face_color[half]);
            set_color(card->base_digits[half], card->digit_color[half]);
        }
    }
    ui->clock_sprite_frame = UINT64_MAX;
}

static void apply_history_theme(token_history_view_t *view, const agent_theme_t *theme)
{
    uint32_t edge = agent_theme_mix(theme->edge, theme->panel, 122);
    uint32_t pressed = agent_theme_mix(theme->brand, theme->panel, 46);
    uint32_t plot_grid = agent_theme_mix(theme->edge, theme->panel, 102);
    if (view->theme != theme) view->picker_dirty = true;
    view->theme = theme;
    set_bg(view->view, theme->background);
    set_color(view->title, theme->text);
    set_color(view->back_arrow, agent_theme_mix(theme->brand, theme->text, 168));
    ui_button_t *buttons[] = {&view->back, &view->periods[0], &view->periods[1]};
    for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
        set_bg(buttons[i]->body, theme->panel);
        border(buttons[i]->body, theme->edge);
        set_style_color(buttons[i]->body, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
        set_color(buttons[i]->text, theme->text);
    }
    for (unsigned i = 0; i < HISTORY_PERIOD_COUNT; ++i) {
        lv_obj_t *button = view->periods[i].body;
        uint32_t selected_bg = agent_theme_mix(theme->brand, theme->panel, 63);
        set_style_color(button, LV_STYLE_BG_COLOR, selected_bg, LV_STATE_CHECKED);
        set_style_color(button, LV_STYLE_BORDER_COLOR, theme->brand, LV_STATE_CHECKED);
    }
    set_bg(view->summary, theme->panel);
    border(view->summary, edge);
    set_bg(view->selector, theme->panel);
    set_style_color(view->selector, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(view->model_name, theme->text);
    set_color(view->selector_arrow, theme->text);
    set_bg(view->selector_rule, edge);
    set_bg(view->model_list, theme->background);
    border(view->model_list, theme->edge);
    set_style_color(view->model_list, LV_STYLE_BG_COLOR, theme->muted, LV_PART_SCROLLBAR);
    set_color(view->total_title, theme->muted);
    set_color(view->extra_title, theme->muted);
    set_color(view->total_value, theme->text);
    set_color(view->extra_value, theme->text);
    set_bg(view->day_reset.body, agent_theme_mix(theme->brand, theme->panel, 35));
    border(view->day_reset.body, theme->edge);
    set_style_color(view->day_reset.body, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(view->day_reset.text, theme->text);
    set_bg(view->chart, theme->panel);
    border(view->chart, edge);
    set_color(view->chart_title, theme->text);
    set_color(view->empty, theme->muted);
    for (unsigned i = 0; i < 2; ++i) {
        set_color(view->day_names[i], theme->muted);
        set_color(view->day_values[i], theme->text);
    }
    for (unsigned i = 0; i < 2; ++i) {
        set_bg(view->legend_buttons[i], agent_theme_mix(theme->background, theme->panel, 96));
        border(view->legend_buttons[i], edge);
        set_style_color(view->legend_buttons[i], LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
        set_color(view->legend_names[i], theme->text);
    }
    set_bg(view->share, plot_grid);
    for (unsigned i = 0; i < 3; ++i) {
        set_bg(view->grid[i], i == 2 ? edge : plot_grid);
        set_color(view->scale[i], theme->muted);
    }
    for (unsigned i = 0; i < HISTORY_TICK_COUNT; ++i) set_color(view->dates[i], theme->muted);
    lv_obj_invalidate(view->bars);
}

static void apply_radar_theme(radar_view_t *view, const agent_theme_t *theme)
{
    view->theme = theme;
    set_bg(view->view, theme->background);
    set_bg(view->plot, theme->ink);
    border(view->plot, theme->edge);
    set_bg(view->summary, theme->panel);
    border(view->summary, theme->edge);
    set_color(view->title, theme->text);
    set_color(view->target_count, theme->text);
    set_color(view->target_position, theme->muted);
    set_color(view->seat_status, theme->text);
    set_color(view->hint, theme->muted);
    for (size_t i = 0; i < 3; ++i) set_color(view->scale[i], theme->muted);
    set_style_color(view->toggle.body, LV_STYLE_BORDER_COLOR, theme->brand, LV_STATE_CHECKED);
    set_style_color(view->toggle.body, LV_STYLE_BG_COLOR,
                    agent_theme_mix(theme->brand, theme->panel, 70), LV_STATE_CHECKED);
}

static void apply_sound_theme(sound_view_t *view, const agent_theme_t *theme);

static void apply_theme(agent_ui_t *ui, const agent_theme_t *theme)
{
    uint32_t accent = agent_theme_mix(theme->brand, theme->text, 168);
    uint32_t edge = agent_theme_mix(theme->edge, theme->panel, 122);
    uint32_t pressed = agent_theme_mix(theme->brand, theme->panel, 46);
    uint32_t grid = agent_theme_mix(theme->grid, theme->stage, 156);
    set_bg(ui->root, theme->background);
    set_color(ui->idle_label, theme->muted);
    for (size_t i = 0; i < IDLE_CHOICE_COUNT; ++i) {
        ui_button_t *button = &ui->idle_buttons[i];
        set_bg(button->body, theme->panel);
        border(button->body, edge);
        set_style_color(button->body, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
        set_style_color(button->body, LV_STYLE_BORDER_COLOR, theme->brand, LV_STATE_CHECKED);
        set_style_color(button->body, LV_STYLE_BG_COLOR,
                        agent_theme_mix(theme->brand, theme->panel, 70), LV_STATE_CHECKED);
        set_color(button->text, theme->text);
    }
    set_bg(ui->settings_button, theme->panel);
    border(ui->settings_button, theme->edge);
    set_style_color(ui->settings_button, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(ui->settings_icon, accent);
    set_bg(ui->hero, theme->panel);
    border(ui->hero, edge);
    set_bg(ui->stage, theme->stage);
    for (unsigned i = 0; i < STAGE_GRID_COLUMNS + STAGE_GRID_ROWS; ++i) set_bg(ui->stage_grid[i], grid);
    set_bg(ui->stage_floor, theme->grid);
    set_style_color(ui->stage, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(ui->context, theme->text);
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
    set_bg(ui->recent_panel, theme->panel);
    border(ui->recent_panel, edge);
    set_style_color(ui->recent_panel, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(ui->recent_heading, theme->text);
    set_color(ui->recent_arrow, accent);
    set_bg(ui->shortcut_panel, agent_theme_mix(theme->brand, theme->panel, 24));
    border(ui->shortcut_panel, agent_theme_mix(theme->brand, theme->panel, 134));
    set_style_color(ui->shortcut_panel, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(ui->shortcut_caption, accent);
    set_color(ui->shortcut_title, theme->text);
    set_color(ui->shortcut_value, theme->muted);
    set_color(ui->shortcut_arrow, accent);
    for (size_t i = 0; i < 2; ++i) {
        set_color(ui->recent_tools[i], accent);
        set_color(ui->recent_previews[i], theme->muted);
    }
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
    set_bg(ui->overlay, theme->background);
    set_color(ui->dialog_title, theme->text);
    set_bg(ui->modal_close, theme->panel);
    border(ui->modal_close, edge);
    set_style_color(ui->modal_close, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(ui->modal_close_text, accent);
    set_color(ui->modal_context, theme->muted);
    set_bg(ui->modal_scroll, theme->panel);
    border(ui->modal_scroll, edge);
    set_style_color(ui->modal_scroll, LV_STYLE_BG_COLOR, theme->muted, LV_PART_SCROLLBAR);
    set_color(ui->modal_count, theme->muted);
    ui_button_t *tabs[] = {&ui->call_tab, &ui->tools_tab, &ui->files_tab};
    for (size_t i = 0; i < sizeof(tabs) / sizeof(tabs[0]); ++i) {
        lv_obj_t *body = tabs[i]->body;
        set_bg(body, theme->background);
        border(body, edge);
        set_color(tabs[i]->text, theme->text);
        set_style_color(body, LV_STYLE_BG_COLOR, agent_theme_mix(theme->brand, theme->panel, 54), LV_STATE_CHECKED);
        set_style_color(body, LV_STYLE_BORDER_COLOR, theme->brand, LV_STATE_CHECKED);
        set_style_color(body, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    }
    set_bg(ui->usage_entry, agent_theme_mix(theme->brand, theme->panel, 28));
    set_color(ui->usage_label, accent);
    set_color(ui->usage_arrow, accent);
    set_style_color(ui->usage_entry, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_bg(ui->team_badge, agent_theme_mix(theme->brand, theme->panel, 52));
    set_color(ui->team_text, theme->text);
    ui_button_t *buttons[] = {&ui->radar.back, &ui->radar.toggle, &ui->radar.calibrate, &ui->radar.reset};
    for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
        set_bg(buttons[i]->body, theme->panel);
        border(buttons[i]->body, theme->edge);
        set_style_color(buttons[i]->body, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
        set_color(buttons[i]->text, theme->text);
    }
    for (size_t i = 0; i < DETAIL_ROW_COUNT; ++i) {
        set_color(ui->rows[i].name, accent);
        set_color(ui->rows[i].arrow, accent);
        set_color(ui->rows[i].summary, theme->muted);
        set_style_color(ui->rows[i].heading, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
        set_color(ui->rows[i].preview, theme->text);
    }
    ui->recent_current = ui->modal_detail_current = false;
    set_bg(ui->settings, theme->background);
    set_color(ui->settings_title, theme->text);
    set_bg(ui->settings_mark, accent);
    set_bg(ui->idle_divider, edge);
    set_color(ui->theme_name, theme->muted);
    set_color(ui->radar_connection, theme->muted);
    set_bg(ui->settings_back, theme->panel);
    border(ui->settings_back, theme->edge);
    set_style_color(ui->settings_back, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    set_color(ui->settings_back_text, theme->text);
    set_color(ui->settings_back_arrow, accent);
    set_bg(ui->hub_entry.body, theme->panel);
    border(ui->hub_entry.body, theme->edge);
    set_color(ui->hub_entry.text, theme->text);
    set_style_color(ui->hub_entry.body, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
    static const uint32_t colors[] = {0x55CFBD, 0x8B9CFF, 0xFDA861};
    for (int i = 0; i < SETTING_COUNT; ++i) {
        ui_button_t *tile = &ui->settings_tiles[i];
        bool shortcut = i < SETTING_THEME;
        uint32_t tint = shortcut ? colors[i] : theme->brand;
        set_bg(tile->body, shortcut ? agent_theme_mix(tint, theme->panel, 23) : theme->panel);
        border(tile->body, shortcut ? agent_theme_mix(tint, theme->panel, 83) : theme->edge);
        set_style_color(tile->body, LV_STYLE_BG_COLOR, agent_theme_mix(tint, theme->panel, 63), LV_STATE_PRESSED);
        set_color(tile->text, theme->text);
    }
    apply_history_theme(&ui->token_history, theme);
    apply_sound_theme(&ui->sound, theme);
    apply_radar_theme(&ui->radar, theme);
    apply_interaction_theme(ui);
    apply_clock_theme(ui);
    update_theme_cards(ui);
}

static size_t last_session_page(const agent_ui_t *ui)
{
    return ui->visible_count ? (ui->visible_count - 1) / AGENT_SESSION_COUNT : 0;
}

static void on_card(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    ui->clock_idle_counting = false;
    for (size_t i = 0; i < AGENT_SESSION_COUNT; ++i) {
        if (lv_event_get_target(event) == ui->cards[i].body) {
            const agent_session_t *session = agent_ui_session_on_page(ui, i);
            if (session && session != &ui->model->sessions[ui->model->selected] &&
                (!agent_ui_hides_offline(ui) || session->connected)) {
                ui->model->selected = (size_t)(session - ui->model->sessions);
                update_dashboard(ui, ui->now_ms, ui->playing);
            }
            return;
        }
    }
}

static void step_session_page(agent_ui_t *ui, bool forward)
{
    ui->clock_idle_counting = false;
    size_t previous = ui->session_page;
    if (forward && ui->session_page < last_session_page(ui)) ++ui->session_page;
    if (!forward && ui->session_page) --ui->session_page;
    if (ui->session_page != previous) update_dashboard(ui, ui->now_ms, ui->playing);
}

static void on_page(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    step_session_page(ui, lv_event_get_target(event) == ui->page_next);
}

static void step_selected_session(agent_ui_t *ui, bool forward)
{
    if (ui->visible_count < 2) return;
    for (size_t i = 0; i < ui->visible_count; ++i) {
        if (ui->visible_indices[i] != ui->model->selected) continue;
        size_t next = (i + (forward ? 1 : ui->visible_count - 1)) % ui->visible_count;
        ui->model->selected = ui->visible_indices[next];
        ui->session_page = next / AGENT_SESSION_COUNT;
        ui->clock_idle_counting = false;
        update_dashboard(ui, ui->now_ms, ui->playing);
        return;
    }
}

/* Recognize the gesture on press, before a child can emit a tap on release. */
static void on_card_swipe(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    lv_indev_t *indev = lv_event_get_indev(event);
    if (!indev) return;
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) {
        ui->card_press = point;
        return;
    }
    int32_t dx = point.x - ui->card_press.x;
    int32_t dy = point.y - ui->card_press.y;
    if (LV_ABS(dx) < SESSION_SWIPE_DISTANCE && LV_ABS(dy) < SESSION_SWIPE_DISTANCE) return;
    lv_indev_wait_release(indev);
    if (LV_ABS(dx) <= LV_ABS(dy)) return;
    if (lv_event_get_current_target(event) == ui->hero) step_selected_session(ui, dx < 0);
    else step_session_page(ui, dx < 0);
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
    ui->clock_idle_counting = false;
    update_filter_switch(ui);
    ui->session_page = 0;
    update_dashboard(ui, ui->now_ms, ui->playing);
}

static const agent_interaction_t *session_interaction(const agent_ui_t *ui, const agent_session_t *session);

static agent_state_t dashboard_state(const agent_ui_t *ui, const agent_session_t *session)
{
    /* Status and signed requests run in separate CLI hooks. Either can arrive first. */
    return session_interaction(ui, session) ? AGENT_WAITING : session->state;
}

static session_jump_t session_jump(const agent_ui_t *ui, const agent_session_t *session)
{
    if (!session->connected) return JUMP_COUNT;
    if (dashboard_state(ui, session) == AGENT_WAITING) return JUMP_WAITING;
    if (session->state == AGENT_ERROR) return JUMP_ERROR;
    return agent_session_running(session) ? JUMP_RUNNING : JUMP_COUNT;
}

static void on_jump(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    ui->clock_idle_counting = false;
    size_t first = 0;
    for (size_t i = 0; i < ui->visible_count; ++i)
        if (ui->visible_indices[i] == ui->model->selected) first = i + 1;
    for (size_t i = 0; i < ui->visible_count; ++i) {
        size_t pos = (first + i) % ui->visible_count;
        size_t index = ui->visible_indices[pos];
        if (index >= agent_model_session_count(ui->model)) continue;
        session_jump_t jump = session_jump(ui, &ui->model->sessions[index]);
        if (jump == JUMP_COUNT || ui->jumps[jump].body != lv_event_get_target(event)) continue;
        ui->model->selected = index;
        ui->session_page = pos / AGENT_SESSION_COUNT;
        update_dashboard(ui, ui->now_ms, ui->playing);
        return;
    }
}

static void on_idle_choice(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    for (size_t i = 0; i < IDLE_CHOICE_COUNT; ++i)
        if (ui->idle_buttons[i].body == lv_event_get_target(event))
            agent_ui_set_idle_seconds(ui, idle_choices[i].seconds);
}

static int current_minute(const agent_ui_t *ui)
{
    return ui->clock_time_known ? (int)ui->clock_minute : -1;
}

static const agent_interaction_t *view_request(void *owner, const agent_session_t *s)
{
    return session_interaction(owner, s);
}

static void leave_view(void *owner, size_t selected)
{
    agent_ui_t *ui = owner;
    if (selected < agent_model_session_count(ui->model)) {
        ui->model->selected = selected;
        ui->show_initial_selection = true;
    }
    ui->clock_idle_counting = false;
    ui->last_frame = UINT64_MAX;
    set_visible(ui->root, true);
    update_dashboard(ui, ui->now_ms, ui->playing);
}

static void open_view(agent_ui_t *ui, desk_page_t page)
{
    if (page == DESK_AWAY && ui->sound.settings.quiet_away && ui->sound.callback)
        ui->sound.callback(ui->sound.context, (desk_sound_command_t){0});
    ui->clock_idle_counting = false;
    set_visible(ui->robot, false);
    set_visible(ui->root, false);
    set_visible(ui->settings, false);
    desk_views_open(ui->views, page, ui->now_ms, current_minute(ui), agent_ui_hides_offline(ui));
    desk_views_update(ui->views, ui->now_ms, current_minute(ui), lv_label_get_text(ui->clock_date), ui->theme);
}

static void on_open(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    const agent_session_t *s = &ui->model->sessions[ui->model->selected];
    if (s->connected && s->worker_count) open_view(ui, DESK_TEAM);
    else agent_ui_details(ui, true);
}

void agent_ui_open_street(agent_ui_t *ui) { open_view(ui, DESK_CITY); }
static void show_clock(agent_ui_t *ui, clock_mode_t mode);
void agent_ui_set_hub_callback(agent_ui_t *ui, desk_hub_callback_t callback, void *context)
{
    if (ui) desk_views_set_hub_callback(ui->views, callback, context);
}

void agent_ui_open_hub(agent_ui_t *ui)
{
    if (agent_ui_clock_visible(ui)) show_clock(ui, CLOCK_HIDDEN);
    open_view(ui, DESK_HUB);
}
static void on_hub(lv_event_t *event) { agent_ui_open_hub(lv_event_get_user_data(event)); }
static void on_city(lv_event_t *event) { agent_ui_open_street(lv_event_get_user_data(event)); }

static void on_away(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    ui->radar.auto_entered = false;
    open_view(ui, desk_views_has_review(ui->views) ? DESK_REVIEW : DESK_AWAY);
}
static void on_history_open(lv_event_t *event);

static void on_recent_open(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    if (ui->daily_panel) on_history_open(event);
    else {
        ui->detail_mode = DETAIL_HISTORY;
        agent_ui_details(ui, true);
    }
}

static void on_shortcut_open(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    if (ui->shortcut == SHORTCUT_CLOCK) {
        agent_ui_enter_clock(ui);
        return;
    }
    if (ui->shortcut == SHORTCUT_TODAY) {
        on_history_open(event);
        return;
    }
    if (ui->shortcut != SHORTCUT_FILES || !ui->model->sessions[ui->model->selected].changed_count) return;
    ui->detail_mode = DETAIL_FILES;
    agent_ui_details(ui, true);
}

static void switch_detail(agent_ui_t *ui, detail_mode_t mode, uint32_t number)
{
    if (mode == ui->detail_mode && number == ui->detail_number) return;
    ui->detail_mode = mode;
    ui->detail_number = number;
    ui->modal_detail_current = false;
    lv_obj_scroll_to_y(ui->modal_scroll, 0, LV_ANIM_OFF);
    update_details(ui, &ui->model->sessions[ui->model->selected]);
}

static void on_detail_tab(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    lv_obj_t *target = lv_event_get_target(event);
    switch_detail(ui, target == ui->files_tab.body ? DETAIL_FILES :
                      target == ui->tools_tab.body ? DETAIL_HISTORY : DETAIL_CALL, 0);
}

static void on_tool_row(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    if (ui->detail_mode != DETAIL_HISTORY) return;
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) {
        /* New calls may move the row before the finger lifts. */
        ui->pressed_tool_number = 0;
        for (size_t i = 0; i <= ui->displayed_previous_count; ++i) {
            if (lv_event_get_target(event) != ui->rows[i].heading) continue;
            ui->pressed_tool_number = ui->displayed_tool_count - (uint32_t)i;
            break;
        }
        return;
    }
    uint32_t number = ui->pressed_tool_number;
    ui->pressed_tool_number = 0;
    if (number && number <= ui->displayed_tool_count &&
        ui->displayed_tool_count - number <= ui->displayed_previous_count)
        switch_detail(ui, DETAIL_CALL, number);
}

static void on_context(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    open_view(ui, DESK_CONTEXT);
}

static void on_close(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    agent_ui_details(ui, false);
    update_dashboard(ui, ui->now_ms, ui->playing);
}
static void on_settings_open(lv_event_t *event) { agent_ui_settings(lv_event_get_user_data(event), true); }
static void on_settings_back(lv_event_t *event) { agent_ui_settings_back(lv_event_get_user_data(event)); }
static void on_clock_open(lv_event_t *event) { agent_ui_enter_clock(lv_event_get_user_data(event)); }

static void on_theme(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    for (int i = 0; i < AGENT_THEME_COUNT; ++i) {
        if (lv_event_get_target(event) == ui->theme_cards[i].body) {
            agent_ui_set_theme(ui, (agent_theme_id_t)i);
            return;
        }
    }
}

static void clickable(lv_obj_t *obj, lv_event_cb_t callback, agent_ui_t *ui)
{
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(obj, callback, LV_EVENT_CLICKED, ui);
    lv_obj_set_style_bg_color(obj, lv_color_hex(0x353535), LV_STATE_PRESSED);
}

static bool interaction_live(const agent_ui_t *ui, const agent_interaction_t *request)
{
    return !request->expires_ms || request->expires_ms > ui->now_ms;
}

static unsigned interaction_seconds(const agent_ui_t *ui, const agent_interaction_t *request)
{
    if (request->expires_ms <= ui->now_ms) return 0;
    return (unsigned)((request->expires_ms - ui->now_ms + 999) / 1000);
}

static const agent_interaction_t *find_interaction(const agent_ui_t *ui, const char *id)
{
    if (!id[0]) return NULL;
    for (size_t i = 0; i < ui->model->interaction_count; ++i)
        if (!strcmp(ui->model->interactions[i].id, id) && interaction_live(ui, &ui->model->interactions[i]))
            return &ui->model->interactions[i];
    return NULL;
}

static const agent_interaction_t *session_interaction(const agent_ui_t *ui, const agent_session_t *session)
{
    if (!ui->interaction.callback || session->agent != AGENT_CLAUDE || !session->connected) return NULL;
    for (size_t i = 0; i < ui->model->interaction_count; ++i) {
        const agent_interaction_t *request = &ui->model->interactions[i];
        if (interaction_live(ui, request) && !strcmp(request->session_id, session->session_id)) return request;
    }
    return NULL;
}

static void fit_interaction_session(char *out, size_t capacity, const agent_ui_t *ui,
                                    const agent_interaction_t *request, int width)
{
    for (size_t i = 0; i < agent_model_session_count(ui->model); ++i) {
        const agent_session_t *session = &ui->model->sessions[i];
        if (session->agent != AGENT_CLAUDE || strcmp(session->session_id, request->session_id)) continue;
        const char *suffix = session_suffix(ui, session);
        const char *name = session->session_name[0] ? session->session_name : request->project;
        if (suffix[0]) {
            char fitted[AGENT_SESSION_LABEL_CAPACITY];
            agent_ui_fit_project_name(fitted, sizeof(fitted) - 8, name, width - 60);
            snprintf(out, capacity, "%s  %s", fitted, suffix);
        } else agent_ui_fit_project_name(out, capacity, name, width);
        return;
    }
    agent_ui_fit_project_name(out, capacity, request->project, width);
}

static void interaction_button_enabled(lv_obj_t *button, bool enabled)
{
    if (enabled) lv_obj_remove_state(button, LV_STATE_DISABLED);
    else lv_obj_add_state(button, LV_STATE_DISABLED);
}

static void apply_interaction_theme(agent_ui_t *ui)
{
    interaction_view_t *view = &ui->interaction;
    const agent_theme_t *theme = agent_theme_palette(ui->theme, AGENT_CLAUDE);
    const uint32_t accent = agent_theme_palette_state_color(theme, AGENT_WAITING);
    set_bg(view->screen, theme->background);
    set_bg(view->scroll, theme->stage);
    border(view->scroll, theme->edge);
    set_style_color(view->scroll, LV_STYLE_BG_COLOR, theme->muted, LV_PART_SCROLLBAR);
    set_color(view->title, theme->text);
    set_color(view->project, theme->muted);
    set_color(view->progress, theme->muted);
    set_color(view->status, agent_theme_mix(accent, theme->text, 160));
    set_color(view->text, theme->text);

    ui_button_t *buttons[] = {&view->entry, &view->back, &view->handoff, &view->secondary, &view->primary};
    for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
        ui_button_t *button = buttons[i];
        bool highlighted = button == &view->entry || button == &view->primary;
        set_bg(button->body, highlighted ? agent_theme_mix(accent, theme->panel, 45) : theme->panel);
        border(button->body, highlighted ? accent : theme->edge);
        set_color(button->text, theme->text);
        set_style_color(button->body, LV_STYLE_BG_COLOR, agent_theme_mix(accent, theme->panel, 85), LV_STATE_PRESSED);
    }
    for (size_t i = 0; i < AGENT_INTERACTION_LIMIT; ++i) {
        interaction_row_t *row = &view->rows[i];
        set_bg(row->body, theme->panel);
        border(row->body, theme->edge);
        set_style_color(row->body, LV_STYLE_BG_COLOR, agent_theme_mix(accent, theme->panel, 64), LV_STATE_CHECKED);
        set_style_color(row->body, LV_STYLE_BORDER_COLOR, accent, LV_STATE_CHECKED);
        set_style_color(row->body, LV_STYLE_BG_COLOR, agent_theme_mix(accent, theme->panel, 85), LV_STATE_PRESSED);
        set_color(row->label, theme->text);
        set_color(row->description, theme->muted);
    }
}

static bool interaction_text_supported(const char *text)
{
    while (*text) {
        uint32_t cp;
        text += agent_utf8_next(text, &cp);
        if (cp != '\n' && cp != '\r' && cp != '\t' && !glyph_exists(session_title_font(), cp)) return false;
    }
    return true;
}

static bool interaction_content_supported(const agent_interaction_t *request)
{
    if (!request->is_question)
        return request->detail[0] && interaction_text_supported(request->detail) && request->tool[0] &&
               !strpbrk(request->tool, "\n\r\t") && strlen(request->tool) < 48 &&
               lv_text_get_width(request->tool, (uint32_t)strlen(request->tool), &agent_font_16, 0) <= 164 &&
               interaction_text_supported(request->tool);
    for (size_t i = 0; i < request->question_count; ++i) {
        const agent_interaction_question_t *question = &request->questions[i];
        if (!interaction_text_supported(question->text)) return false;
        for (size_t j = 0; j < question->option_count; ++j) {
            const agent_interaction_option_t *option = &question->options[j];
            if (!interaction_text_supported(option->label) || !interaction_text_supported(option->description)) return false;
        }
    }
    return request->question_count > 0;
}

static char *interaction_submission_slot(interaction_view_t *view)
{
    char *empty = NULL;
    for (size_t i = 0; i < AGENT_INTERACTION_LIMIT; ++i) {
        char *id = view->submitted[i];
        if (!strcmp(id, view->active_id)) return id;
        if (!id[0] && !empty) empty = id;
    }
    return empty;
}

static void update_interaction_controls(agent_ui_t *ui, const agent_interaction_t *request)
{
    interaction_view_t *view = &ui->interaction;
    const char *submitted = interaction_submission_slot(view);
    bool available = request && submitted && !submitted[0] && view->callback;
    bool can_act = available && view->content_supported;
    const char *status = "";
    if (!request) status = "请求已结束";
    else if (!available) status = "提交中";
    else if (view->send_failed) status = "发送失败";
    else if (!view->content_supported) status = "请回到电脑";
    set_text(view->status, status);
    unsigned seconds = request ? interaction_seconds(ui, request) : 0;
    set_visible(view->timer, seconds && available);
    if (seconds && available) {
        char remaining[32];
        snprintf(remaining, sizeof(remaining), "剩余 %u 秒", seconds);
        set_text(view->timer, remaining);
        const agent_theme_t *theme = agent_theme_palette(ui->theme, AGENT_CLAUDE);
        set_color(view->timer, agent_theme_palette_state_color(theme, seconds <= 5 ? AGENT_ERROR : AGENT_WAITING));
    }
    interaction_button_enabled(view->handoff.body, available);
    if (!request || !request->is_question) {
        interaction_button_enabled(view->secondary.body, can_act);
        interaction_button_enabled(view->primary.body, can_act);
    } else {
        bool answered = view->masks[view->question] != 0;
        interaction_button_enabled(view->secondary.body, can_act && view->question > 0);
        interaction_button_enabled(view->primary.body, can_act && answered);
    }
    for (size_t i = 0; i < AGENT_INTERACTION_LIMIT; ++i)
        interaction_button_enabled(view->rows[i].body, can_act);
}

static void render_interaction_form(agent_ui_t *ui, const agent_interaction_t *request)
{
    interaction_view_t *view = &ui->interaction;
    const agent_interaction_question_t *question = request->is_question ? &request->questions[view->question] : NULL;
    char project[AGENT_SESSION_LABEL_CAPACITY];
    char progress[48] = "";
    char text[sizeof(request->detail)];
    fit_interaction_session(project, sizeof(project), ui, request, 278);
    set_text(view->project, project);
    if (question) {
        snprintf(progress, sizeof(progress), "%u/%u  %s", (unsigned)view->question + 1,
                 (unsigned)request->question_count, question->multi_select ? "可多选" : "单选");
        agent_ui_display_text(text, sizeof(text), question->text, session_title_font());
    } else {
        agent_ui_display_text(text, sizeof(text), request->detail, session_title_font());
        agent_ui_fit_text(progress, sizeof(progress), request->tool, 164, &agent_font_16);
    }
    set_text(view->title, question ? "回答问题" : "工具审批");
    set_text(view->progress, progress);
    set_text(view->text, text);
    set_text(view->secondary.text, question ? "上一题" : "拒绝");
    set_text(view->primary.text, !question ? "允许一次" :
             view->question + 1 == request->question_count ? "提交" : "下一题");
    set_visible(view->scroll, true);
    lv_obj_set_pos(view->scroll, 14, 65);
    lv_obj_set_height(view->scroll, 138);
    set_visible(view->project, true);
    set_visible(view->progress, true);
    set_visible(view->status, true);
    set_visible(view->text, true);
    set_visible(view->handoff.body, true);
    set_visible(view->secondary.body, true);
    set_visible(view->primary.body, true);
    for (size_t i = 0; i < AGENT_INTERACTION_LIMIT; ++i) {
        interaction_row_t *row = &view->rows[i];
        row->id[0] = '\0';
        lv_obj_remove_state(row->body, LV_STATE_CHECKED);
        bool visible = question && i < question->option_count;
        set_visible(row->body, visible);
        if (!visible) continue;
        const agent_interaction_option_t *option = &question->options[i];
        agent_ui_display_text(text, sizeof(text), option->label, session_title_font());
        set_text(row->label, text);
        agent_ui_display_text(text, sizeof(text), option->description, session_title_font());
        set_text(row->description, text);
        set_color(row->description, agent_theme_palette(ui->theme, AGENT_CLAUDE)->muted);
        set_visible(row->description, text[0] != '\0');
        if (view->masks[view->question] & (1u << i)) lv_obj_add_state(row->body, LV_STATE_CHECKED);
    }
    lv_obj_scroll_to_y(view->scroll, 0, LV_ANIM_OFF);
    update_interaction_controls(ui, request);
}

static void update_interaction_list(agent_ui_t *ui)
{
    interaction_view_t *view = &ui->interaction;
    if (lv_obj_is_scrolling(view->scroll)) return;
    for (size_t i = 0; i < AGENT_INTERACTION_LIMIT; ++i)
        if (lv_obj_has_state(view->rows[i].body, LV_STATE_PRESSED)) return;

    for (size_t i = 0; i < AGENT_INTERACTION_LIMIT; ++i) {
        interaction_row_t *row = &view->rows[i];
        bool visible = i < ui->model->interaction_count;
        set_visible(row->body, visible);
        if (!visible) {
            row->id[0] = '\0';
            continue;
        }
        const agent_interaction_t *request = &ui->model->interactions[i];
        if (!interaction_live(ui, request)) {
            set_visible(row->body, false);
            row->id[0] = '\0';
            continue;
        }
        unsigned seconds = interaction_seconds(ui, request);
        if (!strcmp(row->id, request->id) && seconds == row->seconds) continue;
        strcpy(row->id, request->id);
        row->seconds = seconds;
        char name[AGENT_SESSION_LABEL_CAPACITY];
        char summary[sizeof(request->questions[0].text) + 60];
        char timer[24] = "";
        if (seconds) snprintf(timer, sizeof(timer), "%u 秒  ·  ", seconds);
        char detail[384];
        fit_interaction_session(name, sizeof(name), ui, request, 410);
        snprintf(summary, sizeof(summary), "%s%s  ·  %s", timer, request->is_question ? "回答问题" : "工具审批",
                 request->is_question ? request->questions[0].text : request->tool);
        agent_ui_fit_text(detail, sizeof(detail), summary, 410, session_title_font());
        set_text(row->label, name);
        set_text(row->description, detail);
        const agent_theme_t *theme = agent_theme_palette(ui->theme, AGENT_CLAUDE);
        set_color(row->description, seconds && seconds <= 5 ?
                  agent_theme_palette_state_color(theme, AGENT_ERROR) : theme->muted);
        set_visible(row->description, true);
        lv_obj_remove_state(row->body, LV_STATE_CHECKED);
        interaction_button_enabled(row->body, true);
    }
}

static void show_interaction_list(agent_ui_t *ui)
{
    interaction_view_t *view = &ui->interaction;
    view->active_id[0] = '\0';
    set_visible(view->screen, true);
    set_text(view->title, "待处理");
    set_visible(view->timer, false);
    set_visible(view->project, false);
    set_visible(view->progress, false);
    set_visible(view->status, false);
    set_visible(view->text, false);
    lv_label_set_text_static(view->text, "");
    set_visible(view->handoff.body, false);
    set_visible(view->secondary.body, false);
    set_visible(view->primary.body, false);
    lv_obj_set_pos(view->scroll, 14, 55);
    lv_obj_set_height(view->scroll, 203);
    lv_obj_scroll_to_y(view->scroll, 0, LV_ANIM_OFF);
    update_interaction_list(ui);
}

static void open_interaction(agent_ui_t *ui, const agent_interaction_t *request, bool from_list)
{
    interaction_view_t *view = &ui->interaction;
    if (!request) return;
    strcpy(view->active_id, request->id);
    view->from_list = from_list;
    view->question = 0;
    view->content_supported = interaction_content_supported(request);
    view->send_failed = false;
    memset(view->masks, 0, sizeof(view->masks));
    set_visible(view->screen, true);
    render_interaction_form(ui, request);
}

static void close_interactions(interaction_view_t *view)
{
    view->active_id[0] = '\0';
    set_visible(view->screen, false);
    /* The request model owns the contents. Do not keep a second copy in
     * invisible LVGL labels while the user visits the history or the clock. */
    lv_label_set_text_static(view->text, "");
    for (size_t i = 0; i < AGENT_INTERACTION_LIMIT; ++i) {
        interaction_row_t *row = &view->rows[i];
        row->id[0] = '\0';
        lv_label_set_text_static(row->label, "");
        lv_label_set_text_static(row->description, "");
    }
}

static void update_interactions(agent_ui_t *ui)
{
    interaction_view_t *view = &ui->interaction;
    size_t count = 0;
    const char *single = "";
    for (size_t i = 0; view->callback && i < ui->model->interaction_count; ++i) {
        const agent_interaction_t *request = &ui->model->interactions[i];
        if (!interaction_live(ui, request)) continue;
        single = request->id;
        ++count;
    }
    set_visible(view->entry.body, count > 0);
    set_visible(ui->sessions, count == 0);
    if (count && !lv_obj_has_state(view->entry.body, LV_STATE_PRESSED)) {
        if (count == 1) strcpy(view->entry_id, single);
        else view->entry_id[0] = '\0';
        char text[24];
        snprintf(text, sizeof(text), "待处理 %u", (unsigned)count);
        set_text(view->entry.text, text);
    }
    for (size_t i = 0; i < AGENT_INTERACTION_LIMIT; ++i)
        if (view->submitted[i][0] && !find_interaction(ui, view->submitted[i])) view->submitted[i][0] = '\0';
    if (lv_obj_has_flag(view->screen, LV_OBJ_FLAG_HIDDEN)) return;
    if (!view->callback || (!count && !view->active_id[0])) {
        close_interactions(view);
    } else if (view->active_id[0]) {
        update_interaction_controls(ui, find_interaction(ui, view->active_id));
    } else {
        update_interaction_list(ui);
    }
}

static void on_interaction_entry(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    if (!ui->interaction.callback || !ui->model->interaction_count) return;
    if (ui->interaction.entry_id[0])
        open_interaction(ui, find_interaction(ui, ui->interaction.entry_id), false);
    else
        show_interaction_list(ui);
}

static void on_action_open(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    const char *id = ui->interaction.shortcut_id;
    if (!id[0]) {
        agent_ui_details(ui, true);
        return;
    }
    const agent_session_t *session = &ui->model->sessions[ui->model->selected];
    const agent_interaction_t *request = find_interaction(ui, id);
    if (request && ui->interaction.callback && !strcmp(request->session_id, session->session_id))
        open_interaction(ui, request, ui->model->interaction_count > 1);
}

static void on_interaction_back(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    interaction_view_t *view = &ui->interaction;
    if (view->active_id[0] && view->from_list && ui->model->interaction_count) {
        show_interaction_list(ui);
    } else {
        close_interactions(view);
        update_dashboard(ui, ui->now_ms, ui->playing);
    }
}

static void on_interaction_row(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    interaction_view_t *view = &ui->interaction;
    lv_obj_t *target = lv_event_get_current_target(event);
    if (!view->callback || lv_obj_has_state(target, LV_STATE_DISABLED)) return;
    for (size_t i = 0; i < AGENT_INTERACTION_LIMIT; ++i) {
        interaction_row_t *row = &view->rows[i];
        if (target != row->body) continue;
        if (!view->active_id[0]) {
            open_interaction(ui, find_interaction(ui, row->id), true);
            return;
        }
        const agent_interaction_t *request = find_interaction(ui, view->active_id);
        if (!request || !request->is_question || i >= request->questions[view->question].option_count) return;
        uint8_t bit = (uint8_t)(1u << i);
        uint8_t *mask = &view->masks[view->question];
        if (request->questions[view->question].multi_select) *mask ^= bit;
        else *mask = bit;
        for (size_t j = 0; j < request->questions[view->question].option_count; ++j) {
            lv_obj_t *choice = view->rows[j].body;
            if (*mask & (1u << j)) lv_obj_add_state(choice, LV_STATE_CHECKED);
            else lv_obj_remove_state(choice, LV_STATE_CHECKED);
        }
        update_interaction_controls(ui, request);
        return;
    }
}

static void on_interaction_action(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    interaction_view_t *view = &ui->interaction;
    const agent_interaction_t *request = find_interaction(ui, view->active_id);
    lv_obj_t *target = lv_event_get_current_target(event);
    char *submitted = interaction_submission_slot(view);
    if (!request || !submitted || submitted[0] || !view->callback ||
        lv_obj_has_state(target, LV_STATE_DISABLED)) return;

    const char *action = "handoff";
    size_t count = 0;
    if (target != view->handoff.body) {
        if (!request->is_question) {
            action = target == view->primary.body ? "allow" : "deny";
        } else if (target == view->secondary.body || view->question + 1 < request->question_count) {
            if (target == view->secondary.body) --view->question;
            else ++view->question;
            render_interaction_form(ui, request);
            return;
        } else {
            action = "answer";
            count = request->question_count;
        }
    }
    view->send_failed = !view->callback(view->context, view->active_id, action, count ? view->masks : NULL, count);
    if (!view->send_failed) strcpy(submitted, view->active_id);
    update_interaction_controls(ui, find_interaction(ui, view->active_id));
}

static void create_button(agent_ui_t *ui, ui_button_t *button, lv_obj_t *parent,
                          int x, int y, int width, int height, const lv_font_t *font,
                          const char *text, lv_event_cb_t callback)
{
    button->body = panel(parent, x, y, width, height, PANEL);
    button->text = label(button->body, 0, 0, LV_SIZE_CONTENT, font, TEXT, text);
    lv_obj_align(button->text, LV_ALIGN_CENTER, 0, BUTTON_TEXT_Y_OFFSET);
    lv_obj_set_style_opa(button->body, LV_OPA_50, LV_STATE_DISABLED);
    clickable(button->body, callback, ui);
}

static void create_interaction_view(agent_ui_t *ui)
{
    interaction_view_t *view = &ui->interaction;
    create_button(ui, &view->entry, ui->session_summary, 0, 0, SESSION_COUNT_WIDTH - 2,
                  SESSION_HEADER_HEIGHT - 2, &agent_font_12, "", on_interaction_entry);
    lv_obj_set_ext_click_area(view->entry.body, 4);
    view->screen = box(ui->root, 0, 0, 480, 272, BG);
    lv_obj_add_flag(view->screen, LV_OBJ_FLAG_CLICKABLE);
    view->title = label(view->screen, 14, 10, 248, &agent_font_24, TEXT, "");
    view->timer = label(view->screen, 254, 14, 110, &agent_font_16, MUTED, "");
    lv_obj_set_style_text_align(view->timer, LV_TEXT_ALIGN_RIGHT, 0);
    view->project = label(view->screen, 14, 43, 278, session_title_font(), MUTED, "");
    view->progress = label(view->screen, 302, 43, 164, &agent_font_16, MUTED, "");
    lv_obj_set_style_text_align(view->progress, LV_TEXT_ALIGN_RIGHT, 0);
    view->status = label(view->screen, 14, 204, 452, &agent_font_12, MUTED, "");
    lv_obj_set_style_text_align(view->status, LV_TEXT_ALIGN_CENTER, 0);
    view->scroll = panel(view->screen, 14, 65, 452, 138, BG);
    lv_obj_add_flag(view->scroll, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(view->scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(view->scroll, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_opa(view->scroll, LV_OPA_60, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_all(view->scroll, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(view->scroll, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(view->scroll, LV_RADIUS_CIRCLE, LV_PART_SCROLLBAR);
    lv_obj_set_flex_flow(view->scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(view->scroll, 9, 0);
    lv_obj_set_style_pad_row(view->scroll, 6, 0);
    view->text = label(view->scroll, 0, 0, 426, session_title_font(), TEXT, "");
    lv_obj_set_style_text_line_space(view->text, 4, 0);
    for (size_t i = 0; i < AGENT_INTERACTION_LIMIT; ++i) {
        interaction_row_t *row = &view->rows[i];
        row->body = panel(view->scroll, 0, 0, 426, LV_SIZE_CONTENT, PANEL);
        lv_obj_set_style_min_height(row->body, 40, 0);
        lv_obj_set_flex_flow(row->body, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(row->body, 7, 0);
        lv_obj_set_style_pad_row(row->body, 3, 0);
        row->label = label(row->body, 0, 0, 410, session_title_font(), TEXT, "");
        row->description = label(row->body, 0, 0, 410, session_title_font(), MUTED, "");
        lv_obj_set_style_opa(row->body, LV_OPA_50, LV_STATE_DISABLED);
        clickable(row->body, on_interaction_row, ui);
    }
    create_button(ui, &view->back, view->screen, 378, 8, 88, 35, &agent_font_16, "返回", on_interaction_back);
    create_button(ui, &view->handoff, view->screen, 14, 222, 146, 38,
                  &agent_font_16, "交给电脑", on_interaction_action);
    create_button(ui, &view->secondary, view->screen, 167, 222, 136, 38,
                  &agent_font_16, "", on_interaction_action);
    create_button(ui, &view->primary, view->screen, 310, 222, 156, 38,
                  &agent_font_16, "", on_interaction_action);
    set_visible(view->entry.body, false);
    set_visible(view->screen, false);
}

static void draw_clock_flip_digits(lv_layer_t *layer, const lv_area_t *face, clock_half_t half,
                                   const char value[3], int taper, uint32_t color)
{
    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    fill.bg_color = lv_color_hex(color);
    const int source_top = half == CLOCK_TOP ? 1 : CLOCK_BOTTOM_Y;
    const int height = lv_area_get_height(face);
    for (int row = 0; row < CLOCK_DIGIT_ROWS; ++row) {
        int cell_y = CLOCK_DIGIT_Y + row * CLOCK_DIGIT_CELL - source_top;
        int start_y = LV_MAX(0, cell_y);
        int end_y = LV_MIN(CLOCK_FACE_HEIGHT, cell_y + CLOCK_DIGIT_CELL);
        if (start_y >= end_y) continue;

        int top = face->y1 + (start_y * height + CLOCK_FACE_HEIGHT / 2) / CLOCK_FACE_HEIGHT;
        int bottom = face->y1 + (end_y * height + CLOCK_FACE_HEIGHT / 2) / CLOCK_FACE_HEIGHT - 1;
        if (top > bottom) continue;
        int middle = (start_y + end_y) / 2;
        int distance = half == CLOCK_TOP ? CLOCK_FACE_HEIGHT - middle : middle;
        int inset = (taper * distance + CLOCK_FACE_HEIGHT / 2) / CLOCK_FACE_HEIGHT;
        int width = CLOCK_FACE_WIDTH - 2 * inset;

        for (int i = 0; i < 2; ++i) {
            unsigned digit = (unsigned)(value[i] - '0');
            if (digit >= 10) continue;
            unsigned cells = agent_clock_digit_rows[digit][row];
            int digit_x = (CLOCK_FACE_WIDTH - 2 * CLOCK_DIGIT_ADVANCE) / 2 + i * CLOCK_DIGIT_ADVANCE;
            for (int column = 0; column < CLOCK_DIGIT_COLUMNS; ) {
                if (!(cells & (1U << column))) {
                    ++column;
                    continue;
                }
                int start = column;
                do { ++column; } while (column < CLOCK_DIGIT_COLUMNS && (cells & (1U << column)));
                int left = (digit_x + start * CLOCK_DIGIT_CELL) * width / CLOCK_FACE_WIDTH;
                int right = (digit_x + column * CLOCK_DIGIT_CELL) * width / CLOCK_FACE_WIDTH - 1;
                lv_area_t glyph = {face->x1 + inset + left, top, face->x1 + inset + right, bottom};
                lv_draw_rect(layer, &fill, &glyph);
            }
        }
    }
}

static void draw_clock_flip_sides(lv_layer_t *layer, const lv_area_t *face, lv_color_t color,
                                  int taper, int hinge_y, int free_y)
{
    lv_draw_triangle_dsc_t side;
    lv_draw_triangle_dsc_init(&side);
    side.bg_color = color;
    side.p[0] = (lv_point_precise_t){face->x1, hinge_y};
    side.p[1] = (lv_point_precise_t){face->x1 + taper, hinge_y};
    side.p[2] = (lv_point_precise_t){face->x1 + taper, free_y};
    lv_draw_triangle(layer, &side);
    side.p[0].x = face->x2;
    side.p[1].x = side.p[2].x = face->x2 - taper;
    lv_draw_triangle(layer, &side);
}

static int clock_flip_height(int32_t angle)
{
    int projection = LV_ABS(lv_trigo_cos((int16_t)angle));
    return (CLOCK_FACE_HEIGHT * projection + LV_TRIGO_SIN_MAX / 2) >> LV_TRIGO_SHIFT;
}

static void on_clock_flip_draw(lv_event_t *event)
{
    const clock_card_t *card = lv_event_get_user_data(event);
    if (!card->angle) return;
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(card->flap, &area);

    /* A half-turn projects from full height to edge-on and back. */
    clock_half_t half = card->angle < 90 ? CLOCK_TOP : CLOCK_BOTTOM;
    int depth = lv_trigo_sin((int16_t)card->angle);
    int height = clock_flip_height(card->angle);
    int taper = (8 * depth + LV_TRIGO_SIN_MAX / 2) >> LV_TRIGO_SHIFT;
    int seam = area.y1 + CLOCK_CARD_HEIGHT / 2 - 1;
    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    if (height < CLOCK_EDGE_ON_HEIGHT) {
        lv_area_t edge = {area.x1 + taper, seam - 1, area.x2 - taper, seam};
        fill.bg_color = lv_color_hex(card->edge_color);
        lv_draw_rect(layer, &fill, &edge);
        return;
    }

    int top = half == CLOCK_TOP ? seam - 1 - height : seam + 1;
    lv_area_t face = {area.x1, top, area.x2, top + height - 1};
    int hinge_y = half == CLOCK_TOP ? face.y2 : face.y1;
    int free_y = half == CLOCK_TOP ? face.y1 : face.y2;
    int shade_y = half == CLOCK_TOP ? free_y - CLOCK_FLIP_SHADOW_HEIGHT : free_y + 1;
    lv_area_t band = {face.x1 + taper, shade_y, face.x2 - taper, shade_y + CLOCK_FLIP_SHADOW_HEIGHT - 1};
    fill.bg_color = lv_color_hex(card->fold_shadow);
    fill.bg_opa = (lv_opa_t)((75 * depth) >> LV_TRIGO_SHIFT);
    lv_draw_rect(layer, &fill, &band);

    unsigned shade = (unsigned)(((half == CLOCK_TOP ? 80 : 104) * depth) >> LV_TRIGO_SHIFT);
    uint32_t face_color = agent_theme_mix(card->face_color[half], card->fold_shadow, 255 - shade);
    fill.bg_color = lv_color_hex(face_color);
    fill.bg_opa = LV_OPA_COVER;
    fill.radius = taper ? 0 : LV_MIN(5, height / 2);
    lv_area_t middle = {face.x1 + taper, face.y1, face.x2 - taper, face.y2};
    if (taper) draw_clock_flip_sides(layer, &face, fill.bg_color, taper, hinge_y, free_y);
    lv_draw_rect(layer, &fill, &middle);

    uint32_t digit_color = agent_theme_mix(card->digit_color[half], card->fold_shadow, 255 - shade);
    draw_clock_flip_digits(layer, &face, half, half == CLOCK_TOP ? card->previous : card->value, taper, digit_color);
    lv_area_t edge = {middle.x1 + 3, free_y, middle.x2 - 3, free_y};
    fill.radius = 0;
    fill.bg_color = lv_color_hex(card->edge_color);
    fill.bg_opa = (lv_opa_t)((180 * depth) >> LV_TRIGO_SHIFT);
    lv_draw_rect(layer, &fill, &edge);
}

static void invalidate_clock_flip(clock_card_t *card, int32_t previous_angle)
{
    int previous_height = previous_angle ? clock_flip_height(previous_angle) : 0;
    int height = card->angle ? clock_flip_height(card->angle) : 0;
    int upper = LV_MAX(previous_angle < 90 ? previous_height : 0, card->angle < 90 ? height : 0);
    int lower = LV_MAX(previous_angle >= 90 ? previous_height : 0, card->angle >= 90 ? height : 0);
    lv_area_t area;
    lv_obj_get_coords(card->flap, &area);
    int seam = area.y1 + CLOCK_CARD_HEIGHT / 2 - 1;
    area.y1 = LV_MAX(area.y1, seam - 1 - upper - CLOCK_FLIP_SHADOW_HEIGHT);
    area.y2 = LV_MIN(area.y2, seam + lower + CLOCK_FLIP_SHADOW_HEIGHT);
    lv_obj_invalidate_area(card->flap, &area);
}

static void settle_clock_card(clock_card_t *card)
{
    for (unsigned half = 0; half < CLOCK_HALF_COUNT; ++half) set_text(card->base_digits[half], card->value);
    int32_t previous_angle = card->angle;
    card->angle = 0;
    if (previous_angle) invalidate_clock_flip(card, previous_angle);
}

static void advance_clock_flip(void *target, int32_t angle)
{
    clock_card_t *card = target;
    if (angle == 180) {
        settle_clock_card(card);
        return;
    }
    if (angle == 0) return;

    int32_t previous_angle = card->angle;
    card->angle = angle;
    if (previous_angle == 0) set_text(card->base_digits[CLOCK_TOP], card->value);
    invalidate_clock_flip(card, previous_angle);
}

static void cancel_clock_flip(clock_card_t *card)
{
    if (lv_anim_delete(card, advance_clock_flip)) settle_clock_card(card);
}

static void set_clock_card(clock_card_t *card, const char value[3], bool animate)
{
    bool changed = strcmp(card->value, value) != 0;
    if (changed || !animate) cancel_clock_flip(card);
    if (!changed) return;

    memcpy(card->previous, card->value, sizeof(card->previous));
    memcpy(card->value, value, sizeof(card->value));
    if (!animate) {
        settle_clock_card(card);
        return;
    }

    lv_anim_t flip;
    lv_anim_init(&flip);
    lv_anim_set_var(&flip, card);
    lv_anim_set_exec_cb(&flip, advance_clock_flip);
    lv_anim_set_values(&flip, 0, 180);
    lv_anim_set_duration(&flip, CLOCK_FLIP_MS);
    if (!lv_anim_start(&flip)) settle_clock_card(card);
}

static void draw_clock_companions(agent_ui_t *ui, uint64_t now)
{
    uint64_t frame = now / CLOCK_SPRITE_FRAME_MS;
    if (ui->clock_sprite_frame == frame) return;
    ui->clock_sprite_frame = frame;
    for (unsigned side = 0; side < 2; ++side) {
        agent_pixel_render_clock(ui->sprites.clock[side], side == 1, ui->theme, frame);
        lv_obj_invalidate(ui->clock_sprites[side]);
    }
}

static void set_clock_metric_value(clock_metric_t *metric, const char *text)
{
    bool compact = lv_text_get_width(text, (uint32_t)strlen(text), &agent_pixel_14, CLOCK_METRIC_LETTER_SPACING)
                   > metric->value_width;
    const lv_font_t *font = compact ? &agent_pixel_7 : &agent_pixel_14;
    if (lv_obj_get_style_text_font(metric->value, 0) != font)
        lv_obj_set_style_text_font(metric->value, font, 0);
    set_text(metric->value, text);
}

static void update_clock_stats(agent_ui_t *ui)
{
    const agent_daily_completed_t *completed = &ui->model->daily_completed;
    const agent_daily_tokens_t *tokens = &ui->model->daily_tokens;
    char tasks_text[32] = "--", tokens_text[27] = "--";
    if (ui->clock_day[0] && !strcmp(ui->clock_day, completed->date)) {
        uint64_t total = (uint64_t)completed->counts[AGENT_CODEX] + completed->counts[AGENT_CLAUDE];
        snprintf(tasks_text, sizeof(tasks_text), "%" PRIu64, total);
    }
    if (ui->clock_day[0] && !strcmp(ui->clock_day, tokens->date))
        agent_format_compact_tokens(tokens_text, tokens->total, "km");
    set_clock_metric_value(&ui->clock_completed, tasks_text);
    set_clock_metric_value(&ui->clock_tokens, tokens_text);
}

static void show_clock(agent_ui_t *ui, clock_mode_t mode)
{
    if (ui->clock_mode == CLOCK_HIDDEN && mode != CLOCK_HIDDEN) {
        set_visible(ui->robot, false);
        ui->last_frame = ui->clock_sprite_frame = UINT64_MAX;
        draw_clock_companions(ui, ui->now_ms);
        update_clock_stats(ui);
    }
    if (ui->clock_mode != CLOCK_HIDDEN && mode == CLOCK_HIDDEN) {
        for (unsigned i = 0; i < 2; ++i) cancel_clock_flip(&ui->clock_cards[i]);
    }
    ui->clock_mode = mode;
    set_visible(ui->clock, mode != CLOCK_HIDDEN);
}

static void on_clock_input(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    switch (lv_event_get_code(event)) {
    case LV_EVENT_PRESSED:
        ui->clock_swiped = false;
        break;
    case LV_EVENT_GESTURE:
        ui->clock_swiped = true;
        break;
    case LV_EVENT_SHORT_CLICKED:
        if (ui->clock_swiped) break;
        if (lv_event_get_target(event) == ui->clock_tokens.body && !agent_ui_token_history_visible(ui)) {
            ui->history_return_clock = ui->clock_mode;
            refresh_token_history(ui, true);
            set_visible(ui->token_history.view, true);
        }
        show_clock(ui, CLOCK_HIDDEN);
        ui->clock_idle_since = ui->now_ms;
        ui->clock_idle_counting = true;
        agent_ui_update(ui, ui->now_ms, ui->playing);
        break;
    default:
        break;
    }
}

static void create_clock_card(lv_obj_t *parent, clock_card_t *card, int x)
{
    const int width = CLOCK_CARD_WIDTH;
    card->shadow = box(parent, x + 3, CLOCK_CARD_Y + 4, width, CLOCK_CARD_HEIGHT, INK);
    lv_obj_set_style_radius(card->shadow, 6, 0);
    card->case_body = box(parent, x, CLOCK_CARD_Y, width, CLOCK_CARD_HEIGHT, INK);
    lv_obj_set_style_radius(card->case_body, 6, 0);
    memcpy(card->value, "--", sizeof(card->value));
    for (unsigned half = 0; half < CLOCK_HALF_COUNT; ++half) {
        int y = half == CLOCK_TOP ? 1 : CLOCK_BOTTOM_Y;
        card->base[half] = box(card->case_body, 1, y, CLOCK_FACE_WIDTH, CLOCK_FACE_HEIGHT, PANEL);
        lv_obj_set_style_radius(card->base[half], 5, 0);
        card->base_digits[half] = label(card->base[half], 0, CLOCK_DIGIT_Y - y, CLOCK_FACE_WIDTH,
                                        &agent_pixel_98, TEXT, "--");
        lv_obj_set_style_text_align(card->base_digits[half], LV_TEXT_ALIGN_CENTER, 0);
    }
    card->flap = box(card->case_body, 1, 1, CLOCK_FACE_WIDTH, CLOCK_CARD_HEIGHT - 2, PANEL);
    lv_obj_set_style_bg_opa(card->flap, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(card->flap, on_clock_flip_draw, LV_EVENT_DRAW_MAIN, card);
    card->hinges[0] = box(parent, x - 2, CLOCK_CARD_Y + CLOCK_HALF_HEIGHT - 4, 6, 12, EDGE);
    card->hinges[1] = box(parent, x + width - 4, CLOCK_CARD_Y + CLOCK_HALF_HEIGHT - 4, 6, 12, EDGE);
}

static void create_clock_metric(lv_obj_t *parent, clock_metric_t *metric, int x, const char *title, int right_pad)
{
    metric->body = panel(parent, x, CLOCK_METRIC_Y, CLOCK_CARD_WIDTH, CLOCK_METRIC_HEIGHT, BG);
    lv_obj_set_style_radius(metric->body, 3, 0);
    metric->badge = box(metric->body, 5, 3, 28, 28, PANEL);
    metric->icon = lv_canvas_create(metric->badge);
    lv_canvas_set_buffer(metric->icon, metric->pixels, AGENT_CLOCK_METRIC_ICON_SIZE,
                         AGENT_CLOCK_METRIC_ICON_SIZE, LV_COLOR_FORMAT_ARGB8888);
    lv_obj_set_pos(metric->icon, 2, 2);
    lv_obj_remove_flag(metric->icon, LV_OBJ_FLAG_CLICKABLE);

    int32_t title_width = lv_text_get_width(title, (uint32_t)strlen(title), &agent_font_16,
                                           CLOCK_METRIC_LETTER_SPACING);
    metric->value_width = CLOCK_CARD_WIDTH - 2 - CLOCK_METRIC_TITLE_X - title_width - CLOCK_METRIC_TEXT_GAP
                          - right_pad;
    metric->title = label(metric->body, 0, 0, title_width, &agent_font_16, MUTED, title);
    lv_obj_set_style_text_letter_space(metric->title, CLOCK_METRIC_LETTER_SPACING, 0);
    lv_obj_align(metric->title, LV_ALIGN_LEFT_MID, CLOCK_METRIC_TITLE_X, BUTTON_TEXT_Y_OFFSET);
    metric->value = label(metric->body, 0, 0, metric->value_width, &agent_pixel_14, TEXT, "--");
    lv_obj_set_style_text_letter_space(metric->value, CLOCK_METRIC_LETTER_SPACING, 0);
    lv_obj_set_style_text_align(metric->value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(metric->value, LV_ALIGN_RIGHT_MID, -right_pad, 0);
    lv_label_set_long_mode(metric->value, LV_LABEL_LONG_CLIP);
}

static void create_clock(agent_ui_t *ui, lv_obj_t *parent)
{
    ui->clock = box(parent, 0, 0, 480, 272, INK);
    lv_obj_add_flag(ui->clock, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(ui->clock, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(ui->clock, on_clock_input, LV_EVENT_PRESSED, ui);
    lv_obj_add_event_cb(ui->clock, on_clock_input, LV_EVENT_GESTURE, ui);
    lv_obj_add_event_cb(ui->clock, on_clock_input, LV_EVENT_SHORT_CLICKED, ui);

    create_clock_card(ui->clock, &ui->clock_cards[0], CLOCK_LEFT_X);
    create_clock_card(ui->clock, &ui->clock_cards[1], CLOCK_RIGHT_X);
    const int seam_y = CLOCK_CARD_Y + CLOCK_CARD_HEIGHT / 2;
    ui->clock_colon[0] = box(ui->clock, CLOCK_CENTER_X - 4, seam_y - 17, 8, 8, EDGE);
    ui->clock_colon[1] = box(ui->clock, CLOCK_CENTER_X - 4, seam_y + 9, 8, 8, EDGE);

    for (unsigned side = 0; side < 2; ++side) {
        lv_obj_t *sprite = lv_canvas_create(ui->clock);
        lv_canvas_set_buffer(sprite, ui->sprites.clock[side], AGENT_CLOCK_SPRITE_WIDTH,
                             AGENT_CLOCK_SPRITE_HEIGHT, LV_COLOR_FORMAT_ARGB8888);
        lv_obj_set_pos(sprite, side == 0 ? CLOCK_SPRITE_LEFT_X : CLOCK_SPRITE_RIGHT_X,
                       CLOCK_CARD_Y - AGENT_CLOCK_SPRITE_HEIGHT);
        lv_obj_remove_flag(sprite, LV_OBJ_FLAG_CLICKABLE);
        ui->clock_sprites[side] = sprite;
    }
    ui->clock_date = label(ui->clock, CLOCK_CENTER_X - 120, 17, 240, &agent_font_24, MUTED, "等待时间");
    lv_obj_set_style_text_align(ui->clock_date, LV_TEXT_ALIGN_CENTER, 0);
    create_clock_metric(ui->clock, &ui->clock_completed, CLOCK_LEFT_X, "今日完成", CLOCK_METRIC_RIGHT_PAD);
    create_clock_metric(ui->clock, &ui->clock_tokens, CLOCK_RIGHT_X, "今日 Token", CLOCK_METRIC_RIGHT_PAD + 12);
    ui->clock_token_arrow = label(ui->clock_tokens.body, 0, 0, LV_SIZE_CONTENT, &agent_pixel_7, MUTED, ">");
    lv_obj_align(ui->clock_token_arrow, LV_ALIGN_RIGHT_MID, -CLOCK_METRIC_RIGHT_PAD, 0);
    lv_obj_add_flag(ui->clock_tokens.body, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_bg_opa(ui->clock_tokens.body, LV_OPA_60, LV_STATE_PRESSED);
}

static void draw_robot(agent_ui_t *ui, agent_kind_t provider, agent_state_t state, uint64_t frame)
{
    uint32_t *pixels = ui->sprites.desk.pixels;
    if (ui->last_frame == UINT64_MAX) {
        agent_pixel_render_themed(pixels, provider, state, frame, ui->theme);
        set_visible(ui->robot, true);
        lv_obj_invalidate(ui->robot);
        return;
    }

    /* The canvas is always made of solid 3x3 cells. Sampling one pixel per
     * cell also detects pixels that became transparent after a pose change. */
    uint32_t *grid = ui->sprites.desk.grid;
    agent_pixel_render_grid(grid, provider, state, frame, ui->theme);
    lv_area_t dirty = {AGENT_PIXEL_WIDTH, AGENT_PIXEL_HEIGHT, -1, -1};
    for (int row = 0; row < AGENT_PIXEL_ROWS; ++row) {
        int y = row * AGENT_PIXEL_SCALE;
        for (int col = 0; col < AGENT_PIXEL_COLUMNS; ++col) {
            int x = col * AGENT_PIXEL_SCALE;
            uint32_t color = grid[row * AGENT_PIXEL_COLUMNS + col];
            uint32_t *cell = pixels + y * AGENT_PIXEL_WIDTH + x;
            if (*cell == color) continue;
            for (int dy = 0; dy < AGENT_PIXEL_SCALE; ++dy)
                for (int dx = 0; dx < AGENT_PIXEL_SCALE; ++dx)
                    cell[dy * AGENT_PIXEL_WIDTH + dx] = color;
            dirty.x1 = LV_MIN(dirty.x1, x);
            dirty.x2 = LV_MAX(dirty.x2, x + AGENT_PIXEL_SCALE - 1);
            dirty.y1 = LV_MIN(dirty.y1, y);
            dirty.y2 = y + AGENT_PIXEL_SCALE - 1;
        }
    }
    if (dirty.x2 < 0) return;
    lv_area_t canvas;
    lv_obj_get_coords(ui->robot, &canvas);
    lv_area_move(&dirty, canvas.x1, canvas.y1);
    lv_obj_invalidate_area(ui->robot, &dirty);
}

static void create_theme_preview(agent_ui_t *ui, lv_obj_t *stage, agent_theme_id_t id,
                                 agent_kind_t provider)
{
    bool shared_preview = id == AGENT_THEME_DEFAULT;
    bool claude_preview = shared_preview && provider == AGENT_CLAUDE;
    size_t buffer_index = claude_preview ? AGENT_THEME_COUNT : (size_t)id;
    int scale = shared_preview ? LV_SCALE_NONE * 3 / 2 : LV_SCALE_NONE * 2;
    int scaled_width = THEME_PREVIEW_WIDTH * scale / LV_SCALE_NONE;
    int x = shared_preview ? (claude_preview ? THEME_STAGE_WIDTH - scaled_width : 0) :
            (THEME_STAGE_WIDTH - scaled_width) / 2;
    uint32_t *preview = ui->theme_pixels[buffer_index];
    agent_pixel_render_grid(preview, provider, AGENT_IDLE, 12, id);

    lv_obj_t *canvas = lv_canvas_create(stage);
    lv_canvas_set_buffer(canvas, preview, THEME_PREVIEW_WIDTH, THEME_PREVIEW_HEIGHT, LV_COLOR_FORMAT_ARGB8888);
    lv_image_set_pivot(canvas, 0, 0);
    lv_image_set_antialias(canvas, false);
    lv_image_set_scale(canvas, (uint32_t)scale);
    lv_obj_set_pos(canvas, x + 5, shared_preview ? 32 : 20);
    lv_obj_remove_flag(canvas, LV_OBJ_FLAG_CLICKABLE);
}

static const unsigned history_periods[HISTORY_PERIOD_COUNT] = {7, 30};

static uint32_t history_model_color(const token_history_view_t *view, size_t index)
{
    static const uint32_t colors[] = {
        0x5783F4, 0xEE8866, 0x67BA9A, 0xA989E6, 0xDFC257, 0x57B2D8, 0xDB78A7, 0x9EB965,
        0x708AB0, 0xE3A65D, 0x5CCACB, 0xC28C66, 0x888CE6, 0xC5A1D6, 0x55A675, 0xC56A6D,
        0xA5BFFF, 0xBC7555, 0xA7CE94, 0x8357BD, 0xE4CF8C, 0x83BFE4, 0xA15786, 0x8B9956,
        0x6886D0, 0xFFB084, 0x54AAA9, 0xAC967F, 0x736DEC, 0xE7A9D1, 0x82AF63, 0xD3546B
    };
    return agent_theme_mix(colors[index % (sizeof(colors) / sizeof(colors[0]))], view->theme->text, 223);
}

static int history_scaled(uint64_t value, uint64_t total, int extent)
{
    return (int)((double)value / (double)total * extent + 0.5);
}

static void draw_segment(lv_layer_t *layer, lv_draw_rect_dsc_t *fill, uint32_t color,
                                 int x, int y, int width, int height)
{
    if (width <= 0 || height <= 0) return;
    lv_area_t area = {x, y, x + width - 1, y + height - 1};
    fill->bg_color = lv_color_hex(color);
    lv_draw_rect(layer, fill, &area);
}

static const agent_token_day_t *history_focused_record(const token_history_view_t *view)
{
    return view->day_focus ? &view->displayed.days[view->first_day + view->day_focus - 1] : NULL;
}

static uint64_t history_model_sum(const token_history_view_t *view, const uint64_t *usage)
{
    uint64_t sum = 0;
    for (size_t i = 0; i < view->displayed.model_count; ++i) sum += usage[i];
    return sum;
}

static void on_history_share_draw(lv_event_t *event)
{
    token_history_view_t *view = lv_event_get_user_data(event);
    const agent_token_day_t *day = history_focused_record(view);
    const uint64_t *usage = day ? day->tokens : view->model_totals;
    uint64_t total = day ? history_model_sum(view, usage) : view->total;
    if (!total) return;
    lv_area_t area;
    lv_obj_get_coords(view->share, &area);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    if (view->choice) {
        size_t index = view->choice - 1;
        int width = history_scaled(usage[index], total, HISTORY_SHARE_WIDTH);
        draw_segment(layer, &fill, history_model_color(view, index), area.x1, area.y1, width, 4);
        return;
    }
    uint64_t sum = 0;
    int left = 0;
    for (size_t i = 0; i < view->displayed.model_count; ++i) {
        sum += usage[i];
        int right = history_scaled(sum, total, HISTORY_SHARE_WIDTH);
        draw_segment(layer, &fill, history_model_color(view, i), area.x1 + left, area.y1, right - left, 4);
        left = right;
    }
}

static int history_day_center(size_t day, size_t count)
{
    return (2 * (int)day + 1) * HISTORY_PLOT_WIDTH / (2 * (int)count);
}

static void on_history_bars_draw(lv_event_t *event)
{
    token_history_view_t *view = lv_event_get_user_data(event);
    if (!view->peak) return;
    lv_area_t area;
    lv_obj_get_coords(view->bars, &area);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    int slot = HISTORY_PLOT_WIDTH / (int)view->day_count;
    int width = slot < 36 ? slot - 3 : 32;
    int base_y = area.y1 + HISTORY_PLOT_HEIGHT;
    if (view->day_focus) {
        int highlight_width = slot - 1;
        int x = area.x1 + history_day_center(view->day_focus - 1, view->day_count) - highlight_width / 2;
        uint32_t shade = agent_theme_mix(view->theme->brand, view->theme->panel, 72);
        uint32_t marker = agent_theme_mix(view->theme->brand, view->theme->text, 150);
        draw_segment(layer, &fill, shade, x, area.y1, highlight_width, HISTORY_PLOT_HEIGHT);
        draw_segment(layer, &fill, marker, x, area.y1, highlight_width, 2);
    }
    for (size_t day = 0; day < view->day_count; ++day) {
        const agent_token_day_t *record = &view->displayed.days[day + view->first_day];
        uint64_t total = view->day_totals[day];
        if (!total) continue;
        int height = history_scaled(total, view->peak, HISTORY_PLOT_HEIGHT);
        if (!height) height = 1;
        int x = area.x1 + history_day_center(day, view->day_count) - width / 2;
        if (view->choice) {
            draw_segment(layer, &fill, history_model_color(view, view->choice - 1),
                                 x, base_y - height, width, height);
            continue;
        }
        uint64_t sum = 0;
        int bottom = 0;
        for (size_t i = 0; i < view->displayed.model_count; ++i) {
            sum += record->tokens[i];
            int top = history_scaled(sum, total, height);
            draw_segment(layer, &fill, history_model_color(view, i), x, base_y - top, width, top - bottom);
            bottom = top;
        }
    }
}

static void on_history_day_input(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    token_history_view_t *view = &ui->token_history;
    lv_indev_t *indev = lv_event_get_indev(event);
    if (!indev || !view->day_count) return;
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        view->day_press_x = point.x;
        view->day_dragged = false;
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        int32_t distance = point.x - view->day_press_x;
        if (!view->day_dragged && distance > -HISTORY_DRAG_SLOP && distance < HISTORY_DRAG_SLOP) return;
        view->day_dragged = true;
    } else if (code != LV_EVENT_CLICKED || view->day_dragged) {
        return;
    }
    lv_area_t area;
    lv_obj_get_coords(view->bars, &area);
    int32_t x = point.x - area.x1;
    if (x < 0) x = 0;
    if (x >= HISTORY_PLOT_WIDTH) x = HISTORY_PLOT_WIDTH - 1;
    size_t day = (size_t)x * view->day_count / HISTORY_PLOT_WIDTH + 1;
    select_history_day(view, code == LV_EVENT_CLICKED && day == view->day_focus ? 0 : day);
}

static void on_history_clear_day(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    select_history_day(&ui->token_history, 0);
}

static void set_history_picker_visible(token_history_view_t *view, bool open)
{
    set_visible(view->model_list, open);
    set_visible(view->chart, !open);
    set_text(view->selector_arrow, open ? LV_SYMBOL_UP : LV_SYMBOL_DOWN);
}

static void on_history_pick(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    token_history_view_t *view = &ui->token_history;
    lv_obj_t *row = lv_event_get_current_target(event);
    view->choice = (size_t)(uintptr_t)lv_obj_get_user_data(row);
    set_history_picker_visible(view, false);
    refresh_token_history(ui, true);
}

static void on_history_selector(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    token_history_view_t *view = &ui->token_history;
    if (!view->displayed.model_count) return;
    bool open = lv_obj_has_flag(view->model_list, LV_OBJ_FLAG_HIDDEN);
    set_history_picker_visible(view, open);
    if (open) update_history_picker(ui, true);
}

static void on_history_open(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    ui->history_return_dashboard = !agent_ui_settings_visible(ui);
    ui->clock_idle_counting = false;
    refresh_token_history(ui, true);
    set_visible(ui->root, false);
    set_visible(ui->settings, false);
    set_visible(ui->token_history.view, true);
}

static void leave_history(agent_ui_t *ui)
{
    if (ui->history_return_dashboard) {
        agent_ui_settings(ui, false);
        return;
    }
    set_history_picker_visible(&ui->token_history, false);
    set_visible(ui->token_history.view, false);
    if (ui->history_return_clock != CLOCK_HIDDEN) {
        show_clock(ui, ui->history_return_clock);
        ui->history_return_clock = CLOCK_HIDDEN;
        agent_ui_update(ui, ui->now_ms, ui->playing);
        return;
    }
    set_visible(ui->settings, true);
}

static void on_history_back(lv_event_t *event) { leave_history(lv_event_get_user_data(event)); }

static void on_history_period(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    token_history_view_t *view = &ui->token_history;
    unsigned period = lv_event_get_target(event) == view->periods[0].body ? 0 : 1;
    if (view->period != period) {
        view->period = period;
        view->day_date[0] = '\0';
        refresh_token_history(ui, true);
    }
}

static void settings_button(agent_ui_t *ui, lv_obj_t *parent, ui_button_t *button,
                           int x, int y, int width, const char *text, lv_event_cb_t callback)
{
    create_button(ui, button, parent, x, y, width, 36, &agent_font_16, text, callback);
}

static void create_token_history(agent_ui_t *ui, lv_obj_t *parent)
{
    token_history_view_t *view = &ui->token_history;
    view->view = box(parent, 0, 0, 480, 272, BG);
    view->title = label(view->view, 16, 8, 157, &agent_font_24, TEXT, "Token 用量");
    settings_button(ui, view->view, &view->periods[0], 181, 8, 94, "最近 7 天", on_history_period);
    settings_button(ui, view->view, &view->periods[1], 282, 8, 94, "最近 30 天", on_history_period);
    settings_button(ui, view->view, &view->back, 386, 8, 78, "返回", on_history_back);
    view->back_arrow = label(view->back.body, 0, 0, LV_SIZE_CONTENT, &agent_pixel_14, TEXT, "<");
    lv_obj_align(view->back_arrow, LV_ALIGN_CENTER, -20, 0);
    lv_obj_align(view->back.text, LV_ALIGN_CENTER, 10, BUTTON_TEXT_Y_OFFSET);

    view->summary = panel(view->view, 16, 52, 448, 75, PANEL);
    view->selector = box(view->summary, 0, 0, 446, 32, PANEL);
    lv_obj_set_style_radius(view->selector, 4, 0);
    clickable(view->selector, on_history_selector, ui);
    view->model_key = box(view->selector, 13, 12, 8, 8, MUTED);
    view->model_name = label(view->selector, 28, 4, 372, session_title_font(), TEXT, "全部模型");
    lv_label_set_long_mode(view->model_name, LV_LABEL_LONG_SCROLL_CIRCULAR);
    view->selector_arrow = label(view->selector, 413, 5, 20, LV_FONT_DEFAULT, TEXT, LV_SYMBOL_DOWN);
    lv_obj_set_style_text_align(view->selector_arrow, LV_TEXT_ALIGN_RIGHT, 0);
    view->selector_rule = box(view->summary, 13, 32, HISTORY_SHARE_WIDTH, 1, EDGE);
    view->total_title = label(view->summary, 13, 35, 72, &agent_font_16, MUTED, "合计");
    view->total_value = label(view->summary, 55, 35, HISTORY_METRIC_WIDTH, &agent_font_16, TEXT, "--");
    lv_label_set_long_mode(view->total_value, LV_LABEL_LONG_CLIP);
    view->extra_title = label(view->summary, 299, 35, 69, &agent_font_16, MUTED, "模型数");
    lv_obj_set_style_text_align(view->extra_title, LV_TEXT_ALIGN_RIGHT, 0);
    view->extra_value = label(view->summary, 374, 35, 59, &agent_font_16, TEXT, "--");
    lv_obj_set_style_text_align(view->extra_value, LV_TEXT_ALIGN_RIGHT, 0);
    view->day_reset.body = panel(view->summary, 319, 34, 114, 27, PANEL);
    view->day_reset.text = label(view->day_reset.body, 0, 0, LV_SIZE_CONTENT, &agent_font_16, TEXT, "返回汇总");
    lv_obj_align(view->day_reset.text, LV_ALIGN_CENTER, 0, BUTTON_TEXT_Y_OFFSET);
    clickable(view->day_reset.body, on_history_clear_day, ui);
    set_visible(view->day_reset.body, false);
    view->share = box(view->summary, 13, 64, HISTORY_SHARE_WIDTH, 4, EDGE);
    lv_obj_add_event_cb(view->share, on_history_share_draw, LV_EVENT_DRAW_MAIN, view);

    view->chart = panel(view->view, 16, 135, 448, 123, PANEL);
    view->chart_title = label(view->chart, 13, 4, HISTORY_DAY_LEFT - 18, &agent_font_16, TEXT, "每日用量");
    for (unsigned i = 0; i < 2; ++i) {
        int x = 105 + (int)i * 166;
        view->legend_buttons[i] = panel(view->chart, x, 2, 157, 24, PANEL);
        lv_obj_set_style_radius(view->legend_buttons[i], 4, 0);
        clickable(view->legend_buttons[i], on_history_pick, ui);
        view->legend_keys[i] = box(view->legend_buttons[i], 6, 8, 7, 7, MUTED);
        view->legend_names[i] = label(view->legend_buttons[i], 18, 0, 130, session_title_font(), TEXT, "");
        lv_obj_set_height(view->legend_names[i], lv_font_get_line_height(session_title_font()));
        lv_obj_align(view->legend_names[i], LV_ALIGN_LEFT_MID, 18, BUTTON_TEXT_Y_OFFSET);
        lv_label_set_long_mode(view->legend_names[i], LV_LABEL_LONG_DOT);
    }
    for (unsigned i = 0; i < 2; ++i) {
        view->day_keys[i] = box(view->chart, 0, 13, 7, 7, MUTED);
        view->day_names[i] = label(view->chart, 0, 4, 1, session_title_font(), MUTED, "");
        lv_obj_set_height(view->day_names[i], lv_font_get_line_height(session_title_font()));
        lv_label_set_long_mode(view->day_names[i], LV_LABEL_LONG_DOT);
        view->day_values[i] = label(view->chart, 0, 4, 1, &agent_font_16, TEXT, "");
        lv_label_set_long_mode(view->day_values[i], LV_LABEL_LONG_CLIP);
        set_visible(view->day_keys[i], false);
        set_visible(view->day_names[i], false);
        set_visible(view->day_values[i], false);
    }
    view->empty = label(view->chart, 13, 51, 420, &agent_font_16, MUTED, "等待用量数据");
    lv_obj_set_style_text_align(view->empty, LV_TEXT_ALIGN_CENTER, 0);
    view->plot = box(view->chart, 0, 0, 446, 121, PANEL);
    lv_obj_set_style_bg_opa(view->plot, LV_OPA_TRANSP, 0);
    for (unsigned i = 0; i < 3; ++i) {
        int y = HISTORY_PLOT_Y + (int)i * HISTORY_PLOT_HEIGHT / 2;
        view->grid[i] = box(view->plot, HISTORY_PLOT_X, y, HISTORY_PLOT_WIDTH, 1, EDGE);
        view->scale[i] = label(view->plot, 7, y - 11, HISTORY_SCALE_WIDTH, &agent_font_16, MUTED, "");
        lv_obj_set_style_text_align(view->scale[i], LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(view->scale[i], LV_LABEL_LONG_CLIP);
    }
    for (unsigned i = 0; i < HISTORY_TICK_COUNT; ++i) {
        view->dates[i] = label(view->plot, 0, HISTORY_PLOT_Y + HISTORY_PLOT_HEIGHT + 5,
                               HISTORY_DATE_WIDTH, &agent_font_16, MUTED, "");
        lv_obj_set_style_text_align(view->dates[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(view->dates[i], LV_LABEL_LONG_CLIP);
    }
    view->bars = box(view->plot, HISTORY_PLOT_X, HISTORY_PLOT_Y, HISTORY_PLOT_WIDTH, HISTORY_PLOT_HEIGHT, PANEL);
    lv_obj_set_style_bg_opa(view->bars, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(view->bars, on_history_bars_draw, LV_EVENT_DRAW_MAIN, view);
    lv_obj_t *day_hit = box(view->plot, HISTORY_PLOT_X - 13, HISTORY_PLOT_Y - 3,
                            HISTORY_PLOT_WIDTH + 24, 90, PANEL);
    lv_obj_set_style_bg_opa(day_hit, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(day_hit, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(day_hit, on_history_day_input, LV_EVENT_PRESSED, ui);
    lv_obj_add_event_cb(day_hit, on_history_day_input, LV_EVENT_PRESSING, ui);
    lv_obj_add_event_cb(day_hit, on_history_day_input, LV_EVENT_CLICKED, ui);

    view->model_list = panel(view->view, 16, 86, 448, 171, PANEL);
    lv_obj_add_flag(view->model_list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(view->model_list, LV_DIR_VER);
    lv_obj_add_event_cb(view->model_list, on_history_list, LV_EVENT_GET_SELF_SIZE, ui);
    lv_obj_add_event_cb(view->model_list, on_history_list, LV_EVENT_SCROLL, ui);
    lv_obj_set_scrollbar_mode(view->model_list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_right(view->model_list, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(view->model_list, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(view->model_list, LV_RADIUS_CIRCLE, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(view->model_list, LV_OPA_COVER, LV_PART_SCROLLBAR);
    set_visible(view->model_list, false);
    set_visible(view->view, false);
}

static lv_point_t radar_origin(const lv_area_t *plot)
{
    lv_point_t result = {(plot->x1 + plot->x2) / 2, plot->y2 - RADAR_ORIGIN_BOTTOM};
    return result;
}

static lv_point_t radar_project(lv_point_t origin, int x, int y)
{
    lv_point_t result = {origin.x + x * RADAR_PX_PER_METER / 1000,
                         origin.y - y * RADAR_PX_PER_METER / 1000};
    return result;
}

static bool radar_in_plot(agent_radar_point_t point)
{
    int left = (RADAR_PLOT_WIDTH / 2 - 7) * 1000 / RADAR_PX_PER_METER;
    int depth = (RADAR_PLOT_HEIGHT - RADAR_ORIGIN_BOTTOM - 9) * 1000 / RADAR_PX_PER_METER;
    return point.x >= -left && point.x <= left && point.y > 0 && point.y <= depth;
}

static size_t radar_selected(const radar_view_t *view)
{
    size_t selected = AGENT_RADAR_TARGET_LIMIT;
    int32_t closest = INT32_MAX;
    for (size_t i = 0; i < view->count; ++i) {
        agent_radar_point_t point = view->points[i];
        if (!radar_in_plot(point)) continue;
        int32_t distance = (int32_t)point.x * point.x + (int32_t)point.y * point.y;
        if (distance < closest) {
            selected = i;
            closest = distance;
        }
    }
    return selected;
}

static void radar_line(lv_layer_t *layer, lv_point_t from, lv_point_t to, uint32_t color, int width, lv_opa_t opacity)
{
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_hex(color);
    line.width = width;
    line.opa = opacity;
    line.p1.x = from.x;
    line.p1.y = from.y;
    line.p2.x = to.x;
    line.p2.y = to.y;
    lv_draw_line(layer, &line);
}

static lv_point_t radar_ray(lv_point_t origin, int degrees)
{
    int radius = 3 * RADAR_PX_PER_METER;
    lv_point_t result = {origin.x + radius * lv_trigo_cos(degrees) / LV_TRIGO_SIN_MAX,
                         origin.y + radius * lv_trigo_sin(degrees) / LV_TRIGO_SIN_MAX};
    return result;
}

static void draw_radar_seat(lv_layer_t *layer, lv_point_t origin, agent_radar_point_t seat, uint32_t color)
{
    lv_draw_rect_dsc_t frame;
    lv_draw_rect_dsc_init(&frame);
    frame.border_color = lv_color_hex(color);
    frame.bg_color = lv_color_hex(color);
    frame.border_width = 1;
    for (unsigned i = 0; i < 2; ++i) {
        agent_radar_area_t bounds = agent_radar_seat_area(seat, i ? 0 : AGENT_RADAR_EXIT_MARGIN_MM);
        lv_point_t upper = radar_project(origin, bounds.min_x, bounds.max_y);
        lv_point_t lower = radar_project(origin, bounds.max_x, bounds.min_y);
        lv_area_t area = {upper.x, upper.y, lower.x, lower.y};
        frame.bg_opa = i ? LV_OPA_20 : LV_OPA_TRANSP;
        frame.border_opa = i ? LV_OPA_90 : LV_OPA_40;
        lv_draw_rect(layer, &frame, &area);
    }
}

static void radar_dot(lv_layer_t *layer, lv_point_t point, int radius, uint32_t color, bool ring)
{
    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.radius = LV_RADIUS_CIRCLE;
    dot.bg_color = lv_color_hex(color);
    dot.bg_opa = ring ? LV_OPA_TRANSP : LV_OPA_COVER;
    if (ring) {
        dot.border_width = 1;
        dot.border_color = dot.bg_color;
        dot.border_opa = LV_OPA_60;
    }
    lv_area_t area = {point.x - radius, point.y - radius, point.x + radius, point.y + radius};
    lv_draw_rect(layer, &dot, &area);
}

static void on_radar_draw(lv_event_t *event)
{
    radar_view_t *view = lv_event_get_user_data(event);
    if (!view->theme) return;
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t plot;
    lv_obj_get_coords(view->plot, &plot);
    const agent_theme_t *theme = view->theme;
    lv_point_t origin = radar_origin(&plot);
    uint32_t accent = agent_theme_mix(theme->brand, CONNECTED, 100);
    uint32_t grid = agent_theme_mix(theme->grid, theme->ink, 132);
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center = origin;
    arc.start_angle = 210;
    arc.end_angle = 330;
    arc.width = 1;
    arc.color = lv_color_hex(grid);
    for (unsigned meter = 1; meter <= 3; ++meter) {
        arc.radius = meter * RADAR_PX_PER_METER;
        lv_draw_arc(layer, &arc);
    }
    for (int angle = 210; angle <= 330; angle += 30)
        radar_line(layer, origin, radar_ray(origin, angle), grid, 1, LV_OPA_COVER);
    draw_radar_seat(layer, origin, view->seat, accent);

    if (agent_radar_calibrated(view->seat) && radar_in_plot(view->seat)) {
        lv_point_t point = radar_project(origin, view->seat.x, view->seat.y);
        radar_line(layer, (lv_point_t){point.x - 7, point.y}, (lv_point_t){point.x + 7, point.y}, accent, 1, LV_OPA_COVER);
        radar_line(layer, (lv_point_t){point.x, point.y - 7}, (lv_point_t){point.x, point.y + 7}, accent, 1, LV_OPA_COVER);
    }
    size_t selected = radar_selected(view);
    for (size_t i = 0; i < view->count; ++i) {
        agent_radar_point_t target = view->points[i];
        if (!radar_in_plot(target)) continue;
        lv_point_t point = radar_project(origin, target.x, target.y);
        if (i == selected) radar_dot(layer, point, 8, accent, true);
        radar_dot(layer, point, i == selected ? 3 : 2, i == selected ? accent : theme->muted, false);
    }
    radar_dot(layer, origin, 3, accent, false);
}

static void on_radar_calibrate(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    size_t selected = radar_selected(&ui->radar);
    if (selected < ui->radar.count) agent_ui_set_radar_seat(ui, ui->radar.points[selected]);
}

static void on_radar_reset(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    agent_ui_set_radar_seat(ui, (agent_radar_point_t){0});
}

static void refresh_radar(radar_view_t *view)
{
    if (lv_obj_has_flag(view->view, LV_OBJ_FLAG_HIDDEN)) return;
    static const char *const states[] = {"未连接", "等待入座", "已入座", "确认离席中", "已离席"};
    size_t nearest = radar_selected(view);
    bool target = nearest < view->count;
    bool calibrated = agent_radar_calibrated(view->seat);
    set_text(view->status, states[view->presence]);
    set_color(view->status, view->presence == AGENT_RADAR_OFFLINE ? view->theme->muted :
              view->presence == AGENT_RADAR_SEATED ? CONNECTED : 0xFFD379);
    set_text(view->toggle.text, view->automatic ? "自动离席  开" : "自动离席  关");
    lv_obj_set_state(view->toggle.body, LV_STATE_CHECKED, view->automatic);
    char text[64];
    snprintf(text, sizeof(text), "检测目标  %u", (unsigned)view->count);
    set_text(view->target_count, text);
    if (target) {
        agent_radar_point_t point = view->points[nearest];
        snprintf(text, sizeof(text), "X %d   Y %d mm", point.x, point.y);
        set_text(view->target_position, text);
    } else set_text(view->target_position, view->count ? "目标超出图示范围" : "暂无目标");
    set_text(view->seat_status, calibrated ? "座位已标定" : "默认座位区");
    set_text(view->hint, "标定使用最近的亮点");
    lv_obj_set_state(view->calibrate.body, LV_STATE_DISABLED, !target);
    lv_obj_set_state(view->reset.body, LV_STATE_DISABLED, !calibrated);
    lv_obj_invalidate(view->plot);
}

static const agent_state_t sound_states[DESK_SOUND_COUNT] = {
    [DESK_SOUND_WAIT] = AGENT_WAITING, [DESK_SOUND_ERROR] = AGENT_ERROR, [DESK_SOUND_DONE] = AGENT_DONE
};

static void apply_sound_button(ui_button_t *button, const agent_theme_t *theme, uint32_t tint)
{
    set_bg(button->body, theme->panel);
    border(button->body, theme->edge);
    set_color(button->text, theme->text);
    set_style_color(button->body, LV_STYLE_BG_COLOR, agent_theme_mix(tint, theme->panel, 52), LV_STATE_CHECKED);
    set_style_color(button->body, LV_STYLE_BORDER_COLOR, tint, LV_STATE_CHECKED);
    set_style_color(button->body, LV_STYLE_BG_COLOR, agent_theme_mix(tint, theme->panel, 92), LV_STATE_PRESSED);
}

static void apply_sound_theme(sound_view_t *view, const agent_theme_t *theme)
{
    uint32_t accent = agent_theme_mix(theme->brand, theme->text, 168);
    set_bg(view->page, theme->background);
    set_color(view->icon, accent);
    set_color(view->summary, theme->muted);
    set_color(view->volume, theme->text);
    set_color(view->heading, theme->muted);
    set_color(view->hint, theme->muted);
    ui_button_t *buttons[] = {&view->entry, &view->mute, &view->away, &view->minus, &view->plus};
    for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i)
        apply_sound_button(buttons[i], theme, theme->brand);
    set_bg(view->slider, theme->edge);
    set_style_color(view->slider, LV_STYLE_BG_COLOR, theme->brand, LV_PART_INDICATOR);
    set_style_color(view->slider, LV_STYLE_BG_COLOR, accent, LV_PART_KNOB);
    for (int k = 0; k < DESK_SOUND_COUNT; ++k) {
        uint32_t tint = agent_theme_palette_state_color(theme, sound_states[k]);
        apply_sound_button(&view->alerts[k], theme, tint);
        set_bg(view->stripe[k], tint);
        set_color(view->enabled[k], theme->muted);
        set_style_color(view->enabled[k], LV_STYLE_TEXT_COLOR, tint, LV_STATE_CHECKED);
        for (int p = 0; p < AGENT_PROVIDER_COUNT; ++p)
            apply_sound_button(&view->preview[k][p], theme, agent_theme_get((agent_kind_t)p)->brand);
    }
}

static void refresh_sound(sound_view_t *view)
{
    desk_sound_settings_t s = view->settings;
    bool silent = s.muted || !s.volume;
    char text[32];
    snprintf(text, sizeof(text), "%u%%", (unsigned)s.volume);
    set_text(view->summary, s.muted ? "静音" : text);
    set_text(view->icon, silent ? LV_SYMBOL_MUTE : s.volume > 50 ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_VOLUME_MID);
    snprintf(text, sizeof(text), "音量  %u%%", (unsigned)s.volume);
    set_text(view->volume, text);
    lv_slider_set_value(view->slider, s.volume, LV_ANIM_OFF);
    lv_obj_set_state(view->minus.body, LV_STATE_DISABLED, !s.volume);
    lv_obj_set_state(view->plus.body, LV_STATE_DISABLED, s.volume == 100);
    set_text(view->mute.text, s.muted ? "取消静音" : "静音");
    lv_obj_set_state(view->mute.body, LV_STATE_CHECKED, s.muted);
    set_text(view->away.text, s.quiet_away ? "离席静音  开" : "离席静音  关");
    lv_obj_set_state(view->away.body, LV_STATE_CHECKED, s.quiet_away);
    set_text(view->hint, !view->callback ? "音频不可用" : s.muted ? "已静音" :
             !s.volume ? "音量为 0" : "试听提示音");
    for (int k = 0; k < DESK_SOUND_COUNT; ++k) {
        bool enabled = (s.alerts & (1u << k)) != 0;
        set_text(view->enabled[k], enabled ? "开" : "关");
        lv_obj_set_state(view->enabled[k], LV_STATE_CHECKED, enabled);
        lv_obj_set_state(view->alerts[k].body, LV_STATE_CHECKED, enabled);
        for (int p = 0; p < AGENT_PROVIDER_COUNT; ++p)
            lv_obj_set_state(view->preview[k][p].body, LV_STATE_DISABLED, silent || !view->callback);
    }
}

void agent_ui_set_sound_callback(agent_ui_t *ui, agent_sound_callback_t callback, void *context)
{
    ui->sound.callback = callback;
    ui->sound.context = context;
    refresh_sound(&ui->sound);
}

void agent_ui_set_sound_settings(agent_ui_t *ui, desk_sound_settings_t settings)
{
    sound_view_t *view = &ui->sound;
    settings = desk_sound_unpack(desk_sound_pack(settings));
    if (view->callback && (settings.muted || settings.volume < view->settings.volume))
        view->callback(view->context, (desk_sound_command_t){0});
    view->settings = settings;
    refresh_sound(view);
}

desk_sound_settings_t agent_ui_sound_settings(const agent_ui_t *ui)
{
    return ui->sound.settings;
}

bool agent_ui_preview_sound(agent_ui_t *ui, agent_kind_t provider, desk_sound_kind_t kind)
{
    sound_view_t *view = &ui->sound;
    desk_sound_settings_t s = view->settings;
    if (!view->callback || s.muted || !s.volume || (s.quiet_away && agent_ui_page(ui) == DESK_AWAY) ||
        (unsigned)provider >= AGENT_PROVIDER_COUNT || (unsigned)kind >= DESK_SOUND_COUNT) return false;
    view->callback(view->context, (desk_sound_command_t){kind, provider, s.volume});
    return true;
}

void agent_ui_queue_sounds(agent_ui_t *ui, desk_sound_events_t events)
{
    ui->sound.events |= events;
}

static void play_notifications(agent_ui_t *ui, bool away)
{
    sound_view_t *view = &ui->sound;
    if (!view->events) return;
    desk_sound_command_t command = desk_sound_choose(view->events, view->settings, away);
    view->events = 0; /* Never replay suppressed events on unmute or return. */
    if (!command.volume || !view->callback ||
        (ui->now_ms < view->quiet_until && command.kind >= view->last)) return;
    view->callback(view->context, command);
    view->last = command.kind;
    view->quiet_until = ui->now_ms + 750;
}

static void on_sound_control(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    sound_view_t *view = &ui->sound;
    lv_obj_t *target = lv_event_get_target(event);
    desk_sound_settings_t s = view->settings;
    if (target == view->entry.body) {
        agent_ui_open_sound(ui);
        return;
    }
    if (target == view->mute.body) s.muted = !s.muted;
    else if (target == view->away.body) s.quiet_away = !s.quiet_away;
    else if (target == view->minus.body) s.volume = s.volume > 5 ? s.volume - 5 : 0;
    else if (target == view->plus.body) s.volume = s.volume < 95 ? s.volume + 5 : 100;
    else if (target == view->slider) s.volume = (uint8_t)lv_slider_get_value(view->slider);
    else {
        for (int k = 0; k < DESK_SOUND_COUNT; ++k) {
            if (target == view->alerts[k].body) s.alerts ^= 1u << k;
            for (int p = 0; p < AGENT_PROVIDER_COUNT; ++p) {
                if (target != view->preview[k][p].body) continue;
                agent_ui_preview_sound(ui, (agent_kind_t)p, (desk_sound_kind_t)k);
                return;
            }
        }
    }
    agent_ui_set_sound_settings(ui, s);
}

static void create_sound_view(agent_ui_t *ui)
{
    sound_view_t *v = &ui->sound;
    v->settings = desk_sound_defaults();
    settings_button(ui, ui->settings, &v->entry, 218, 8, 138, "声音", on_sound_control);
    lv_obj_align(v->entry.text, LV_ALIGN_LEFT_MID, 38, BUTTON_TEXT_Y_OFFSET);
    v->icon = label(v->entry.body, 0, 0, LV_SIZE_CONTENT, LV_FONT_DEFAULT, TEXT, "");
    v->summary = label(v->entry.body, 0, 0, LV_SIZE_CONTENT, &agent_font_16, TEXT, "");
    lv_obj_align(v->icon, LV_ALIGN_LEFT_MID, 13, 0);
    lv_obj_align(v->summary, LV_ALIGN_RIGHT_MID, -12, BUTTON_TEXT_Y_OFFSET);
    settings_button(ui, ui->settings, &v->away, 126, 8, 126, "", on_sound_control);
    settings_button(ui, ui->settings, &v->mute, 260, 8, 96, "", on_sound_control);

    v->page = box(ui->settings, 0, 52, 480, 220, BG);
    v->volume = label(v->page, 16, 9, 92, &agent_font_16, TEXT, "");
    create_button(ui, &v->minus, v->page, 110, 0, 44, 40, LV_FONT_DEFAULT, LV_SYMBOL_MINUS, on_sound_control);
    create_button(ui, &v->plus, v->page, 420, 0, 44, 40, LV_FONT_DEFAULT, LV_SYMBOL_PLUS, on_sound_control);
    v->slider = lv_slider_create(v->page);
    lv_obj_remove_style_all(v->slider);
    lv_obj_set_pos(v->slider, 174, 15);
    lv_obj_set_size(v->slider, 226, 10);
    lv_obj_set_ext_click_area(v->slider, 14);
    lv_slider_set_range(v->slider, 0, 100);
    lv_obj_set_style_pad_all(v->slider, 6, LV_PART_KNOB);
    const lv_style_selector_t parts[] = {LV_PART_MAIN, LV_PART_INDICATOR, LV_PART_KNOB};
    for (size_t i = 0; i < 3; ++i) {
        lv_obj_set_style_radius(v->slider, 4, parts[i]);
        lv_obj_set_style_bg_opa(v->slider, LV_OPA_COVER, parts[i]);
    }
    lv_obj_add_event_cb(v->slider, on_sound_control, LV_EVENT_VALUE_CHANGED, ui);
    v->heading = label(v->page, 16, 47, 180, &agent_font_16, MUTED, "事件提醒");
    v->hint = label(v->page, 210, 47, 250, &agent_font_16, MUTED, "");
    for (int k = 0; k < DESK_SOUND_COUNT; ++k) {
        int y = 74 + 48 * k;
        ui_button_t *toggle = &v->alerts[k];
        const char *name = k == DESK_SOUND_DONE ? "本轮结束" : agent_state_short(sound_states[k]);
        create_button(ui, toggle, v->page, 16, y, 184, 41, &agent_font_16, name, on_sound_control);
        lv_obj_align(toggle->text, LV_ALIGN_LEFT_MID, 26, BUTTON_TEXT_Y_OFFSET);
        v->stripe[k] = box(toggle->body, 12, 11, 4, 17, TEXT);
        v->enabled[k] = label(toggle->body, 0, 0, LV_SIZE_CONTENT, &agent_font_16, MUTED, "");
        lv_obj_align(v->enabled[k], LV_ALIGN_RIGHT_MID, -15, BUTTON_TEXT_Y_OFFSET);
        for (int p = 0; p < AGENT_PROVIDER_COUNT; ++p) {
            ui_button_t *button = &v->preview[k][p];
            create_button(ui, button, v->page, 210 + p * 131, y, 123, 41, &agent_font_16,
                          p == AGENT_CODEX ? "Codex" : "Claude", on_sound_control);
            lv_obj_align(button->text, LV_ALIGN_CENTER, 9, BUTTON_TEXT_Y_OFFSET);
            lv_obj_t *play = label(button->body, 0, 0, LV_SIZE_CONTENT, LV_FONT_DEFAULT,
                                   p == AGENT_CODEX ? 0x91B9FF : 0xFFA781, LV_SYMBOL_PLAY);
            lv_obj_align(play, LV_ALIGN_LEFT_MID, 21, 0);
        }
    }
    refresh_sound(v);
}

/* Only one settings body is visible. In particular the large theme cards
 * must never receive taps intended for the shortcuts underneath them. */
static void settings_page(agent_ui_t *ui, lv_obj_t *page)
{
    bool radar = page == ui->radar.view;
    bool sound = page == ui->sound.page;
    bool submenu = page == ui->theme_page || sound;
    set_visible(ui->sound.entry.body, page == ui->settings_menu);
    set_visible(ui->hub_entry.body, page == ui->settings_menu && ui->model->hub.available);
    set_visible(ui->sound.page, sound);
    set_visible(ui->sound.away.body, sound);
    set_visible(ui->sound.mute.body, sound);
    set_visible(ui->settings_menu, page == ui->settings_menu);
    set_visible(ui->theme_page, page == ui->theme_page);
    set_visible(ui->radar.view, radar);
    set_visible(ui->settings_mark, !radar);
    set_visible(ui->settings_title, !radar);
    set_visible(ui->settings_back, !radar);
    set_text(ui->settings_title, sound ? "声音" : page == ui->theme_page ? "主题" : "设置");
    set_text(ui->settings_back_text, submenu ? "返回设置" : "返回");
    lv_obj_align(ui->settings_back_arrow, LV_ALIGN_CENTER, submenu ? -32 : -18, 0);
    if (radar) refresh_radar(&ui->radar);
}

void agent_ui_open_sound(agent_ui_t *ui)
{
    if (agent_ui_page(ui) != DESK_HOME) return;
    agent_ui_settings(ui, true);
    settings_page(ui, ui->sound.page);
}

static void on_settings_page(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    bool theme = lv_event_get_target(event) == ui->settings_tiles[SETTING_THEME].body;
    settings_page(ui, theme ? ui->theme_page : ui->radar.view);
}

static void on_radar_toggle(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    agent_ui_set_radar_auto(ui, !ui->radar.automatic);
}

static void create_radar_view(agent_ui_t *ui)
{
    radar_view_t *view = &ui->radar;
    view->automatic = true;
    view->view = box(ui->settings, 0, 0, 480, 272, BG);
    lv_obj_add_flag(view->view, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    view->title = label(view->view, 14, 8, 130, &agent_font_24, TEXT, "毫米波雷达");
    view->status = label(view->view, 142, 14, 90, &agent_font_16, MUTED, "");
    settings_button(ui, view->view, &view->toggle, 244, 8, 118, "自动离席  开", on_radar_toggle);
    settings_button(ui, view->view, &view->back, 370, 8, 96, "返回设置", on_settings_back);
    view->plot = panel(view->view, 14, 56, RADAR_PLOT_WIDTH, RADAR_PLOT_HEIGHT, INK);
    lv_obj_add_event_cb(view->plot, on_radar_draw, LV_EVENT_DRAW_MAIN, view);
    static const char *const scales[] = {"1 m", "2 m", "3 m"};
    for (unsigned i = 0; i < 3; ++i) {
        int y = RADAR_PLOT_HEIGHT - RADAR_ORIGIN_BOTTOM - 9 - (int)(i + 1) * RADAR_PX_PER_METER;
        view->scale[i] = label(view->plot, RADAR_PLOT_WIDTH / 2 + 5, y, 38, &agent_font_16, MUTED, scales[i]);
    }
    view->summary = panel(view->view, 250, 56, 216, RADAR_PLOT_HEIGHT, PANEL);
    view->target_count = label(view->summary, 14, 12, 186, &agent_font_16, TEXT, "");
    view->target_position = label(view->summary, 14, 39, 186, &agent_font_16, MUTED, "");
    view->seat_status = label(view->summary, 14, 80, 186, &agent_font_16, TEXT, "");
    view->hint = label(view->summary, 14, 107, 186, &agent_font_16, MUTED, "");
    settings_button(ui, view->summary, &view->calibrate, 11, 147, 92, "标定座位", on_radar_calibrate);
    settings_button(ui, view->summary, &view->reset, 111, 147, 92, "恢复默认", on_radar_reset);
}

/* Keep all the decoration inside each item's draw pass. No extra canvases
 * or hit targets for the grid, the clock digits, or individual icon pixels. */
static void on_setting_draw(lv_event_t *event)
{
    const agent_ui_t *ui = lv_event_get_user_data(event);
    lv_obj_t *body = lv_event_get_target(event);
    for (int i = 0; i < SETTING_COUNT; ++i) {
        if (ui->settings_tiles[i].body != body) continue;
        lv_area_t area;
        lv_obj_get_coords(body, &area);
        desk_draw_setting(lv_event_get_layer(event), &area, (desk_setting_t)i, current_minute(ui),
                          i == SETTING_AWAY && desk_views_has_review(ui->views));
        return;
    }
}

static void create_settings_menu(agent_ui_t *ui)
{
    static const struct { const char *label; lv_event_cb_t open; } items[SETTING_COUNT] = {
        [SETTING_CLOCK] = {"显示时间", on_clock_open},
        [SETTING_STREET] = {"街景", on_city},
        [SETTING_AWAY] = {"离席", on_away},
        [SETTING_THEME] = {"主题", on_settings_page},
        [SETTING_USAGE] = {"Token 用量", on_history_open},
        [SETTING_RADAR] = {"雷达", on_settings_page},
    };
    lv_obj_t *menu = ui->settings_menu = box(ui->settings, 0, 52, 480, 220, BG);
    lv_obj_set_style_bg_opa(menu, LV_OPA_TRANSP, 0);
    for (int i = 0; i < SETTING_COUNT; ++i) {
        ui_button_t *tile = &ui->settings_tiles[i];
        bool shortcut = i < SETTING_THEME;
        create_button(ui, tile, menu, 16 + (i % 3) * SETTING_STEP, shortcut ? 2 : 102,
                      SETTING_WIDTH, shortcut ? 92 : 52, &agent_font_16, items[i].label, items[i].open);
        lv_obj_add_event_cb(tile->body, on_setting_draw, LV_EVENT_DRAW_MAIN, ui);
        if (shortcut) lv_obj_align(tile->text, LV_ALIGN_BOTTOM_MID, 0, -8);
        else lv_obj_align(tile->text, LV_ALIGN_LEFT_MID, 39, BUTTON_TEXT_Y_OFFSET);
    }
    lv_obj_set_style_text_letter_space(ui->settings_tiles[SETTING_USAGE].text, -1, 0);
    ui->theme_name = label(ui->settings_tiles[SETTING_THEME].body, 0, 0, LV_SIZE_CONTENT,
                           &agent_font_16, MUTED, theme_names[ui->theme]);
    ui->radar_connection = label(ui->settings_tiles[SETTING_RADAR].body, 0, 0, LV_SIZE_CONTENT,
                                 &agent_font_16, MUTED, "离线");
    lv_obj_align(ui->theme_name, LV_ALIGN_RIGHT_MID, -26, BUTTON_TEXT_Y_OFFSET);
    lv_obj_align(ui->radar_connection, LV_ALIGN_RIGHT_MID, -26, BUTTON_TEXT_Y_OFFSET);

    ui->idle_divider = box(menu, 16, 162, 448, 1, EDGE);
    ui->idle_label = label(menu, 16, 180, 90, &agent_font_16, MUTED, "空闲时钟");
    for (size_t i = 0; i < IDLE_CHOICE_COUNT; ++i) {
        create_button(ui, &ui->idle_buttons[i], menu, 112 + (int)i * 90, 170, 82, 40,
                      &agent_font_16, idle_choices[i].label, on_idle_choice);
    }
    agent_ui_set_idle_seconds(ui, AGENT_CLOCK_DEFAULT_SECONDS);
}

static void on_theme_card_draw(lv_event_t *event)
{
    lv_obj_t *body = lv_event_get_target(event);
    lv_area_t a;
    lv_obj_get_coords(body, &a);
    const agent_theme_t *p = lv_event_get_user_data(event);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    int x = a.x1 + 6, y = a.y1 + 6;
    uint32_t grid = agent_theme_mix(p->grid, p->stage, 156);
    draw_segment(layer, &fill, p->stage, x, y, THEME_STAGE_WIDTH, 116);
    for (int i = 11; i < THEME_STAGE_WIDTH - 8; i += 18)
        draw_segment(layer, &fill, grid, x + i, y + 8, 1, 89);
    for (int i = 14; i < 96; i += 18)
        draw_segment(layer, &fill, grid, x + 8, y + i, THEME_STAGE_WIDTH - 16, 1);
    draw_segment(layer, &fill, p->grid, x + 14, y + 96, THEME_STAGE_WIDTH - 28, 2);
    if (!lv_obj_has_state(body, LV_STATE_CHECKED)) {
        draw_segment(layer, &fill, p->edge, x + 23, y + 164, 14, 8);
        draw_segment(layer, &fill, p->brand, x + 40, y + 164, 14, 8);
        draw_segment(layer, &fill, p->text, x + 57, y + 164, 14, 8);
    }
}

static void create_theme_page(agent_ui_t *ui)
{
    ui->theme_page = box(ui->settings, 0, 52, 480, 220, BG);
    lv_obj_set_style_bg_opa(ui->theme_page, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(ui->theme_page, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < AGENT_THEME_COUNT; ++i) {
        agent_theme_id_t id = (agent_theme_id_t)i;
        const agent_theme_t *palette = agent_theme_palette(id, AGENT_CODEX);
        theme_card_t *card = &ui->theme_cards[i];
        card->body = panel(ui->theme_page, 16 + i * (THEME_CARD_WIDTH + THEME_CARD_GAP), 6,
                           THEME_CARD_WIDTH, 198, palette->panel);
        clickable(card->body, on_theme, ui);
        lv_obj_add_event_cb(card->body, on_theme_card_draw, LV_EVENT_DRAW_MAIN, (void *)palette);
        set_style_color(card->body, LV_STYLE_BG_COLOR,
                        agent_theme_mix(palette->brand, palette->panel, 54), LV_STATE_PRESSED);
        create_theme_preview(ui, card->body, id, AGENT_CODEX);
        if (id == AGENT_THEME_DEFAULT) {
            create_theme_preview(ui, card->body, id, AGENT_CLAUDE);
            lv_obj_t *providers = label(card->body, 5, 107, THEME_STAGE_WIDTH, &agent_pixel_7,
                                        palette->muted, "CODEX / CLAUDE");
            lv_obj_set_style_text_align(providers, LV_TEXT_ALIGN_CENTER, 0);
        }
        card->name = label(card->body, 0, 0, LV_SIZE_CONTENT, &agent_font_24, palette->text, theme_names[i]);
        lv_obj_align(card->name, LV_ALIGN_TOP_MID, 0, 126);
        card->selected_text = label(card->body, 0, 0, LV_SIZE_CONTENT, &agent_font_16,
                                    agent_theme_mix(palette->brand, palette->text, 164), "已选");
        lv_obj_align(card->selected_text, LV_ALIGN_TOP_MID, 0, 162);
    }
}

static void create_settings(agent_ui_t *ui, lv_obj_t *parent)
{
    ui->settings = box(parent, 0, 0, 480, 272, BG);
    ui->settings_mark = box(ui->settings, 16, 16, 5, 20, EDGE);
    ui->settings_title = label(ui->settings, 30, 13, 130, &agent_font_24, TEXT, "设置");
    ui->settings_back = panel(ui->settings, 366, 8, 98, 36, PANEL);
    ui->settings_back_arrow = label(ui->settings_back, 0, 0, LV_SIZE_CONTENT, &agent_pixel_14, TEXT, "<");
    ui->settings_back_text = label(ui->settings_back, 0, 0, LV_SIZE_CONTENT, &agent_font_16, TEXT, "返回");
    lv_obj_align(ui->settings_back_text, LV_ALIGN_CENTER, 10, BUTTON_TEXT_Y_OFFSET);
    clickable(ui->settings_back, on_settings_back, ui);

    create_settings_menu(ui);
    settings_button(ui, ui->settings, &ui->hub_entry, 99, 8, 109, "问答", on_hub);
    create_sound_view(ui);
    create_theme_page(ui);
    create_token_history(ui, parent);
    create_radar_view(ui);
    settings_page(ui, ui->settings_menu);
    lv_obj_add_flag(ui->settings, LV_OBJ_FLAG_HIDDEN);
}

static bool history_differs(const agent_token_history_t *previous, const agent_token_history_t *current,
                            size_t count, size_t models)
{
    if (previous->available != current->available || previous->count != count || previous->model_count != models)
        return true;
    for (size_t i = 0; i < models; ++i)
        if (strcmp(previous->models[i], current->models[i])) return true;
    for (size_t i = 0; i < count; ++i) {
        if (memcmp(previous->days[i].tokens, current->days[i].tokens, models * sizeof(uint64_t)) ||
            strcmp(previous->days[i].date, current->days[i].date)) return true;
    }
    return false;
}

static void set_history_metric(lv_obj_t *value, uint64_t count, bool available, int width)
{
    char text[27] = "--";
    if (available) agent_format_compact_tokens(text, count, "km");
    const lv_font_t *font = &agent_font_16;
    if (lv_text_get_width(text, (uint32_t)strlen(text), font, 0) > width)
        font = &agent_pixel_7;
    if (lv_obj_get_style_text_font(value, LV_PART_MAIN) != font) {
        lv_obj_set_style_text_font(value, font, 0);
        lv_obj_set_style_text_letter_space(value, font == &agent_pixel_7 ? -1 : 0, 0);
    }
    set_text(value, text);
}

static void history_visible_model_name(char *visible, const agent_token_history_t *data, size_t choice)
{
    const char *name = choice ? data->models[choice - 1] : "全部模型";
    if (!*name) name = "未知模型";
    else if (!strcmp(name, "*")) name = "其他模型";
    agent_ui_display_text(visible, AGENT_TOKEN_MODEL_CAPACITY, name, session_title_font());
    for (char *p = visible; *p; ++p)
        if (*p == '\n') *p = ' ';
}

static void set_history_model_name(lv_obj_t *label_obj, const agent_token_history_t *data, size_t choice)
{
    char visible[AGENT_TOKEN_MODEL_CAPACITY];
    history_visible_model_name(visible, data, choice);
    set_text(label_obj, visible);
}

static void format_history_share(char text[16], uint64_t count, uint64_t total)
{
    if (!total) {
        strcpy(text, "--");
        return;
    }
    int share = history_scaled(count, total, 1000);
    if (share == 0 && count) strcpy(text, "<0.1%");
    else if (share == 1000 && count < total) strcpy(text, ">99.9%");
    else if (share % 10) snprintf(text, 16, "%d.%d%%", share / 10, share % 10);
    else snprintf(text, 16, "%d%%", share / 10);
}

static void create_history_option(agent_ui_t *ui, history_option_t *option, size_t rank)
{
    token_history_view_t *view = &ui->token_history;
    const agent_theme_t *theme = view->theme;
    lv_obj_t *row = panel(view->model_list, 4, HISTORY_OPTION_PAD + (int)rank * HISTORY_OPTION_STRIDE, 432,
                          HISTORY_OPTION_HEIGHT, theme->panel);
    option->body = row;
    clickable(row, on_history_pick, ui);
    option->key = box(row, 8, 15, 8, 8, theme->brand);
    const lv_font_t *font = session_title_font();
    option->name = label(row, 24, 7, 194, font, theme->text, "");
    lv_obj_set_height(option->name, lv_font_get_line_height(font));
    lv_label_set_long_mode(option->name, LV_LABEL_LONG_DOT);
    option->count = label(row, 226, 7, HISTORY_OPTION_VALUE_WIDTH, &agent_font_16, theme->text, "");
    lv_obj_set_style_text_align(option->count, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(option->count, LV_LABEL_LONG_CLIP);
    option->share = label(row, 358, 7, HISTORY_OPTION_SHARE_WIDTH, &agent_font_16, theme->muted, "");
    lv_obj_set_style_text_align(option->share, LV_TEXT_ALIGN_RIGHT, 0);
}

/* Back the whole scroll range with eight reusable rows. Keep the rank-to-slot
 * mapping stable while dragging so only newly exposed rows need formatting. */
static void bind_history_window(agent_ui_t *ui, bool refresh)
{
    token_history_view_t *view = &ui->token_history;
    size_t count = view->displayed.model_count + 1;
    size_t slots = LV_MIN(count, HISTORY_OPTION_SLOTS);
    int32_t y = lv_obj_get_scroll_y(view->model_list);
    size_t first = (size_t)LV_MAX(0, y / HISTORY_OPTION_STRIDE - 1);
    if (first > count - slots) first = count - slots;
    if (!refresh && first == view->first_option) return;
    view->first_option = first;
    const agent_theme_t *theme = view->theme;
    uint32_t selected_bg = agent_theme_mix(theme->brand, theme->panel, 48);
    uint32_t pressed = agent_theme_mix(theme->brand, theme->panel, 78);
    for (size_t rank = first; rank < first + slots; ++rank) {
        history_option_t *option = &view->options[rank % HISTORY_OPTION_SLOTS];
        if (!refresh && option->body && option->rank == rank) continue;
        if (!option->body) create_history_option(ui, option, rank);
        else if (option->rank != rank) lv_obj_set_y(option->body, HISTORY_OPTION_PAD + (int)rank * HISTORY_OPTION_STRIDE);
        option->rank = rank;
        size_t choice = rank ? view->model_order[rank - 1] + 1 : 0;
        bool active = choice == view->choice;
        uint64_t total = choice ? view->model_totals[choice - 1] : view->total;
        set_visible(option->body, true);
        lv_obj_set_user_data(option->body, (void *)(uintptr_t)choice);
        set_bg(option->body, active ? selected_bg : theme->panel);
        border(option->body, active ? theme->brand : theme->edge);
        set_style_color(option->body, LV_STYLE_BG_COLOR, pressed, LV_STATE_PRESSED);
        set_bg(option->key, choice ? history_model_color(view, choice - 1) : theme->brand);
        set_color(option->name, theme->text);
        set_color(option->count, theme->text);
        set_color(option->share, theme->muted);
        set_history_model_name(option->name, &view->displayed, choice);
        set_history_metric(option->count, total, true, HISTORY_OPTION_VALUE_WIDTH);
        char share_text[16];
        format_history_share(share_text, total, view->total);
        set_text(option->share, share_text);
    }
    for (size_t i = slots; i < HISTORY_OPTION_SLOTS && view->options[i].body; ++i)
        set_visible(view->options[i].body, false);
}

static void on_history_list(lv_event_t *event)
{
    agent_ui_t *ui = lv_event_get_user_data(event);
    token_history_view_t *view = &ui->token_history;
    if (lv_event_get_code(event) == LV_EVENT_GET_SELF_SIZE) {
        lv_point_t *size = lv_event_get_param(event);
        size->y = 2 * HISTORY_OPTION_PAD + HISTORY_OPTION_HEIGHT +
                  (int32_t)view->displayed.model_count * HISTORY_OPTION_STRIDE;
    } else if (!lv_obj_has_flag(view->model_list, LV_OBJ_FLAG_HIDDEN)) {
        bind_history_window(ui, false);
    }
}

static void update_history_picker(agent_ui_t *ui, bool reveal_selected)
{
    token_history_view_t *view = &ui->token_history;
    lv_obj_t *list = view->model_list;
    if (view->picker_dirty) {
        view->picker_dirty = false;
        bind_history_window(ui, true);
        lv_obj_update_layout(list);
        lv_obj_readjust_scroll(list, LV_ANIM_OFF);
    }
    if (!reveal_selected) return;
    size_t rank = 0;
    if (view->choice) {
        for (size_t i = 0; i < view->displayed.model_count; ++i)
            if (view->model_order[i] + 1 == view->choice) { rank = i + 1; break; }
    }
    int32_t top = (int32_t)rank * HISTORY_OPTION_STRIDE;
    int32_t offset = lv_obj_get_scroll_y(list);
    int32_t bottom = top + HISTORY_OPTION_HEIGHT + 2 * HISTORY_OPTION_PAD - lv_obj_get_content_height(list);
    if (offset > top) lv_obj_scroll_to_y(list, top, LV_ANIM_OFF);
    else if (offset < bottom) lv_obj_scroll_to_y(list, bottom, LV_ANIM_OFF);
}

static void update_history_plot(token_history_view_t *view)
{
    for (unsigned i = 0; i < 3; ++i) {
        char text[27];
        uint64_t level = i == 0 ? view->peak : i == 1 ? view->peak / 2 : 0;
        agent_format_compact_tokens(text, level, "kmbtpe");
        const lv_font_t *font = lv_text_get_width(text, (uint32_t)strlen(text), &agent_font_16, 0) <= HISTORY_SCALE_WIDTH
                                ? &agent_font_16 : &agent_pixel_7;
        lv_obj_set_style_text_font(view->scale[i], font, 0);
        int center_y = HISTORY_PLOT_Y + (int)i * HISTORY_PLOT_HEIGHT / 2;
        lv_obj_set_y(view->scale[i], center_y - font->line_height / 2);
        set_text(view->scale[i], text);
        set_visible(view->scale[i], i != 1 || view->peak > 1);
    }
    size_t ticks = view->day_count <= HISTORY_TICK_COUNT ? view->day_count : 5;
    for (size_t i = 0; i < HISTORY_TICK_COUNT; ++i) {
        lv_obj_t *tick = view->dates[i];
        set_visible(tick, i < ticks);
        if (i < ticks) {
            size_t day = ticks == 1 ? 0 : i * (view->day_count - 1) / (ticks - 1);
            int center = HISTORY_PLOT_X + history_day_center(day, view->day_count);
            lv_obj_set_x(tick, center - HISTORY_DATE_WIDTH / 2);
            set_text(tick, view->displayed.days[view->first_day + day].date + 5);
        }
    }
    lv_obj_invalidate(view->bars);
}

static void update_history_legend(token_history_view_t *view)
{
    for (unsigned i = 0; i < 2; ++i) {
        size_t model = view->model_order[i];
        bool visible = !view->choice && !view->day_focus && i < view->displayed.model_count && view->model_totals[model];
        set_visible(view->legend_buttons[i], visible);
        if (visible) {
            lv_obj_set_user_data(view->legend_buttons[i], (void *)(uintptr_t)(model + 1));
            set_bg(view->legend_keys[i], history_model_color(view, model));
            set_history_model_name(view->legend_names[i], &view->displayed, model + 1);
        }
    }
}

static void rank_history_models(token_history_view_t *view)
{
    for (size_t model = 0; model < view->displayed.model_count; ++model) {
        uint64_t total = view->model_totals[model];
        size_t rank = model;
        while (rank > 0) {
            size_t before = view->model_order[rank - 1];
            if (view->model_totals[before] > total ||
                (view->model_totals[before] == total &&
                 strcmp(view->displayed.models[before], view->displayed.models[model]) <= 0))
                break;
            view->model_order[rank] = before;
            --rank;
        }
        view->model_order[rank] = model;
    }
}

static void update_history_totals(token_history_view_t *view)
{
    view->total = 0;
    view->peak = 0;
    memset(view->model_totals, 0, sizeof(view->model_totals));
    for (size_t day = 0; day < view->day_count; ++day) {
        const agent_token_day_t *record = &view->displayed.days[view->first_day + day];
        uint64_t total = 0;
        for (size_t i = 0; i < view->displayed.model_count; ++i) {
            view->model_totals[i] += record->tokens[i];
            total += record->tokens[i];
        }
        view->total += total;
        view->day_totals[day] = view->choice ? record->tokens[view->choice - 1] : total;
        if (view->day_totals[day] > view->peak) view->peak = view->day_totals[day];
    }
    rank_history_models(view);
}

static void update_history_summary(token_history_view_t *view)
{
    bool available = view->displayed.available;
    const agent_token_day_t *day = history_focused_record(view);
    uint64_t scope_total = day ? history_model_sum(view, day->tokens) : view->total;
    const uint64_t *usage = day ? day->tokens : view->model_totals;
    uint64_t total = view->choice ? usage[view->choice - 1] : scope_total;
    set_history_model_name(view->model_name, &view->displayed, view->choice);
    set_bg(view->model_key, view->choice ? history_model_color(view, view->choice - 1) : view->theme->brand);
    set_visible(view->selector_arrow, view->displayed.model_count != 0);
    set_text(view->total_title, day ? "当日用量" : "合计");
    lv_obj_set_x(view->total_value, day ? 87 : 55);
    set_history_metric(view->total_value, total, available, HISTORY_METRIC_WIDTH);
    set_visible(view->day_reset.body, day != NULL);
    set_visible(view->extra_title, day == NULL);
    set_visible(view->extra_value, day == NULL);
    set_text(view->extra_title, view->choice ? "占比" : "模型数");
    char extra[16] = "--";
    if (view->choice) {
        format_history_share(extra, total, view->total);
    } else if (!view->choice && available) {
        snprintf(extra, sizeof(extra), "%u", (unsigned)view->displayed.model_count);
    }
    set_text(view->extra_value, extra);
    set_visible(view->share, scope_total != 0);
    lv_obj_invalidate(view->share);
}

static void update_history_day_header(token_history_view_t *view)
{
    const agent_token_day_t *day = history_focused_record(view);
    set_text(view->chart_title, day ? day->date : "每日用量");
    set_color(view->chart_title, day ? agent_theme_mix(view->theme->brand, view->theme->text, 160) : view->theme->text);

    size_t top[2] = {0};
    uint64_t totals[2] = {0};
    if (day && !view->choice) {
        for (size_t i = 0; i < view->displayed.model_count; ++i) {
            uint64_t total = day->tokens[i];
            if (total > totals[0]) {
                top[1] = top[0];
                totals[1] = totals[0];
                top[0] = i;
                totals[0] = total;
            } else if (total > totals[1]) {
                top[1] = i;
                totals[1] = total;
            }
        }
    }

    char names[2][AGENT_TOKEN_MODEL_CAPACITY];
    int name_widths[2], value_widths[2];
    const int name_offset = 12, value_gap = 4, group_gap = 8;
    const int group_padding = name_offset + value_gap;
    unsigned count = 0;
    int combined = 0;
    for (unsigned i = 0; i < 2 && totals[i]; ++i) {
        char value[27];
        history_visible_model_name(names[i], &view->displayed, top[i] + 1);
        agent_format_compact_tokens(value, totals[i], "km");
        name_widths[i] = lv_text_get_width(names[i], (uint32_t)strlen(names[i]), session_title_font(), 0) + 2;
        value_widths[i] = lv_text_get_width(value, (uint32_t)strlen(value), &agent_font_16, 0) + 2;
        combined += group_padding + name_widths[i] + value_widths[i];
        ++count;
    }
    if (count == 2 && combined + group_gap > HISTORY_DAY_RIGHT - HISTORY_DAY_LEFT) count = 1;
    int x = HISTORY_DAY_LEFT;
    for (unsigned i = 0; i < 2; ++i) {
        set_visible(view->day_keys[i], i < count);
        set_visible(view->day_names[i], i < count);
        set_visible(view->day_values[i], i < count);
        if (i >= count) continue;
        int name_width = HISTORY_DAY_RIGHT - x - value_widths[i] - group_padding;
        if (name_width > name_widths[i]) name_width = name_widths[i];
        lv_obj_set_x(view->day_keys[i], x);
        set_bg(view->day_keys[i], history_model_color(view, top[i]));
        lv_obj_set_x(view->day_names[i], x + name_offset);
        lv_obj_set_width(view->day_names[i], name_width);
        set_text(view->day_names[i], names[i]);
        lv_obj_set_x(view->day_values[i], x + group_padding + name_width);
        lv_obj_set_width(view->day_values[i], value_widths[i]);
        set_history_metric(view->day_values[i], totals[i], true, value_widths[i]);
        x += group_padding + name_width + value_widths[i] + group_gap;
    }
}

static void update_history_focus(token_history_view_t *view)
{
    update_history_summary(view);
    update_history_legend(view);
    update_history_day_header(view);
    lv_obj_invalidate(view->bars);
}

static void select_history_day(token_history_view_t *view, size_t day)
{
    if (day == view->day_focus) return;
    view->day_focus = day;
    if (day) memcpy(view->day_date, history_focused_record(view)->date, sizeof(view->day_date));
    else view->day_date[0] = '\0';
    update_history_focus(view);
}

static void restore_history_day(token_history_view_t *view)
{
    view->day_focus = 0;
    if (!view->day_date[0]) return;
    for (size_t i = 0; i < view->day_count; ++i) {
        if (strcmp(view->day_date, view->displayed.days[view->first_day + i].date)) continue;
        view->day_focus = i + 1;
        return;
    }
    view->day_date[0] = '\0';
}

static bool history_picker_in_use(const token_history_view_t *view)
{
    if (lv_obj_is_scrolling(view->model_list) || lv_obj_has_state(view->model_list, LV_STATE_PRESSED)) return true;
    for (size_t i = 0; i < HISTORY_OPTION_SLOTS; ++i) {
        lv_obj_t *row = view->options[i].body;
        if (row && lv_obj_has_state(row, LV_STATE_PRESSED)) return true;
    }
    return false;
}

static void refresh_token_history(agent_ui_t *ui, bool force)
{
    token_history_view_t *view = &ui->token_history;
    const agent_token_history_t *data = &ui->model->token_history;
    size_t count = data->available ? data->count : 0;
    size_t models = data->available ? data->model_count : 0;
    if (count > AGENT_TOKEN_HISTORY_DAYS) count = AGENT_TOKEN_HISTORY_DAYS;
    if (models > AGENT_TOKEN_HISTORY_MODELS) models = AGENT_TOKEN_HISTORY_MODELS;
    bool picker_open = !lv_obj_has_flag(view->model_list, LV_OBJ_FLAG_HIDDEN);
    bool changed = history_differs(&view->displayed, data, count, models);
    if (!force && picker_open && (changed || view->picker_dirty) && history_picker_in_use(view)) return;
    if (!force && !changed) {
        if (picker_open && view->picker_dirty) update_history_picker(ui, false);
        return;
    }
    if (changed) {
        if (view->choice) {
            const char *selected = view->displayed.models[view->choice - 1];
            view->choice = 0;
            for (size_t i = 0; i < models; ++i) {
                if (strcmp(selected, data->models[i])) continue;
                view->choice = i + 1;
                break;
            }
        }
        view->displayed = *data;
        view->displayed.count = count;
        view->displayed.model_count = models;
    }
    for (unsigned i = 0; i < HISTORY_PERIOD_COUNT; ++i) {
        if (i == view->period) lv_obj_add_state(view->periods[i].body, LV_STATE_CHECKED);
        else lv_obj_remove_state(view->periods[i].body, LV_STATE_CHECKED);
    }
    size_t period = history_periods[view->period];
    view->day_count = count < period ? count : period;
    view->first_day = count - view->day_count;
    restore_history_day(view);
    update_history_totals(view);
    update_history_focus(view);
    set_visible(view->plot, view->peak != 0);
    set_visible(view->empty, view->peak == 0);
    if (view->peak) update_history_plot(view);
    else set_text(view->empty, data->available ? "这段时间暂无用量" : "等待用量数据");
    view->picker_dirty = true;
    if (picker_open) {
        if (models) update_history_picker(ui, false);
        else set_history_picker_visible(view, false);
    }
}

static void draw_usage_bar(lv_event_t *event)
{
    const agent_ui_t *ui = lv_event_get_user_data(event);
    lv_area_t area;
    lv_obj_get_coords(ui->usage_entry, &area);
    if (lv_area_get_width(&area) == USAGE_WAIT_WIDTH) return;
    desk_draw_meter(lv_event_get_layer(event), area.x1 + 47, area.y1 + 6, true,
                    ui->usage_percent, ui->usage_fill, ui->usage_track);
}

static void create_view_entries(agent_ui_t *ui)
{
    ui->usage_entry = box(ui->hero, 443 - USAGE_WIDTH, 3, USAGE_WIDTH, 24, PANEL);
    lv_obj_set_style_radius(ui->usage_entry, 4, 0);
    ui->usage_label = label(ui->usage_entry, 5, 4, 38, &agent_font_12, MUTED, "上下文");
    ui->usage_value = label(ui->usage_entry, 107, 1, 52, &agent_font_16, MUTED, "");
    lv_obj_set_style_text_align(ui->usage_value, LV_TEXT_ALIGN_CENTER, 0);
    ui->usage_arrow = label(ui->usage_entry, 114, 6, 12, &agent_pixel_14, MUTED, ">");
    lv_obj_align(ui->usage_arrow, LV_ALIGN_RIGHT_MID, -2, 0);
    clickable(ui->usage_entry, on_context, ui);
    lv_obj_add_flag(ui->usage_entry, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_ext_click_area(ui->usage_entry, 4);
    set_visible(ui->usage_entry, false);
    lv_obj_add_event_cb(ui->usage_entry, draw_usage_bar, LV_EVENT_DRAW_MAIN, ui);
    /* The leftmost thought bubble starts at x=41 in the hero stage. */
    ui->team_badge = box(ui->stage, 2, 2, 38, 18, PANEL);
    lv_obj_set_style_radius(ui->team_badge, 4, 0);
    ui->team_text = label(ui->team_badge, 0, 0, LV_SIZE_CONTENT, &agent_font_12, TEXT, "");
    lv_obj_center(ui->team_text);
    set_visible(ui->team_badge, false);
}

agent_ui_t *agent_ui_create(lv_obj_t *parent, agent_model_t *model)
{
    agent_ui_t *ui = lv_malloc_zeroed(sizeof(*ui));
    if (!ui) return NULL;
    ui->model = model;
    ui->log_window = DESK_LOG_WINDOW_DEFAULT;
    ui->last_state = -1;
    ui->last_provider = -1;
    ui->show_initial_selection = model->selected != 0;
    ui->last_frame = UINT64_MAX;
    ui->root = box(parent, 0, 0, 480, 272, BG);
    static const int widths[JUMP_COUNT] = {46, 58, 46};
    int left = 10;
    for (size_t i = 0; i < JUMP_COUNT; ++i) {
        ui_button_t *jump = &ui->jumps[i];
        jump->body = panel(ui->root, left, 6, widths[i], SESSION_HEADER_HEIGHT, PANEL);
        jump->text = label(jump->body, 0, 0, LV_SIZE_CONTENT, &agent_font_12, TEXT, "");
        lv_obj_center(jump->text);
        lv_obj_set_ext_click_area(jump->body, 2);
        clickable(jump->body, on_jump, ui);
        left += widths[i] + 3;
    }
    ui->offline_filter = panel(ui->root, 170, 6, 76, 26, PANEL);
    lv_obj_set_style_radius(ui->offline_filter, 9, 0);
    lv_obj_set_ext_click_area(ui->offline_filter, 4);
    lv_obj_add_flag(ui->offline_filter, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_CHECKABLE);
    lv_obj_add_event_cb(ui->offline_filter, on_filter, LV_EVENT_VALUE_CHANGED, ui);
    ui->offline_filter_thumb = box(ui->offline_filter, 0, 0, 16, 16, TEXT);
    lv_obj_set_style_radius(ui->offline_filter_thumb, 5, 0);
    ui->offline_filter_text = label(ui->offline_filter, 0, 0, 50, &agent_font_12, TEXT, "");
    lv_obj_set_style_text_align(ui->offline_filter_text, LV_TEXT_ALIGN_CENTER, 0);
    update_filter_switch(ui);

    ui->session_summary = panel(ui->root, 252, 6, SESSION_COUNT_WIDTH, SESSION_HEADER_HEIGHT, PANEL);
    ui->sessions = label(ui->session_summary, 2, 0, SESSION_COUNT_WIDTH - 4, &agent_font_12, TEXT, "");
    lv_obj_set_style_text_align(ui->sessions, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui->sessions, LV_ALIGN_LEFT_MID, 2, 0);
    ui->pager = box(ui->session_summary, SESSION_COUNT_WIDTH - 2, 0,
                    SESSION_PAGER_WIDTH, SESSION_HEADER_HEIGHT - 2, BG);
    lv_obj_set_style_bg_opa(ui->pager, LV_OPA_TRANSP, 0);
    ui->page_divider = box(ui->pager, 0, 5, 1, 14, EDGE);
    ui->page_prev = box(ui->pager, 1, 0, 14, SESSION_HEADER_HEIGHT - 2, PANEL);
    ui->page_next = box(ui->pager, 49, 0, 15, SESSION_HEADER_HEIGHT - 2, PANEL);
    lv_obj_set_style_bg_opa(ui->page_prev, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(ui->page_next, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(ui->page_prev, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ui->page_next, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(ui->page_prev, 4);
    lv_obj_set_ext_click_area(ui->page_next, 4);
    ui->prev_arrow = label(ui->page_prev, 0, 0, 14, &agent_font_12, TEXT, "<");
    ui->next_arrow = label(ui->page_next, 0, 0, 15, &agent_font_12, TEXT, ">");
    lv_obj_set_style_text_align(ui->prev_arrow, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(ui->next_arrow, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(ui->prev_arrow);
    lv_obj_center(ui->next_arrow);
    clickable(ui->page_prev, on_page, ui);
    clickable(ui->page_next, on_page, ui);
    ui->page_index = label(ui->pager, 15, 0, 34, &agent_font_12, TEXT, "");
    lv_obj_set_style_text_align(ui->page_index, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui->page_index, LV_ALIGN_LEFT_MID, 15, 0);

    lv_obj_t *connection_status = box(ui->root, 383, 6, 45, SESSION_HEADER_HEIGHT, BG);
    lv_obj_set_style_bg_opa(connection_status, LV_OPA_TRANSP, 0);
    ui->connection_dot = box(connection_status, 0, 0, 5, 5, CONNECTED);
    lv_obj_set_style_radius(ui->connection_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_align(ui->connection_dot, LV_ALIGN_LEFT_MID, 0, 0);
    ui->connection = label(connection_status, 0, 0, LV_SIZE_CONTENT, &agent_font_12, CONNECTED, "已连接");
    lv_obj_align(ui->connection, LV_ALIGN_RIGHT_MID, 0, 0);
    ui->settings_button = panel(ui->root, 433, 6, 35, 26, PANEL);
    lv_obj_set_ext_click_area(ui->settings_button, 4);
    ui->settings_icon = label(ui->settings_button, 0, 0, 33, LV_FONT_DEFAULT, TEXT, LV_SYMBOL_SETTINGS);
    lv_obj_set_style_text_align(ui->settings_icon, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(ui->settings_icon);
    clickable(ui->settings_button, on_settings_open, ui);
    ui->hub_dot = box(ui->settings_button, 23, 2, 7, 7, 0xFFB46D);
    lv_obj_set_style_radius(ui->hub_dot, LV_RADIUS_CIRCLE, 0);
    set_visible(ui->hub_dot, false);

    ui->hero = panel(ui->root, 12, 38, 456, 140, PANEL);
    lv_obj_add_flag(ui->hero, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui->hero, on_card_swipe, LV_EVENT_PRESSED, ui);
    lv_obj_add_event_cb(ui->hero, on_card_swipe, LV_EVENT_PRESSING, ui);
    ui->stage = box(ui->hero, 4, 4, 130, 130, PANEL);
    lv_obj_set_style_radius(ui->stage, 4, 0);
    for (int i = 0; i < STAGE_GRID_COLUMNS; ++i)
        ui->stage_grid[i] = box(ui->stage, 11 + i * 18, 13, 1, 105, EDGE);
    for (int i = 0; i < STAGE_GRID_ROWS; ++i)
        ui->stage_grid[STAGE_GRID_COLUMNS + i] = box(ui->stage, 11, 22 + i * 18, 109, 1, EDGE);
    ui->stage_floor = box(ui->stage, 38, 123, 54, 2, EDGE);
    ui->robot = lv_canvas_create(ui->stage);
    lv_canvas_set_buffer(ui->robot, ui->sprites.desk.pixels, AGENT_PIXEL_WIDTH,
                         AGENT_PIXEL_HEIGHT, LV_COLOR_FORMAT_ARGB8888);
    lv_obj_set_pos(ui->robot, 17, 5);
    lv_obj_remove_flag(ui->robot, LV_OBJ_FLAG_CLICKABLE);
    clickable(ui->stage, on_open, ui);
    lv_obj_add_flag(ui->stage, LV_OBJ_FLAG_EVENT_BUBBLE);

    ui->context = label(ui->hero, 149, 5, HERO_CONTEXT_WIDTH, session_title_font(), MUTED, "");
    ui->demo_mode = label(ui->hero, 343, 5, 100, &agent_font_16, MUTED, "");
    lv_obj_set_style_text_align(ui->demo_mode, LV_TEXT_ALIGN_RIGHT, 0);
    ui->title = label(ui->hero, 149, 34, 169, &agent_font_24, TEXT, "");
    ui->clock_rule = box(ui->hero, 324, 32, 1, 34, EDGE);
    ui->clock_label = label(ui->hero, 332, 28, 111, &agent_font_16, MUTED, "");
    ui->elapsed = label(ui->hero, 332, 53, 111, &agent_pixel_14, TEXT, "");
    lv_obj_set_style_text_align(ui->clock_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_align(ui->elapsed, LV_TEXT_ALIGN_RIGHT, 0);
    ui->action_button = panel(ui->hero, 149, 79, 294, 53, BG);
    ui->action_details = label(ui->action_button, 226, 4, 39, &agent_font_16, TEXT, "详情");
    lv_obj_set_style_text_align(ui->action_details, LV_TEXT_ALIGN_RIGHT, 0);
    ui->action_arrow = label(ui->action_button, 272, 9, 12, &agent_pixel_14, TEXT, ">");
    ui->action = label(ui->action_button, 10, 4, ACTION_WIDTH, &agent_font_16, TEXT, "");
    ui->preview = label(ui->action_button, 10, 26, PREVIEW_WIDTH, session_title_font(), MUTED, "");
    ui->action_mark = box(ui->action_button, 0, 7, 3, 37, TEXT);
    lv_obj_set_style_radius(ui->action_mark, 1, 0);
    clickable(ui->action_button, on_action_open, ui);
    lv_obj_add_flag(ui->action_button, LV_OBJ_FLAG_EVENT_BUBBLE);

    lv_obj_t *card_strip = box(ui->root, 12, 184, 456, SESSION_CARD_HEIGHT, BG);
    lv_obj_set_style_bg_opa(card_strip, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(card_strip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(card_strip, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card_strip, on_card_swipe, LV_EVENT_PRESSED, ui);
    lv_obj_add_event_cb(card_strip, on_card_swipe, LV_EVENT_PRESSING, ui);

    for (size_t i = 0; i < AGENT_SESSION_COUNT; ++i) {
        int x = (int)i * 154;
        session_card_t *card = &ui->cards[i];
        card->body = panel(card_strip, x, 0, 148, SESSION_CARD_HEIGHT, PANEL);
        card->provider = label(card->body, 9, 9, SESSION_NAME_WIDTH, &agent_pixel_7, MUTED, "");
        card->indicator = box(card->body, 118, 9, 19, 5, TEXT);
        lv_obj_set_style_radius(card->indicator, 2, 0);
        card->name = label(card->body, 9, 23, SESSION_NAME_WIDTH, session_title_font(), TEXT, "");
        card->state = label(card->body, 9, 51, 56, &agent_font_16, TEXT, "");
        card->elapsed = label(card->body, 66, 51, 71, &agent_font_16, MUTED, "");
        lv_obj_set_style_text_align(card->elapsed, LV_TEXT_ALIGN_RIGHT, 0);
        clickable(card->body, on_card, ui);
        lv_obj_add_flag(card->body, LV_OBJ_FLAG_EVENT_BUBBLE);
    }

    ui->shortcut_panel = panel(ui->root, 12, 184, 148, SESSION_CARD_HEIGHT, PANEL);
    ui->shortcut_caption = label(ui->shortcut_panel, 9, 9, SESSION_NAME_WIDTH, &agent_pixel_7, MUTED, "CLAUDE CODE");
    ui->shortcut_title = label(ui->shortcut_panel, 9, 23, SESSION_NAME_WIDTH, &agent_font_16, TEXT, "");
    ui->shortcut_arrow = label(ui->shortcut_panel, 124, 28, 14, &agent_pixel_14, TEXT, ">");
    ui->shortcut_value = label(ui->shortcut_panel, 9, 51, SESSION_NAME_WIDTH, session_title_font(), MUTED, "");
    clickable(ui->shortcut_panel, on_shortcut_open, ui);

    ui->recent_panel = panel(ui->root, 166, 184, 302, SESSION_CARD_HEIGHT, PANEL);
    ui->recent_heading = label(ui->recent_panel, 10, 3, 254, &agent_font_16, TEXT, "工具记录");
    ui->recent_arrow = label(ui->recent_panel, 279, 8, 14, &agent_pixel_14, TEXT, ">");
    for (int i = 0; i < 2; ++i) {
        ui->recent_tools[i] = label(ui->recent_panel, 10, 28 + i * 23, 73, &agent_font_16, TEXT, "");
        ui->recent_previews[i] = label(ui->recent_panel, 89, 28 + i * 23, 201, session_title_font(), MUTED, "");
        ui->recent_results[i] = label(ui->recent_panel, 273, 30 + i * 23, 17, LV_FONT_DEFAULT, TEXT, "");
        lv_obj_set_style_text_align(ui->recent_results[i], LV_TEXT_ALIGN_CENTER, 0);
    }
    clickable(ui->recent_panel, on_recent_open, ui);
    /* Opaque full-screen sheet. Hidden dashboard animations need no compositing. */
    ui->overlay = box(ui->root, 0, 0, 480, 272, BG);
    lv_obj_add_flag(ui->overlay, LV_OBJ_FLAG_CLICKABLE);
    ui->dialog_title = label(ui->overlay, 15, 8, 190, &agent_font_24, TEXT, "会话详情");
    create_button(ui, &ui->call_tab, ui->overlay, 14, 7, 104, 36, &agent_font_16, "调用详情", on_detail_tab);
    create_button(ui, &ui->tools_tab, ui->overlay, 126, 7, 104, 36, &agent_font_16, "工具记录", on_detail_tab);
    create_button(ui, &ui->files_tab, ui->overlay, 238, 7, 122, 36, &agent_font_16, "改动文件", on_detail_tab);
    ui->modal_close = panel(ui->overlay, 378, 7, 88, 38, PANEL);
    lv_obj_set_ext_click_area(ui->modal_close, 3);
    ui->modal_close_text = label(ui->modal_close, 0, 0, LV_SIZE_CONTENT, &agent_font_16, TEXT, "关闭");
    lv_obj_align(ui->modal_close_text, LV_ALIGN_CENTER, 0, BUTTON_TEXT_Y_OFFSET);
    clickable(ui->modal_close, on_close, ui);
    ui->modal_context = label(ui->overlay, 16, 46, DIALOG_CONTEXT_WIDTH, session_title_font(), MUTED, "");
    ui->modal_count = label(ui->overlay, 245, 46, 219, &agent_font_16, MUTED, "");
    lv_obj_set_style_text_align(ui->modal_count, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_t *scroll = panel(ui->overlay, 14, 71, 452, 188, PANEL);
    ui->modal_scroll = scroll;
    lv_obj_add_flag(scroll, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(scroll, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_all(scroll, 11, 0);
    lv_obj_set_style_bg_opa(scroll, LV_OPA_60, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_all(scroll, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(scroll, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(scroll, LV_RADIUS_CIRCLE, LV_PART_SCROLLBAR);
    lv_obj_set_flex_flow(scroll, LV_FLEX_FLOW_COLUMN);
    for (size_t i = 0; i < DETAIL_ROW_COUNT; ++i) {
        detail_row_t *row = &ui->rows[i];
        row->heading = box(scroll, 0, 0, DETAIL_ROW_WIDTH, 22, PANEL);
        lv_obj_set_style_bg_opa(row->heading, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(row->heading, LV_OPA_COVER, LV_STATE_PRESSED);
        clickable(row->heading, on_tool_row, ui);
        lv_obj_add_event_cb(row->heading, on_tool_row, LV_EVENT_PRESSED, ui);
        row->name = label(row->heading, 0, 0, DETAIL_ROW_WIDTH, session_title_font(), MUTED, "");
        lv_obj_align(row->name, LV_ALIGN_LEFT_MID, 0, 0);
        lv_label_set_long_mode(row->name, LV_LABEL_LONG_DOT);
        row->summary = label(row->heading, 0, 0, 1, session_title_font(), MUTED, "");
        lv_obj_align(row->summary, LV_ALIGN_LEFT_MID, 120, 0);
        row->arrow = label(row->heading, 0, 0, 12, &agent_pixel_14, TEXT, ">");
        lv_obj_align(row->arrow, LV_ALIGN_RIGHT_MID, 0, 0);
        row->outcome = label(row->heading, DETAIL_ROW_WIDTH - 146, 0, 146, &agent_font_16, TEXT, "");
        lv_obj_set_style_text_align(row->outcome, LV_TEXT_ALIGN_RIGHT, 0);
        row->preview = label(scroll, 0, 0, DETAIL_ROW_WIDTH, session_title_font(), TEXT, "");
        lv_obj_set_style_text_line_space(row->preview, 5, 0);
        lv_obj_set_style_pad_bottom(row->preview, 6, 0);
    }
    lv_obj_add_flag(ui->overlay, LV_OBJ_FLAG_HIDDEN);
    create_view_entries(ui);
    create_interaction_view(ui);
    create_settings(ui, parent);
    create_clock(ui, parent);
    desk_host_t host = {session_title_font(), model, &ui->sprites.views, ui, view_request, leave_view, &ui->log_window};
    ui->views = desk_views_create(parent, &host);
    if (!ui->views) {
        agent_ui_destroy(ui);
        return NULL;
    }
    update_dashboard(ui, 0, false);
    return ui;
}

typedef enum { CARD_RUNNING, CARD_ONLINE, CARD_DONE, CARD_OFFLINE, CARD_EMPTY } card_priority_t;

static card_priority_t card_priority(const agent_ui_t *ui, const agent_session_t *session)
{
    /* The bridge reserves provider slots before a real CLI session appears. */
    if (!strncmp(session->session_id, "offline-", 8)) return CARD_EMPTY;
    if (!session->connected || session->state == AGENT_OFFLINE) return CARD_OFFLINE;
    if (agent_session_running(session) || session_interaction(ui, session)) return CARD_RUNNING;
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
        priorities[i] = card_priority(ui, session);
        if (session->session_id[0] && priorities[i] != CARD_EMPTY) ++ui->session_total;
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

static void update_session_jumps(agent_ui_t *ui, const agent_theme_t *theme)
{
    static const char *const labels[JUMP_COUNT] = {"运行", "待确认", "出错"};
    static const agent_state_t states[JUMP_COUNT] = {AGENT_WORKING, AGENT_WAITING, AGENT_ERROR};
    unsigned counts[JUMP_COUNT] = {0};
    for (size_t i = 0; i < ui->visible_count; ++i) {
        session_jump_t jump = session_jump(ui, &ui->model->sessions[ui->visible_indices[i]]);
        if (jump != JUMP_COUNT) ++counts[jump];
    }
    for (size_t i = 0; i < JUMP_COUNT; ++i) {
        ui_button_t *jump = &ui->jumps[i];
        if (theme == ui->jump_theme && ui->jump_counts[i] == counts[i]) continue;
        ui->jump_counts[i] = counts[i];
        char text[24];
        snprintf(text, sizeof(text), "%s %u", labels[i], counts[i]);
        set_text(jump->text, text);
        uint32_t tint = agent_theme_palette_state_color(theme, states[i]);
        set_color(jump->text, counts[i] ? agent_theme_mix(tint, theme->text, 174) : theme->muted);
        set_bg(jump->body, counts[i] ? agent_theme_mix(tint, theme->panel, 32) : theme->background);
        border(jump->body, counts[i] ? agent_theme_mix(tint, theme->panel, 124) : theme->background);
        set_style_color(jump->body, LV_STYLE_BG_COLOR, agent_theme_mix(tint, theme->panel, 85), LV_STATE_PRESSED);
        lv_obj_set_state(jump->body, LV_STATE_DISABLED, !counts[i]);
    }
    ui->jump_theme = theme;
}

static bool file_tool(const char *tool)
{
    return !strcmp(tool, "Read") || !strcmp(tool, "Edit") || !strcmp(tool, "Write") ||
           !strcmp(tool, "MultiEdit") || !strcmp(tool, "NotebookEdit");
}

/* Keep the file name visible even for absolute CLI paths. The detail view
 * always keeps the original, sanitized preview. */
static void fit_tool_preview(char *out, size_t capacity, const char *tool, const char *text, int width)
{
    const lv_font_t *font = session_title_font();
    if (file_tool(tool) && !strchr(text, '\n')) {
        const char *file = text, *parent = text;
        for (const char *p = text; *p; ++p) {
            if ((*p == '/' || *p == '\\') && p[1]) {
                parent = file;
                file = p + 1;
            }
        }
        if (file != text && lv_text_get_width(text, (uint32_t)strlen(text), font, 0) > width) {
            text = lv_text_get_width(parent, (uint32_t)strlen(parent), font, 0) <= width ? parent : file;
            if (strlen(text) < AGENT_SESSION_LABEL_CAPACITY) {
                agent_ui_fit_project_name(out, capacity, text, width);
                return;
            }
        }
    }
    agent_ui_fit_text(out, capacity, text, width, font);
}

static const char *file_name(const char *path)
{
    const char *name = path;
    for (const char *p = path; *p; ++p)
        if ((*p == '/' || *p == '\\') && p[1]) name = p + 1;
    return name;
}

static void format_outcome(char *out, size_t capacity, const agent_tool_outcome_t *outcome)
{
    const char *result = outcome->status == AGENT_RESULT_OK ? "成功" : "失败";
    uint32_t ms = outcome->duration_ms;
    if (!outcome->duration_known) snprintf(out, capacity, "%s", result);
    else if (ms < 1000) snprintf(out, capacity, "%s  ·  %" PRIu32 "ms", result, ms);
    else if (ms < 60000) snprintf(out, capacity, "%s  ·  %" PRIu32 ".%" PRIu32 "s", result, ms / 1000, ms / 100 % 10);
    else if (ms < 3600000) snprintf(out, capacity, "%s  ·  %" PRIu32 "m %02" PRIu32 "s", result, ms / 60000, ms / 1000 % 60);
    else snprintf(out, capacity, "%s  ·  %" PRIu32 "h %02" PRIu32 "m", result, ms / 3600000, ms / 60000 % 60);
}

static void render_outcome(lv_obj_t *label_obj, const agent_tool_outcome_t *outcome,
                           const agent_theme_t *theme, bool icon)
{
    bool known = outcome->status != AGENT_RESULT_UNKNOWN;
    set_visible(label_obj, known);
    if (!known) return;
    bool ok = outcome->status == AGENT_RESULT_OK;
    set_color(label_obj, agent_theme_palette_state_color(theme, ok ? AGENT_DONE : AGENT_ERROR));
    if (icon) {
        set_text(label_obj, ok ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE);
        return;
    }
    char text[48];
    format_outcome(text, sizeof(text), outcome);
    set_text(label_obj, text);
}

/* Reuse the two history rows and the file shortcut. A quiet desk should not
 * allocate another chart or reformat totals on every display tick. */
static void update_daily_panel(agent_ui_t *ui)
{
    const agent_daily_completed_t *done = &ui->model->daily_completed;
    const agent_daily_tokens_t *tokens = &ui->model->daily_tokens;
    bool has_tokens = ui->clock_day[0] && !strcmp(ui->clock_day, tokens->date);
    bool has_counts = ui->clock_day[0] && !strcmp(ui->clock_day, done->date);
    unsigned minute = ui->clock_time_known ? ui->clock_minute : 24 * 60;
    if (ui->recent_current && ui->daily_has_tokens == has_tokens && ui->daily_has_counts == has_counts &&
        ui->daily_tokens == tokens->total && ui->daily_claude == done->counts[AGENT_CLAUDE] &&
        ui->daily_codex == done->counts[AGENT_CODEX] && ui->daily_minute == minute) return;
    ui->recent_current = true;
    ui->daily_has_tokens = has_tokens;
    ui->daily_has_counts = has_counts;
    ui->daily_tokens = tokens->total;
    ui->daily_claude = done->counts[AGENT_CLAUDE];
    ui->daily_codex = done->counts[AGENT_CODEX];
    ui->daily_minute = minute;

    char number[27] = "--", text[64];
    if (has_tokens) agent_format_compact_tokens(number, tokens->total, "kmbtpe");
    if (ui->shortcut == SHORTCUT_CLOCK) {
        set_text(ui->shortcut_caption, "CLOCK");
        set_text(ui->shortcut_title, "桌面时钟");
        snprintf(text, sizeof(text), "%02u:%02u", minute / 60, minute % 60);
        set_text(ui->shortcut_value, ui->clock_time_known ? text : "--:--");
    } else if (ui->shortcut == SHORTCUT_TODAY) {
        set_text(ui->shortcut_caption, "TODAY");
        snprintf(text, sizeof(text), "%s Token", number);
        set_text(ui->shortcut_title, text);
        snprintf(text, sizeof(text), "完成 %" PRIu64 " 轮", (uint64_t)ui->daily_claude + ui->daily_codex);
        set_text(ui->shortcut_value, has_counts ? text : "等待同步");
        return;
    }
    snprintf(text, sizeof(text), "今日用量  ·  %s Token", number);
    set_text(ui->recent_heading, text);
    const agent_kind_t order[] = {AGENT_CLAUDE, AGENT_CODEX};
    for (size_t i = 0; i < 2; ++i) {
        set_visible(ui->recent_tools[i], true);
        set_visible(ui->recent_previews[i], true);
        set_visible(ui->recent_results[i], false);
        lv_obj_set_width(ui->recent_tools[i], 73);
        if (has_counts) {
            set_text(ui->recent_tools[i], order[i] == AGENT_CLAUDE ? "Claude" : "Codex");
            snprintf(text, sizeof(text), "完成 %" PRIu32 " 轮", done->counts[order[i]]);
            set_text(ui->recent_previews[i], text);
        } else {
            set_text(ui->recent_tools[i], i ? "用量趋势" : "完成轮次");
            set_text(ui->recent_previews[i], i ? "最近 7 天 / 30 天" : "等待同步");
        }
    }
}

static void update_recent_panel(agent_ui_t *ui)
{
    const agent_session_t *s = &ui->model->sessions[ui->model->selected];
    bool single = ui->visible_count == 1 && s->agent == AGENT_CLAUDE;
    bool tools = single && s->last_tool[0] && s->previous_count;
    bool daily = ui->visible_count < 2 && !tools;
    shortcut_t shortcut = SHORTCUT_NONE;
    if (single && s->changed_count) shortcut = SHORTCUT_FILES;
    else if (!ui->visible_count) shortcut = SHORTCUT_CLOCK;
    else if (ui->visible_count == 2 && ui->clock_day[0] &&
             (!strcmp(ui->clock_day, ui->model->daily_tokens.date) ||
              !strcmp(ui->clock_day, ui->model->daily_completed.date))) shortcut = SHORTCUT_TODAY;
    if (shortcut != ui->shortcut || daily != ui->daily_panel) {
        ui->recent_current = false;
        ui->shortcut = shortcut;
        ui->daily_panel = daily;
        lv_obj_set_x(ui->shortcut_panel, shortcut == SHORTCUT_TODAY ? 320 : 12);
    }
    set_visible(ui->shortcut_panel, shortcut != SHORTCUT_NONE);
    set_visible(ui->recent_panel, daily || tools);
    char text[512];
    if (shortcut == SHORTCUT_FILES && !ui->recent_current) {
        set_text(ui->shortcut_caption, "CLAUDE CODE");
        snprintf(text, sizeof(text), "改动文件 %u", (unsigned)s->changed_count);
        set_text(ui->shortcut_title, text);
        agent_ui_fit_project_name(text, sizeof(text), file_name(s->changed_files[0]), SESSION_NAME_WIDTH);
        set_text(ui->shortcut_value, text);
    }
    if (daily || shortcut == SHORTCUT_TODAY) {
        update_daily_panel(ui);
        return;
    }
    if (!tools || ui->recent_current) return;
    ui->recent_current = true;
    const agent_theme_t *theme = agent_theme_palette(ui->theme, s->agent);
    snprintf(text, sizeof(text), "工具记录  ·  本轮 %" PRIu32 " 次", s->tool_count);
    set_text(ui->recent_heading, text);
    for (size_t i = 0; i < 2; ++i) {
        /* The most recent call already has its own card above this list. */
        bool present = i < s->previous_count;
        set_visible(ui->recent_tools[i], present);
        set_visible(ui->recent_previews[i], present);
        if (!present) {
            set_visible(ui->recent_results[i], false);
            continue;
        }
        const agent_past_tool_t *past = &s->previous_tools[i];
        const agent_tool_outcome_t *outcome = &past->outcome;
        render_outcome(ui->recent_results[i], outcome, theme, true);
        const char *name = past->name;
        const char *preview = past->preview;
        if (strncmp(preview, "Tool: ", 6) == 0 && !strcmp(preview + 6, name)) preview = "";
        int width = preview[0] ? 73 : outcome->status ? 254 : 274;
        lv_obj_set_width(ui->recent_tools[i], width);
        agent_ui_fit_text(text, sizeof(text), name, width, &agent_font_16);
        set_text(ui->recent_tools[i], text);
        fit_tool_preview(text, sizeof(text), name, preview, outcome->status ? 179 : 201);
        set_text(ui->recent_previews[i], text);
    }
}

static void update_session_cards(agent_ui_t *ui, uint64_t now, const agent_theme_t *theme)
{
    update_session_jumps(ui, theme);
    update_recent_panel(ui);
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
        bool visible = session && (i || ui->shortcut != SHORTCUT_FILES);
        set_visible(card->body, visible);
        if (!visible) continue;
        const agent_theme_t *card_theme = agent_theme_palette(ui->theme, session->agent);
        const agent_theme_t *provider_theme = agent_theme_get(session->agent);
        bool focused = session == &ui->model->sessions[ui->model->selected];
        char elapsed[32];
        agent_format_elapsed(elapsed, sizeof(elapsed), session, now);
        set_session_name(card->name, &card->label, session, SESSION_NAME_WIDTH);
        set_text(card->elapsed, elapsed);
        agent_state_t state = dashboard_state(ui, session);
        const char *suffix = session_suffix(ui, session);
        if (card->theme == card_theme && card->agent == session->agent && card->focused == focused &&
            card->status == state && !strcmp(card->suffix, suffix)) continue;
        card->theme = card_theme;
        card->agent = session->agent;
        card->focused = focused;
        card->status = state;
        strcpy(card->suffix, suffix);
        char provider[24];
        snprintf(provider, sizeof(provider), "%s%s%s", session->agent == AGENT_CLAUDE ? "CLAUDE CODE" : "CODEX",
                 suffix[0] ? "  " : "", suffix);
        set_text(card->provider, provider);
        set_text(card->state, agent_state_short(state));
        uint32_t state_color = agent_theme_palette_state_color(card_theme, state);
        set_visible(card->indicator, focused);
        set_bg(card->indicator, card_theme->brand);
        uint32_t surface = agent_theme_mix(card_theme->panel, card_theme->background, 184);
        set_color(card->state, agent_theme_mix(state_color, card_theme->text, 184));
        set_color(card->provider, agent_theme_mix(provider_theme->brand, card_theme->text, 168));
        set_color(card->name, card_theme->text);
        set_color(card->elapsed, focused ? card_theme->text : card_theme->muted);
        border(card->body, focused ? card_theme->brand : agent_theme_mix(card_theme->edge, surface, 112));
        set_bg(card->body, focused ? agent_theme_mix(card_theme->brand, card_theme->panel, 22) : surface);
        set_style_color(card->body, LV_STYLE_BG_COLOR,
                        agent_theme_mix(card_theme->brand, card_theme->panel, 46), LV_STATE_PRESSED);
    }
}

static void update_clock_mode(agent_ui_t *ui, uint64_t now)
{
    if (!ui->idle_seconds || agent_ui_settings_visible(ui) || agent_ui_details_visible(ui) ||
        !lv_obj_has_flag(ui->interaction.screen, LV_OBJ_FLAG_HIDDEN) || ui->model->interaction_count) {
        ui->clock_idle_counting = false;
        if (ui->clock_mode == CLOCK_AUTOMATIC) show_clock(ui, CLOCK_HIDDEN);
        return;
    }
    size_t count = agent_model_session_count(ui->model);
    for (size_t i = 0; i < count; ++i) {
        const agent_session_t *session = &ui->model->sessions[i];
        if (agent_session_running(session)) {
            ui->clock_idle_counting = false;
            if (ui->clock_mode == CLOCK_AUTOMATIC) show_clock(ui, CLOCK_HIDDEN);
            return;
        }
    }
    if (!ui->clock_idle_counting || now < ui->clock_idle_since) {
        ui->clock_idle_since = now;
        ui->clock_idle_counting = true;
    }
    if (ui->clock_mode == CLOCK_HIDDEN && now - ui->clock_idle_since >= ui->idle_seconds * 1000ULL)
        show_clock(ui, CLOCK_AUTOMATIC);
}

void agent_ui_radar_sample(agent_ui_t *ui, agent_radar_presence_t presence,
                           const agent_radar_point_t *points, size_t count)
{
    radar_view_t *view = &ui->radar;
    if ((unsigned)presence > AGENT_RADAR_AWAY) presence = AGENT_RADAR_OFFLINE;
    if (!points || presence == AGENT_RADAR_OFFLINE) count = 0;
    if (count > AGENT_RADAR_TARGET_LIMIT) count = AGENT_RADAR_TARGET_LIMIT;
    if (view->presence == presence && view->count == count &&
        (!count || !memcmp(points, view->points, count * sizeof(*points)))) return;
    if ((view->presence == AGENT_RADAR_OFFLINE) != (presence == AGENT_RADAR_OFFLINE))
        set_text(ui->radar_connection, presence == AGENT_RADAR_OFFLINE ? "离线" : "在线");
    view->presence = presence;
    view->count = count;
    if (count) memcpy(view->points, points, count * sizeof(*points));
    refresh_radar(view);
}

void agent_ui_set_radar_seat(agent_ui_t *ui, agent_radar_point_t center)
{
    radar_view_t *view = &ui->radar;
    view->seat = agent_radar_calibrated(center) ? center : (agent_radar_point_t){0};
    refresh_radar(view);
}

agent_radar_point_t agent_ui_get_radar_seat(const agent_ui_t *ui)
{
    return ui->radar.seat;
}

void agent_ui_set_radar_auto(agent_ui_t *ui, bool enabled)
{
    ui->radar.automatic = enabled;
    refresh_radar(&ui->radar);
}

bool agent_ui_radar_auto(const agent_ui_t *ui)
{
    return ui->radar.automatic;
}

static void update_radar_mode(agent_ui_t *ui)
{
    radar_view_t *view = &ui->radar;
    desk_page_t page = desk_views_page(ui->views);
    if (page != DESK_AWAY) view->auto_entered = false;
    if (view->presence == AGENT_RADAR_SEATED) view->consumed = false;
    if (view->presence != AGENT_RADAR_AWAY || view->consumed) return;
    /* One journal per departure. Manual return, an unfinished review and
     * disabling detection all suppress re-entry until a confirmed return. */
    if (!view->automatic || page == DESK_AWAY || desk_views_has_review(ui->views)) {
        view->consumed = true;
        return;
    }
    if (agent_ui_settings_visible(ui) || agent_ui_details_visible(ui) || ui->clock_mode == CLOCK_MANUAL ||
        !lv_obj_has_flag(ui->interaction.screen, LV_OBJ_FLAG_HIDDEN)) return;
    if (ui->clock_mode == CLOCK_AUTOMATIC) show_clock(ui, CLOCK_HIDDEN);
    view->consumed = view->auto_entered = true;
    open_view(ui, DESK_AWAY);
}

void agent_ui_update(agent_ui_t *ui, uint64_t now, bool playing)
{
    ui->now_ms = now;
    ui->playing = playing;
    update_radar_mode(ui);
    bool can_notify = !ui->model->interaction_count && !agent_ui_settings_visible(ui) &&
                      !agent_ui_details_visible(ui) && !agent_ui_token_history_visible(ui) &&
                      lv_obj_has_flag(ui->interaction.screen, LV_OBJ_FLAG_HIDDEN);
    desk_views_notify(ui->views, now, can_notify,
                      (ui->sound.events & (DESK_NEW_QUESTION | DESK_NEW_ANSWER)) != 0);
    play_notifications(ui, desk_views_page(ui->views) == DESK_AWAY);
    if (desk_views_page(ui->views) != DESK_HOME) {
        desk_views_update(ui->views, now, current_minute(ui), lv_label_get_text(ui->clock_date), ui->theme);
        /* Freeze the journal only after including this frame and its time.
         * Losing the stream is not evidence that somebody has returned. */
        if (ui->radar.auto_entered && ui->radar.presence == AGENT_RADAR_SEATED &&
            desk_views_page(ui->views) == DESK_AWAY) desk_views_back(ui->views);
        return;
    }
    update_clock_mode(ui, now);
    update_dashboard(ui, now, playing);
    if (agent_ui_token_history_visible(ui)) refresh_token_history(ui, false);
}

void agent_ui_set_interaction_callback(agent_ui_t *ui, agent_interaction_callback_t callback, void *context)
{
    ui->interaction.callback = callback;
    ui->interaction.context = context;
    update_interactions(ui);
}

static void cache_tool_history(agent_ui_t *ui, const agent_session_t *session)
{
    const char *detail = session->detail[0] ? session->detail : "暂无详情";
    size_t bytes = session->previous_count * sizeof(session->previous_tools[0]);
    size_t files = session->changed_count * sizeof(session->changed_files[0]);
    if (!strcmp(ui->detail_source, detail) && !strcmp(ui->displayed_tool, session->last_tool) &&
        ui->displayed_tool_count == session->tool_count && ui->displayed_previous_count == session->previous_count &&
        !memcmp(&ui->displayed_outcome, &session->last_outcome, sizeof(session->last_outcome)) &&
        ui->displayed_changed_count == session->changed_count &&
        !memcmp(ui->displayed_files, session->changed_files, files) &&
        !memcmp(ui->displayed_previous, session->previous_tools, bytes)) return;
    strcpy(ui->detail_source, detail);
    strcpy(ui->displayed_tool, session->last_tool);
    ui->displayed_tool_count = session->tool_count;
    ui->displayed_outcome = session->last_outcome;
    ui->displayed_changed_count = session->changed_count;
    memcpy(ui->displayed_files, session->changed_files, files);
    ui->displayed_previous_count = session->previous_count;
    memcpy(ui->displayed_previous, session->previous_tools, bytes);
    ui->modal_detail_current = ui->preview_current = ui->recent_current = false;
}

static void update_details(agent_ui_t *ui, const agent_session_t *session)
{
    bool has_tools = session->last_tool[0] && session->tool_count;
    bool has_files = session->changed_count > 0;
    bool tabs = has_tools || has_files;
    set_session_name(ui->modal_context, &ui->modal_label, session, tabs ? 222 : DIALOG_CONTEXT_WIDTH);
    if (ui->modal_detail_current || lv_obj_is_scrolling(ui->modal_scroll)) return;

    char text[AGENT_DETAIL_CAPACITY];
    if ((ui->detail_mode == DETAIL_FILES && !has_files) || (ui->detail_mode == DETAIL_HISTORY && !has_tools) ||
        (ui->detail_number && (!has_tools || ui->detail_number > session->tool_count ||
                               session->tool_count - ui->detail_number > session->previous_count))) {
        ui->detail_mode = DETAIL_CALL;
        ui->detail_number = 0;
        lv_obj_scroll_to_y(ui->modal_scroll, 0, LV_ANIM_OFF);
    }
    bool history = ui->detail_mode == DETAIL_HISTORY;
    bool files = ui->detail_mode == DETAIL_FILES;
    set_visible(ui->dialog_title, !tabs);
    set_visible(ui->call_tab.body, tabs);
    set_visible(ui->tools_tab.body, has_tools);
    set_visible(ui->files_tab.body, has_files);
    if (tabs) {
        snprintf(text, sizeof(text), "改动文件 %u", (unsigned)session->changed_count);
        set_text(ui->files_tab.text, text);
        lv_obj_set_x(ui->files_tab.body, has_tools ? 238 : 126);
        lv_obj_set_state(ui->call_tab.body, LV_STATE_CHECKED, !history && !files);
        lv_obj_set_state(ui->tools_tab.body, LV_STATE_CHECKED, history);
        lv_obj_set_state(ui->files_tab.body, LV_STATE_CHECKED, files);
    } else set_text(ui->dialog_title, session->detail[0] ? "调用详情" : "会话详情");
    set_visible(ui->modal_count, files || has_tools);
    if (files) {
        snprintf(text, sizeof(text), "本轮最近 %u 个文件", (unsigned)session->changed_count);
        set_text(ui->modal_count, text);
    } else if (history) {
        if (session->tool_count > 999)
            snprintf(text, sizeof(text), "本轮 %" PRIu32 " 次", session->tool_count);
        else
            snprintf(text, sizeof(text), "最近 %u 条  ·  本轮 %" PRIu32 " 次",
                     (unsigned)session->previous_count + 1, session->tool_count);
        set_text(ui->modal_count, text);
    } else if (has_tools) {
        set_text(ui->modal_count, ui->detail_number ? "选中调用" : "最近一次调用");
    }
    const agent_theme_t *theme = agent_theme_palette(ui->theme, session->agent);
    size_t count = files ? session->changed_count : history ? 1 + session->previous_count : 1;
    lv_obj_set_style_pad_row(ui->modal_scroll, history ? 1 : 6, 0);
    for (size_t i = 0; i < DETAIL_ROW_COUNT; ++i) {
        detail_row_t *row = &ui->rows[i];
        set_visible(row->heading, i < count && (has_tools || files));
        if (i >= count) {
            set_visible(row->preview, false);
            continue;
        }
        lv_obj_set_height(row->heading, history ? 32 : 22);
        if (history) lv_obj_add_flag(row->heading, LV_OBJ_FLAG_CLICKABLE);
        else lv_obj_remove_flag(row->heading, LV_OBJ_FLAG_CLICKABLE);
        set_visible(row->summary, history);
        set_visible(row->arrow, history);
        lv_obj_set_width(row->name, history ? 114 : DETAIL_ROW_WIDTH);
        lv_obj_align(row->outcome, LV_ALIGN_RIGHT_MID, history ? -20 : 0, 0);
        const char *preview = ui->detail_source;
        if (files) {
            const char *path = session->changed_files[i];
            const char *name = file_name(path);
            agent_ui_fit_project_name(text, sizeof(text), name, DETAIL_ROW_WIDTH);
            set_text(row->name, text);
            set_visible(row->outcome, false);
            set_visible(row->preview, name != path);
            if (name != path) {
                char directory[AGENT_CHANGED_FILE_CAPACITY];
                memcpy(directory, path, (size_t)(name - path));
                directory[name - path] = '\0';
                agent_ui_display_text(text, sizeof(text), directory, session_title_font());
                set_text(row->preview, text);
                set_color(row->preview, theme->muted);
            }
            continue;
        }
        if (has_tools) {
            size_t index = ui->detail_number ? session->tool_count - ui->detail_number : i;
            const agent_past_tool_t *past = index ? &session->previous_tools[index - 1] : NULL;
            const agent_tool_outcome_t *outcome = past ? &past->outcome : &session->last_outcome;
            const char *name = past ? past->name : session->last_tool;
            char heading[AGENT_TOOL_NAME_CAPACITY + 20];
            snprintf(heading, sizeof(heading), "#%" PRIu32 "   %s", session->tool_count - (uint32_t)index, name);
            int width = history ? 114 : outcome->status ? DETAIL_ROW_WIDTH - 150 : DETAIL_ROW_WIDTH;
            agent_ui_fit_text(text, sizeof(text), heading, width, session_title_font());
            set_text(row->name, text);
            render_outcome(row->outcome, outcome, theme, false);
            if (past) preview = past->preview;
            if (!strncmp(preview, "Tool: ", 6) && !strcmp(preview + 6, name)) preview = "";
            if (history) {
                int room = DETAIL_ROW_WIDTH - 140 - (outcome->status ? 150 : 0);
                if (file_tool(name) && !strchr(preview, '\n'))
                    agent_ui_fit_project_name(text, sizeof(text), file_name(preview), room);
                else agent_ui_fit_text(text, sizeof(text), preview, room, session_title_font());
                lv_obj_set_width(row->summary, room);
                set_text(row->summary, text);
                set_visible(row->preview, false);
                continue;
            }
        }
        set_visible(row->preview, preview[0]);
        if (!preview[0]) continue;
        agent_ui_display_text(text, sizeof(text), preview, session_title_font());
        set_text(row->preview, text);
        set_color(row->preview, theme->text);
    }
    ui->modal_detail_current = true;
}

static void update_action(agent_ui_t *ui, const agent_session_t *session, const agent_theme_t *theme)
{
    if (lv_obj_has_state(ui->action_button, LV_STATE_PRESSED)) return;
    const agent_interaction_t *request = session_interaction(ui, session);
    char compact[512], action[sizeof(session->action) + sizeof(session->last_tool) + 8];
    const char *label = session->action[0] ? session->action : session->state == AGENT_WAITING ? "请回到终端" : "未知";
    const char *link = "详情";
    uint32_t heading_color = theme->text;
    uint32_t accent = agent_theme_mix(theme->brand, theme->text, 168);
    uint32_t edge = agent_theme_mix(theme->edge, theme->panel, 122);
    if (request) {
        if (strcmp(ui->interaction.shortcut_id, request->id)) {
            strcpy(ui->interaction.shortcut_id, request->id);
            const char *preview = request->is_question ? request->questions[0].text :
                                  request->preview[0] ? request->preview : request->project;
            fit_tool_preview(compact, sizeof(compact), request->tool, preview, PREVIEW_WIDTH);
            set_text(ui->preview, compact);
        }
        ui->preview_current = false;
        unsigned seconds = interaction_seconds(ui, request);
        const char *title = request->is_question ? "回答问题" : request->tool;
        if (seconds) snprintf(action, sizeof(action), "%s  ·  剩余 %u 秒", title, seconds);
        else snprintf(action, sizeof(action), "%s", title);
        label = action;
        link = request->is_question ? "回答" : "审批";
        accent = agent_theme_palette_state_color(theme, seconds && seconds <= 5 ? AGENT_ERROR : AGENT_WAITING);
        edge = agent_theme_mix(accent, theme->panel, 170);
    } else {
        ui->interaction.shortcut_id[0] = '\0';
        if (!ui->preview_current) {
            fit_tool_preview(compact, sizeof(compact), session->last_tool, ui->detail_source, PREVIEW_WIDTH);
            set_text(ui->preview, compact);
            ui->preview_current = true;
        }
        bool failed = session->last_outcome.status == AGENT_RESULT_FAILED;
        if (session->last_tool[0] && session->last_outcome.status &&
            (session->state == AGENT_DONE || session->state == AGENT_THINKING ||
             (session->state == AGENT_ERROR && failed))) {
            char result[48];
            format_outcome(result, sizeof(result), &session->last_outcome);
            snprintf(action, sizeof(action), "%s  ·  %s", session->last_tool, result);
            label = action;
            heading_color = agent_theme_palette_state_color(theme, failed ? AGENT_ERROR : AGENT_DONE);
        } else if (session->last_tool[0] && session->state == AGENT_WORKING) {
            snprintf(action, sizeof(action), "%s  ·  %s", session->last_tool, label);
            label = action;
        }
    }
    if (strcmp(ui->action_source, label)) {
        strcpy(ui->action_source, label);
        agent_ui_fit_text(compact, sizeof(compact), label, ACTION_WIDTH, &agent_font_16);
        set_text(ui->action, compact);
    }
    set_text(ui->action_details, link);
    set_color(ui->action, request ? accent : heading_color);
    set_color(ui->action_details, accent);
    set_color(ui->action_arrow, accent);
    set_bg(ui->action_mark, request ? accent : agent_theme_palette_state_color(theme, session->state));
    set_bg(ui->action_button, request ? agent_theme_mix(accent, theme->background, 20) : theme->background);
    border(ui->action_button, edge);
}

static void update_dashboard(agent_ui_t *ui, uint64_t now, bool playing)
{
    const agent_hub_t *hub = &ui->model->hub;
    set_visible(ui->hub_dot, hub->available && hub->pending);
    set_visible(ui->hub_entry.body, hub->available && !lv_obj_has_flag(ui->settings_menu, LV_OBJ_FLAG_HIDDEN));
    if (hub->available) {
        char count[16];
        snprintf(count, sizeof(count), "问答  %u", (unsigned)hub->pending);
        set_text(ui->hub_entry.text, count);
    }
    update_session_view(ui);
    bool has_session = ui->visible_count != 0;
    const agent_session_t *s = &ui->model->sessions[ui->model->selected];
    agent_kind_t provider = s->agent;
    const agent_theme_t *theme = agent_theme_palette(ui->theme, provider);
    agent_state_t state = has_session ? dashboard_state(ui, s) : AGENT_OFFLINE;
    uint32_t accent = agent_theme_palette_state_color(theme, state);
    if (ui->last_provider != (int)provider) {
        apply_theme(ui, theme);
        ui->last_provider = (int)provider;
        ui->last_frame = UINT64_MAX;
    }
    update_interactions(ui);
    if (agent_ui_clock_visible(ui)) {
        draw_clock_companions(ui, now);
        update_clock_stats(ui);
        return;
    }
    if (agent_ui_settings_visible(ui) || !lv_obj_has_flag(ui->interaction.screen, LV_OBJ_FLAG_HIDDEN)) return;
    if (has_session) cache_tool_history(ui, s);
    if (agent_ui_details_visible(ui)) {
        update_details(ui, s);
        if (agent_ui_details_visible(ui)) return;
    }
    set_visible(ui->context, has_session);
    set_visible(ui->clock_rule, has_session);
    set_visible(ui->clock_label, has_session);
    set_visible(ui->elapsed, has_session);
    set_visible(ui->action_button, has_session);
    set_text(ui->title, has_session ? agent_state_title(state) : ui->session_total ? "暂无在线会话" : "等待会话");
    set_color(ui->title, agent_theme_mix(accent, theme->text, 184));
    bool online = has_session && s->connected;
    const char *connection_text = !online ? "已断线" : s->demo ? "模拟中" : "已连接";
    uint32_t connection_color = online ? CONNECTED : agent_theme_state_color(provider, AGENT_OFFLINE);
    set_text(ui->connection, connection_text);
    set_color(ui->connection, connection_color);
    set_bg(ui->connection_dot, connection_color);
    bool has_context = s->context.count || s->context.compacting;
    int context_width = has_context ? USAGE_WIDTH : USAGE_WAIT_WIDTH;
    bool show_count = !has_context && has_session && s->tool_count && ui->visible_count > 1;
    bool show_badge = (has_session && s->demo) || show_count;
    set_visible(ui->usage_entry, online);
    if (online) {
        if (lv_obj_get_style_width(ui->usage_entry, LV_PART_MAIN) != context_width) {
            lv_obj_set_width(ui->usage_entry, context_width);
            lv_obj_set_x(ui->usage_entry, 443 - context_width);
        }
        desk_usage_t usage = desk_context_usage(&s->context, ui->log_window);
        uint32_t color = !has_context ? theme->muted :
                         usage.percent >= 90 ? 0xFF968F : usage.percent >= 75 ? 0xFFD379 :
                         agent_theme_mix(theme->brand, theme->text, 152);
        uint32_t track = agent_theme_mix(theme->muted, theme->panel, 84);
        set_visible(ui->usage_value, has_context);
        set_text(ui->usage_value, s->context.compacting ? "压缩中" : usage.text);
        set_color(ui->usage_value, color);
        set_color(ui->usage_label, has_context ? theme->text : theme->muted);
        set_color(ui->usage_arrow, color);
        if (ui->usage_percent != usage.percent || ui->usage_fill != color || ui->usage_track != track) {
            ui->usage_percent = usage.percent;
            ui->usage_fill = color;
            ui->usage_track = track;
            lv_obj_invalidate(ui->usage_entry);
        }
    }
    bool team = online && s->agent == AGENT_CLAUDE && s->worker_count;
    set_visible(ui->team_badge, team);
    if (team) {
        char text[32];
        snprintf(text, sizeof(text), "小队 %u", s->worker_count);
        set_text(ui->team_text, text);
    }
    int reserved = online ? context_width + (show_badge ? 7 : 3) : 0;
    set_visible(ui->demo_mode, show_badge);
    if (show_badge) {
        int badge_x = 343 - reserved;
        if (lv_obj_get_x(ui->demo_mode) != badge_x) lv_obj_set_x(ui->demo_mode, badge_x);
        reserved += s->demo && online ? 40 : 106;
    }
    if (s->demo) {
        const char *mode = playing ? "播放" : "暂停";
        if (!online) mode = playing ? "模拟 · 播放" : "模拟 · 暂停";
        set_text(ui->demo_mode, mode);
        set_color(ui->demo_mode, playing ? agent_theme_mix(theme->brand, theme->text, 168) : theme->muted);
    } else if (show_count) {
        char count[32];
        snprintf(count, sizeof(count), "工具 %" PRIu32 " 次", s->tool_count);
        set_text(ui->demo_mode, count);
        set_color(ui->demo_mode, theme->muted);
    }
    if (has_session) {
        char elapsed[32];
        set_session_name(ui->context, &ui->hero_label, s, HERO_CONTEXT_WIDTH - reserved);
        update_action(ui, s, theme);
        agent_format_elapsed(elapsed, sizeof(elapsed), s, now);
        set_text(ui->elapsed, elapsed);
        set_text(ui->clock_label, s->connected ? "本轮耗时" : "断线前耗时");
    }

    update_session_cards(ui, now, theme);

    uint64_t frame = state == AGENT_OFFLINE ? 0 : now / 180;
    if (frame != ui->last_frame || ui->last_state != (int)state) {
        draw_robot(ui, provider, state, frame);
        ui->last_frame = frame;
        ui->last_state = (int)state;
    }
}

desk_page_t agent_ui_page(const agent_ui_t *ui)
{
    return desk_views_page(ui->views);
}

void agent_ui_enter_clock(agent_ui_t *ui)
{
    if (agent_ui_page(ui) != DESK_HOME) {
        desk_views_back(ui->views);
        return;
    }
    show_clock(ui, CLOCK_MANUAL);
}

void agent_ui_set_idle_seconds(agent_ui_t *ui, unsigned seconds)
{
    for (size_t i = 0; i < IDLE_CHOICE_COUNT; ++i) {
        if (idle_choices[i].seconds != seconds) continue;
        ui->idle_seconds = seconds;
        ui->clock_idle_counting = false;
        for (size_t j = 0; j < IDLE_CHOICE_COUNT; ++j)
            lv_obj_set_state(ui->idle_buttons[j].body, LV_STATE_CHECKED, j == i);
        return;
    }
}

unsigned agent_ui_idle_seconds(const agent_ui_t *ui)
{
    return ui->idle_seconds;
}

bool agent_ui_clock_visible(const agent_ui_t *ui)
{
    return ui->clock_mode != CLOCK_HIDDEN;
}

void agent_ui_set_log_window(agent_ui_t *ui, uint32_t tokens)
{
    ui->log_window = tokens == DESK_LOG_WINDOW_SMALL ? tokens : DESK_LOG_WINDOW_DEFAULT;
}

uint32_t agent_ui_log_window(const agent_ui_t *ui)
{
    return ui->log_window;
}

void agent_ui_set_clock_time(agent_ui_t *ui, const struct tm *local_time)
{
    int last = current_minute(ui);
    int next = local_time ? local_time->tm_hour * 60 + local_time->tm_min : -1;
    if (next != last) {
        lv_obj_invalidate(ui->settings_tiles[SETTING_CLOCK].body);
        if (next < 0 || last < 0 || next / 60 != last / 60)
            lv_obj_invalidate(ui->settings_tiles[SETTING_STREET].body);
    }
    if (!local_time) {
        for (unsigned i = 0; i < 2; ++i) set_clock_card(&ui->clock_cards[i], "--", false);
        ui->clock_time_known = false;
        ui->clock_day[0] = '\0';
        set_text(ui->clock_date, "等待时间");
        return;
    }
    unsigned minute = (unsigned)next;
    if (!ui->clock_time_known || minute != ui->clock_minute) {
        bool animate = ui->clock_time_known && agent_ui_clock_visible(ui) &&
                       minute == (ui->clock_minute + 1) % (24 * 60);
        const int values[] = {local_time->tm_hour, local_time->tm_min};
        for (unsigned i = 0; i < 2; ++i) {
            char pair[] = {(char)('0' + values[i] / 10), (char)('0' + values[i] % 10), '\0'};
            set_clock_card(&ui->clock_cards[i], pair, animate);
        }
        ui->clock_minute = minute;
        ui->clock_time_known = true;
    }
    if (strftime(ui->clock_day, sizeof(ui->clock_day), "%Y-%m-%d", local_time) != 10) ui->clock_day[0] = '\0';
    static const char *const weekdays[] = {"日", "一", "二", "三", "四", "五", "六"};
    char date[64];
    const char *weekday = (unsigned)local_time->tm_wday < 7 ? weekdays[local_time->tm_wday] : "";
    snprintf(date, sizeof(date), "%d月%d日  周%s", local_time->tm_mon + 1, local_time->tm_mday, weekday);
    set_text(ui->clock_date, date);
}

void agent_ui_details(agent_ui_t *ui, bool visible)
{
    if (agent_ui_page(ui) != DESK_HOME) {
        if (!visible) desk_views_back(ui->views);
        return;
    }
    bool open = visible && ui->visible_count && !agent_ui_settings_visible(ui);
    bool opening = open && !agent_ui_details_visible(ui);
    if (!open && agent_ui_details_visible(ui)) {
        for (size_t i = 0; i < DETAIL_ROW_COUNT; ++i) {
            lv_label_set_text_static(ui->rows[i].name, "");
            lv_label_set_text_static(ui->rows[i].summary, "");
            lv_label_set_text_static(ui->rows[i].preview, "");
            lv_label_set_text_static(ui->rows[i].outcome, "");
        }
        ui->modal_detail_current = false;
    }
    if (!open) {
        ui->detail_mode = DETAIL_CALL;
        ui->detail_number = ui->pressed_tool_number = 0;
    }
    if (opening) {
        const agent_session_t *session = &ui->model->sessions[ui->model->selected];
        ui->modal_detail_current = false;
        cache_tool_history(ui, session);
        update_details(ui, session);
    }
    set_visible(ui->overlay, open);
    if (opening) lv_obj_scroll_to_y(ui->modal_scroll, 0, LV_ANIM_OFF);
}

bool agent_ui_details_visible(const agent_ui_t *ui)
{
    return !lv_obj_has_flag(ui->overlay, LV_OBJ_FLAG_HIDDEN);
}

void agent_ui_settings(agent_ui_t *ui, bool visible)
{
    if (agent_ui_page(ui) != DESK_HOME) {
        if (!visible) desk_views_back(ui->views);
        return;
    }
    if (visible) set_text(ui->settings_tiles[SETTING_AWAY].text, desk_views_has_review(ui->views) ? "回顾" : "离席");
    ui->history_return_clock = CLOCK_HIDDEN;
    ui->history_return_dashboard = false;
    bool returning = !visible && agent_ui_settings_visible(ui);
    if (visible) agent_ui_details(ui, false);
    set_history_picker_visible(&ui->token_history, false);
    set_visible(ui->token_history.view, false);
    settings_page(ui, ui->settings_menu);
    set_visible(ui->root, !visible);
    set_visible(ui->settings, visible);
    if (returning) update_dashboard(ui, ui->now_ms, ui->playing);
}

void agent_ui_settings_back(agent_ui_t *ui)
{
    if (agent_ui_token_history_visible(ui)) leave_history(ui);
    else if (lv_obj_has_flag(ui->settings_menu, LV_OBJ_FLAG_HIDDEN)) settings_page(ui, ui->settings_menu);
    else agent_ui_settings(ui, false);
}

bool agent_ui_settings_visible(const agent_ui_t *ui)
{
    return !lv_obj_has_flag(ui->settings, LV_OBJ_FLAG_HIDDEN) || agent_ui_token_history_visible(ui);
}

bool agent_ui_token_history_visible(const agent_ui_t *ui)
{
    return !lv_obj_has_flag(ui->token_history.view, LV_OBJ_FLAG_HIDDEN);
}

bool agent_ui_dashboard_shows_provider(const agent_ui_t *ui, agent_kind_t provider)
{
    return agent_ui_page(ui) == DESK_HOME && ui->last_provider == (int)provider && !agent_ui_clock_visible(ui) &&
           !agent_ui_settings_visible(ui) && lv_obj_has_flag(ui->interaction.screen, LV_OBJ_FLAG_HIDDEN);
}

void agent_ui_set_theme(agent_ui_t *ui, agent_theme_id_t theme)
{
    if ((unsigned)theme >= AGENT_THEME_COUNT || ui->theme == theme) return;
    ui->theme = theme;
    ui->last_provider = -1;
    if (agent_ui_page(ui) != DESK_HOME)
        desk_views_update(ui->views, ui->now_ms, current_minute(ui), lv_label_get_text(ui->clock_date), theme);
    else update_dashboard(ui, ui->now_ms, ui->playing);
}

agent_theme_id_t agent_ui_get_theme(const agent_ui_t *ui)
{
    return ui->theme;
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
    for (unsigned i = 0; i < 2; ++i) lv_anim_delete(&ui->clock_cards[i], advance_clock_flip);
    desk_views_destroy(ui->views);
    lv_obj_delete(ui->clock);
    lv_obj_delete(ui->token_history.view);
    lv_obj_delete(ui->settings);
    lv_obj_delete(ui->root);
    lv_free(ui);
}
