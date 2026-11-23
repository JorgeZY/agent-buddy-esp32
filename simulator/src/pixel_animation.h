#ifndef AGENT_PIXEL_ANIMATION_H
#define AGENT_PIXEL_ANIMATION_H

#include "agent_model.h"
#include <stdint.h>

#define AGENT_PIXEL_WIDTH 96
#define AGENT_PIXEL_HEIGHT 117

/* Render a 32 x 39 pixel character at integer 3x scale into a caller-owned
 * ARGB8888 buffer. frame advances every 180 ms. No allocation or LVGL calls.
 * Transparent pixels are zero; offline is identical for every frame value. */
void agent_pixel_render(uint32_t *pixels, agent_kind_t provider,
                        agent_state_t state, uint64_t frame);

#endif
