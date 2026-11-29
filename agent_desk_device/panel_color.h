#ifndef AGENT_DESK_PANEL_COLOR_H
#define AGENT_DESK_PANEL_COLOR_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#define AGENT_PANEL_GAMMA_X100 135U

typedef struct {
    uint16_t red_green[32 * 64];
    uint16_t blue[32];
} agent_panel_color_t;

static inline uint8_t agent_panel_color_level(unsigned level, unsigned maximum)
{
    unsigned corrected = (unsigned)lroundf(powf((float)level / maximum,
                                               AGENT_PANEL_GAMMA_X100 / 100.0f) * maximum);
    /* Match the original board calibration's nonzero floor for shadow detail. */
    return (uint8_t)(level && !corrected ? 1 : corrected);
}

static inline void agent_panel_color_init(agent_panel_color_t *color)
{
    uint16_t green[64];
    for (unsigned i = 0; i < 64; ++i) green[i] = (uint16_t)agent_panel_color_level(i, 63) << 5;
    for (unsigned i = 0; i < 32; ++i) {
        uint16_t level = agent_panel_color_level(i, 31);
        color->blue[i] = __builtin_bswap16(level);
        uint16_t red = level << 11;
        for (unsigned j = 0; j < 64; ++j) color->red_green[i * 64 + j] = __builtin_bswap16(red | green[j]);
    }
}

/* Write the corrected pixels in LCD wire order so the QSPI driver can use the tile directly. */
static inline void agent_panel_color_prepare_tile(const agent_panel_color_t *color, uint16_t *tile, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        uint16_t pixel = tile[i];
        tile[i] = color->red_green[pixel >> 5] | color->blue[pixel & 0x1F];
    }
}

#endif
