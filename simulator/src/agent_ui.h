#ifndef AGENT_UI_H
#define AGENT_UI_H
#include "agent_radar.h"
#include "agent_theme.h"
#include "desk_sound.h"
#include "desk_views.h"
#include "lvgl.h"
#include <time.h>

typedef struct agent_ui agent_ui_t;
#define AGENT_CLOCK_DEFAULT_SECONDS 60
void agent_ui_set_idle_seconds(agent_ui_t *ui, unsigned seconds);
unsigned agent_ui_idle_seconds(const agent_ui_t *ui);
typedef bool (*agent_interaction_callback_t)(void *context, const char *id, const char *action,
                                             const uint8_t *masks, size_t count);
agent_ui_t *agent_ui_create(lv_obj_t *parent, agent_model_t *model);
void agent_ui_update(agent_ui_t *ui, uint64_t now_ms, bool playing);
void agent_ui_set_interaction_callback(agent_ui_t *ui, agent_interaction_callback_t callback, void *context);
desk_page_t agent_ui_page(const agent_ui_t *ui);
void agent_ui_enter_clock(agent_ui_t *ui);
bool agent_ui_clock_visible(const agent_ui_t *ui);
void agent_ui_set_clock_time(agent_ui_t *ui, const struct tm *local_time);
void agent_ui_open_street(agent_ui_t *ui);
void agent_ui_open_hub(agent_ui_t *ui);
void agent_ui_set_hub_callback(agent_ui_t *ui, desk_hub_callback_t callback, void *context);
void agent_ui_set_log_window(agent_ui_t *ui, uint32_t tokens);
uint32_t agent_ui_log_window(const agent_ui_t *ui);
void agent_ui_details(agent_ui_t *ui, bool visible);
bool agent_ui_details_visible(const agent_ui_t *ui);
void agent_ui_settings(agent_ui_t *ui, bool visible);
void agent_ui_settings_back(agent_ui_t *ui);
bool agent_ui_settings_visible(const agent_ui_t *ui);
typedef void (*agent_sound_callback_t)(void *context, desk_sound_command_t command);
void agent_ui_set_sound_callback(agent_ui_t *ui, agent_sound_callback_t callback, void *context);
void agent_ui_set_sound_settings(agent_ui_t *ui, desk_sound_settings_t settings);
desk_sound_settings_t agent_ui_sound_settings(const agent_ui_t *ui);
void agent_ui_open_sound(agent_ui_t *ui);
bool agent_ui_preview_sound(agent_ui_t *ui, agent_kind_t provider, desk_sound_kind_t kind);
void agent_ui_queue_sounds(agent_ui_t *ui, desk_sound_events_t events);
bool agent_ui_token_history_visible(const agent_ui_t *ui);
void agent_ui_radar_sample(agent_ui_t *ui, agent_radar_presence_t presence,
                           const agent_radar_point_t *points, size_t count);
void agent_ui_set_radar_seat(agent_ui_t *ui, agent_radar_point_t center);
agent_radar_point_t agent_ui_get_radar_seat(const agent_ui_t *ui);
void agent_ui_set_radar_auto(agent_ui_t *ui, bool enabled);
bool agent_ui_radar_auto(const agent_ui_t *ui);
bool agent_ui_dashboard_shows_provider(const agent_ui_t *ui, agent_kind_t provider);
void agent_ui_set_theme(agent_ui_t *ui, agent_theme_id_t theme);
agent_theme_id_t agent_ui_get_theme(const agent_ui_t *ui);
size_t agent_ui_session_page(const agent_ui_t *ui);
const agent_session_t *agent_ui_session_on_page(const agent_ui_t *ui, size_t slot);
bool agent_ui_hides_offline(const agent_ui_t *ui);
void agent_ui_destroy(agent_ui_t *ui);
/* Runtime coverage check uses the actual generated fonts, not an inferred range. */
bool agent_ui_fonts_cover(const char *text);
void agent_ui_display_text(char *out, size_t capacity, const char *text, const lv_font_t *font);
void agent_ui_fit_text(char *out, size_t capacity, const char *text, int width, const lv_font_t *font);
void agent_ui_fit_project_name(char *out, size_t capacity, const char *text, int width);
#endif
