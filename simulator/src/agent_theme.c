#include "agent_theme.h"

/* Use the classic Agent Buddy Codex blue with dark blue panel and grid colors.
 * Claude uses Anthropic's published accents. See simulator/docs/provider-themes.md. */
static const agent_theme_t codex = {
    .background = 0x0D1527, .panel = 0x172441, .stage = 0x12203B,
    .grid = 0x253858, .edge = 0x45659B, .ink = 0x070E1C,
    .text = 0xEDF4FF, .muted = 0xA9BDDF, .brand = AGENT_BRAND_CODEX
};
static const agent_theme_t claude = {
    .background = 0x141413, .panel = 0x24211F, .stage = 0x211E1B,
    .grid = 0x302A26, .edge = 0x514239, .ink = 0x0C0B0A,
    .text = 0xFAF9F5, .muted = 0xB0AEA5, .brand = AGENT_BRAND_CLAUDE
};
static const agent_theme_t neutral_clock = {
    .background = 0x1B1C1E, .panel = 0x303133, .stage = 0x222326,
    .grid = 0x393A3D, .edge = 0x56575B, .ink = 0x141517,
    .text = 0xF0EFEB, .muted = 0xB5B5B7, .brand = 0xA5A7AA
};
static const agent_theme_t orange = {
    .background = 0x2A160B, .panel = 0x482613, .stage = 0x3A1D0D,
    .grid = 0x633717, .edge = 0xB96832, .ink = 0x1C0D07,
    .text = 0xFFF0DC, .muted = 0xE6BD98, .brand = 0xFF9546
};
static const agent_theme_t tabby = {
    .background = 0x221C17, .panel = 0x373027, .stage = 0x2B241D,
    .grid = 0x534437, .edge = 0x826C58, .ink = 0x15110E,
    .text = 0xF4E8D8, .muted = 0xCDB79F, .brand = 0xC8A17C
};
static const agent_theme_t panda = {
    .background = 0x151C19, .panel = 0x26302A, .stage = 0x1B2420,
    .grid = 0x35443B, .edge = 0x586B5E, .ink = 0x0C110F,
    .text = 0xF0F0E8, .muted = 0xBAC5B9, .brand = 0xA2BD93
};

const agent_theme_t *agent_theme_get(agent_kind_t provider)
{
    return provider == AGENT_CLAUDE ? &claude : &codex;
}

const agent_theme_t *agent_theme_palette(agent_theme_id_t id, agent_kind_t provider)
{
    if (id == AGENT_THEME_ORANGE) return &orange;
    if (id == AGENT_THEME_TABBY) return &tabby;
    if (id == AGENT_THEME_PANDA) return &panda;
    return agent_theme_get(provider);
}

const agent_theme_t *agent_theme_clock_palette(agent_theme_id_t id)
{
    if (id == AGENT_THEME_DEFAULT) return &neutral_clock;
    return agent_theme_palette(id, AGENT_CODEX);
}

uint32_t agent_theme_palette_state_color(const agent_theme_t *theme, agent_state_t state)
{
    switch (state) {
    case AGENT_WAITING: return 0xF4CC79;
    case AGENT_DONE: return 0xB7E994;
    case AGENT_ERROR: return 0xF28E8E;
    case AGENT_OFFLINE: return 0x898989;
    default: return theme->brand;
    }
}

uint32_t agent_theme_state_color(agent_kind_t provider, agent_state_t state)
{
    return agent_theme_palette_state_color(agent_theme_get(provider), state);
}

uint32_t agent_theme_mix(uint32_t foreground, uint32_t background, unsigned amount)
{
    uint32_t color = 0;
    if (amount > 255) amount = 255;
    for (unsigned shift = 0; shift <= 16; shift += 8) {
        unsigned a = (foreground >> shift) & 255U, b = (background >> shift) & 255U;
        color |= ((a * amount + b * (255U - amount)) / 255U) << shift;
    }
    return color;
}
