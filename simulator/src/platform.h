#ifndef AGENT_PLATFORM_H
#define AGENT_PLATFORM_H
#include "agent_theme.h"
#include "desk_sound.h"
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

#define AGENT_WIDTH 480
#define AGENT_HEIGHT 272
typedef struct agent_platform agent_platform_t;
typedef void (*agent_key_handler_t)(int key, void *context);
uint64_t agent_platform_now_ms(void);
void agent_platform_delay(unsigned milliseconds);
agent_platform_t *agent_platform_create(bool headless, unsigned scale);
bool agent_platform_poll(agent_platform_t *platform, agent_key_handler_t handler, void *context);
agent_theme_id_t agent_platform_load_theme(const agent_platform_t *platform);
bool agent_platform_save_theme(const agent_platform_t *platform, agent_theme_id_t theme);
unsigned agent_platform_load_idle_seconds(const agent_platform_t *platform, unsigned fallback);
bool agent_platform_save_idle_seconds(const agent_platform_t *platform, unsigned seconds);
bool agent_platform_sound_ready(const agent_platform_t *platform);
void agent_platform_sound(void *context, desk_sound_command_t command);
desk_sound_settings_t agent_platform_load_sound(const agent_platform_t *platform);
bool agent_platform_save_sound(const agent_platform_t *platform, desk_sound_settings_t settings);
void agent_platform_present(agent_platform_t *platform);
bool agent_platform_snapshot(agent_platform_t *platform, const char *path);
/* Same LVGL pointer path for SDL events and deterministic headless checks. */
void agent_platform_pointer(agent_platform_t *platform, int x, int y, bool pressed);
void agent_platform_destroy(agent_platform_t *platform);
#endif
