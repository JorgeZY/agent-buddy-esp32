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

const agent_theme_t *agent_theme_get(agent_kind_t provider)
{
    return provider == AGENT_CLAUDE ? &claude : &codex;
}

uint32_t agent_theme_state_color(agent_kind_t provider, agent_state_t state)
{
    switch (state) {
    case AGENT_WAITING: return 0xF4CC79;
    case AGENT_DONE: return 0xB7E994;
    case AGENT_ERROR: return 0xF28E8E;
    case AGENT_OFFLINE: return 0x898989;
    default: return agent_theme_get(provider)->brand;
    }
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
