#ifndef AGENT_THEME_H
#define AGENT_THEME_H

#include "agent_model.h"
#include <stdint.h>

#define AGENT_BRAND_CLAUDE 0xD97757U
#define AGENT_BRAND_CODEX 0x5783F4U

/* Stored by the device and desktop. Keep the IDs stable. */
typedef enum {
    AGENT_THEME_DEFAULT = 0,
    AGENT_THEME_ORANGE,
    AGENT_THEME_TABBY,
    AGENT_THEME_PANDA,
    AGENT_THEME_COUNT
} agent_theme_id_t;

typedef struct {
    uint32_t background, panel, stage, grid, edge, ink;
    uint32_t text, muted, brand;
} agent_theme_t;

const agent_theme_t *agent_theme_get(agent_kind_t provider);
const agent_theme_t *agent_theme_palette(agent_theme_id_t id, agent_kind_t provider);
const agent_theme_t *agent_theme_clock_palette(agent_theme_id_t id);
/* Brand identifies the tool; warning/error/completion retain semantic colors. */
uint32_t agent_theme_state_color(agent_kind_t provider, agent_state_t state);
uint32_t agent_theme_palette_state_color(const agent_theme_t *theme, agent_state_t state);
uint32_t agent_theme_mix(uint32_t foreground, uint32_t background, unsigned amount);

#endif
