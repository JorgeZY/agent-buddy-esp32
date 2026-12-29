#ifndef DESK_VIEWS_H
#define DESK_VIEWS_H
#include "desk_review.h"
#include "pixel_animation.h"
#include "lvgl.h"

typedef enum { DESK_HOME, DESK_TEAM, DESK_CITY, DESK_CONTEXT, DESK_AWAY, DESK_REVIEW, DESK_HUB } desk_page_t;
typedef struct desk_views desk_views_t;

typedef enum {
    SETTING_CLOCK, SETTING_STREET, SETTING_AWAY,
    SETTING_THEME, SETTING_USAGE, SETTING_RADAR, SETTING_COUNT
} desk_setting_t;
void desk_draw_setting(lv_layer_t *layer, const lv_area_t *area, desk_setting_t item, int minute, bool review);

#define DESK_SPRITE_W (2 * AGENT_PIXEL_COLUMNS)
#define DESK_SPRITE_H (2 * AGENT_PIXEL_ROWS)
#define DESK_LOG_WINDOW_DEFAULT 1000000U
#define DESK_LOG_WINDOW_SMALL 200000U

/* Only for Claude input counts without a reported percentage. */
typedef struct {
    char text[12];
    uint8_t percent;
} desk_usage_t;
desk_usage_t desk_context_usage(const agent_context_t *context, uint32_t log_window);
void desk_draw_meter(lv_layer_t *layer, int x, int y, bool compact, unsigned percent,
                     uint32_t color, uint32_t track);
typedef struct {
    uint32_t pixels[3][DESK_SPRITE_W * DESK_SPRITE_H];
    uint32_t grid[AGENT_PIXEL_COLUMNS * AGENT_PIXEL_ROWS];
} desk_sprites_t;

typedef struct {
    const lv_font_t *font;
    const agent_model_t *model;
    desk_sprites_t *sprites;
    void *owner;
    desk_request_fn request;
    void (*leave)(void *owner, size_t selected);
    uint32_t *log_window;
} desk_host_t;

desk_views_t *desk_views_create(lv_obj_t *parent, const desk_host_t *host);
typedef bool (*desk_hub_callback_t)(void *context, const char *ticket, const char *action);
void desk_views_set_hub_callback(desk_views_t *views, desk_hub_callback_t callback, void *context);
void desk_views_destroy(desk_views_t *views);
desk_page_t desk_views_page(const desk_views_t *views);
bool desk_views_has_review(const desk_views_t *views);
void desk_views_open(desk_views_t *views, desk_page_t page, uint64_t now, int minute, bool hide_offline);
void desk_views_update(desk_views_t *views, uint64_t now, int minute, const char *date, agent_theme_id_t theme);
void desk_views_back(desk_views_t *views);
void desk_views_notify(desk_views_t *views, uint64_t now, bool allow, bool changed);
#endif
