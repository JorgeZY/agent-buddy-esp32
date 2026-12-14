#ifndef AGENT_PIXEL_ANIMATION_H
#define AGENT_PIXEL_ANIMATION_H

#include "agent_theme.h"
#include <stdint.h>

#define AGENT_PIXEL_COLUMNS 32
#define AGENT_PIXEL_ROWS 39
#define AGENT_PIXEL_SCALE 3
#define AGENT_PIXEL_WIDTH (AGENT_PIXEL_COLUMNS * AGENT_PIXEL_SCALE)
#define AGENT_PIXEL_HEIGHT (AGENT_PIXEL_ROWS * AGENT_PIXEL_SCALE)
#define AGENT_CLOCK_SPRITE_WIDTH 64
#define AGENT_CLOCK_SPRITE_HEIGHT 60
#define AGENT_CLOCK_METRIC_ICON_SIZE 24

/* Render a 32 x 39 pixel character at integer 3x scale into a caller-owned
 * ARGB8888 buffer. frame advances every 180 ms. No allocation or LVGL calls.
 * Transparent pixels are zero; offline is identical for every frame value. */
void agent_pixel_render(uint32_t *pixels, agent_kind_t provider,
                        agent_state_t state, uint64_t frame);
void agent_pixel_render_themed(uint32_t *pixels, agent_kind_t provider,
                               agent_state_t state, uint64_t frame, agent_theme_id_t theme_id);
/* Logical pixels for the dashboard and small theme previews. */
void agent_pixel_render_grid(uint32_t *pixels, agent_kind_t provider,
                             agent_state_t state, uint64_t frame, agent_theme_id_t theme_id);
/* Render one transparent clock companion at the display's native resolution.
 * Caller owns the ARGB8888 buffer and advances frame every 240 ms. */
void agent_pixel_render_clock(uint32_t *pixels, bool right, agent_theme_id_t theme_id,
                              uint64_t frame);
/* Render one static metric icon into a transparent caller-owned ARGB8888 buffer. */
void agent_pixel_render_clock_metric(uint32_t *pixels, bool tokens, uint32_t accent, uint32_t shadow);

#endif
