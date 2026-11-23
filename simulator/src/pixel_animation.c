/* Pixel characters based on this project's codex_pet.h / ui_clawd.ino artwork.
 * Animation is a deterministic, allocation-free series of integer rectangles.
 * Character identities belong to their respective owners; see root README. */
#include "pixel_animation.h"
#include "pixel_robot.h"
#include "agent_theme.h"
#include <stdbool.h>
#include <string.h>

static void block(uint32_t *out, int x, int y, int width, int height, uint32_t color)
{
    for (int yy = y; yy < y + height; ++yy) {
        if (yy < 0 || yy >= 39) continue;
        for (int xx = x; xx < x + width; ++xx) {
            if (xx < 0 || xx >= 32) continue;
            for (int dy = 0; dy < 3; ++dy)
                for (int dx = 0; dx < 3; ++dx)
                    out[(yy * 3 + dy) * AGENT_PIXEL_WIDTH + xx * 3 + dx] = 0xFF000000U | color;
        }
    }
}

static void question(uint32_t *out, int x, int y, uint32_t color)
{
    static const char *const rows[] = {".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."};
    for (int yy = 0; yy < 7; ++yy)
        for (int xx = 0; xx < 5; ++xx)
            if (rows[yy][xx] == '#') block(out, x + xx, y + yy, 1, 1, color);
}

static void spark(uint32_t *out, int x, int y, uint32_t color)
{
    block(out, x + 1, y, 1, 3, color);
    block(out, x, y + 1, 3, 1, color);
}

static void confetti(uint32_t *out, uint64_t frame, agent_kind_t provider)
{
    const agent_theme_t *theme = agent_theme_get(provider);
    uint32_t done = agent_theme_state_color(provider, AGENT_DONE);
    unsigned phase = (unsigned)(frame % 6);
    spark(out, 1, 3 + (int)(phase % 3), theme->brand);
    spark(out, 27, 7 - (int)(phase % 3), done);
    block(out, 5, 9 + (int)phase, 1, 2, agent_theme_mix(done, theme->text, 190));
    block(out, 26, 17 + (int)(phase % 4), 2, 1, agent_theme_mix(theme->brand, theme->edge, 180));
}

static void laptop(uint32_t *out, int y, uint64_t frame, uint32_t accent,
                   const agent_theme_t *theme)
{
    block(out, 6, y, 22, 8, theme->edge);
    block(out, 7, y + 1, 20, 6, agent_theme_mix(theme->brand, theme->edge, 108));
    block(out, 8, y + 2, 18, 4, theme->ink);
    block(out, 10, y + 3, 2, 1, accent);
    block(out, 11, y + 4, 2, 1, accent);
    block(out, 16, y + 4, frame % 3 == 0 ? 6 : 3, 1, agent_theme_mix(accent, theme->text, 220));
    block(out, 5, y + 8, 24, 1, theme->muted);
    block(out, 7, y + 9, 20, 1, theme->edge);
}

enum {
    OFFLINE_INK = 0x080808,
    OFFLINE_PANEL = 0x1B1B1B,
    OFFLINE_GRID = 0x262626,
    OFFLINE_HIGHLIGHT = 0xFFFFFF
};

static uint32_t robot_color(char ch, bool offline, const agent_theme_t *theme)
{
    if (offline) {
        uint32_t gray = agent_theme_state_color(AGENT_CODEX, AGENT_OFFLINE);
        switch (ch) {
        case 'K': case 'k': return agent_theme_mix(gray, OFFLINE_INK, 80);
        case 'N': return OFFLINE_PANEL;
        case 'L': return gray;
        case 'C': return agent_theme_mix(gray, OFFLINE_HIGHLIGHT, 195);
        case 'D': case 'e': return agent_theme_mix(gray, OFFLINE_INK, 130);
        default: return agent_theme_mix(gray, OFFLINE_INK, 180);
        }
    }
    switch (ch) {
    case 'K': case 'k': return theme->edge;
    case 'N': return theme->ink;
    case 'L': return theme->brand;
    case 'C': return theme->text;
    case 'D': case 'e': return agent_theme_mix(theme->brand, theme->ink, 110);
    default: return agent_theme_mix(theme->brand, theme->ink, 185);
    }
}

static void robot(uint32_t *out, agent_state_t state, uint64_t frame)
{
    const agent_theme_t *theme = agent_theme_get(AGENT_CODEX);
    bool offline = state == AGENT_OFFLINE;
    uint32_t accent = agent_theme_state_color(AGENT_CODEX, state);
    int shake = state == AGENT_ERROR && frame % 8 < 3 ? (int)(frame % 3) - 1 : 0;
    for (int y = 0; y < 39; ++y) {
        for (int x = 0; x < 32; ++x) {
            char ch = AGENT_ROBOT_PIXELS[y][x];
            if (ch == '.') continue;
            bool arm = ch == 'k' || ch == 'b' || ch == 'e';
            int lift = arm && state == AGENT_DONE ? 4 + (int)(frame % 2) :
                       arm && state == AGENT_WORKING ? (int)(frame % 2) * 2 :
                       arm && state == AGENT_WAITING && x > 16 ? (int)(frame % 4 < 2) * 2 : 0;
            block(out, x + shake, y - lift, 1, 1, robot_color(ch, offline, theme));
        }
    }
    if (state == AGENT_THINKING) {
        for (int i = 0; i < 3; ++i)
            block(out, 11 + i * 5, 16 - (frame % 3 == (unsigned)i ? 2 : 0), 2, 2, accent);
        block(out, 12, 22, 3 + (int)(frame % 5) * 2, 1, agent_theme_mix(accent, theme->ink, 100));
    } else if (state == AGENT_DONE) {
        for (int i = 0; i < 5; ++i) {
            int rise = i < 3 ? 2 - i : i - 2;
            block(out, 11 + i, 14 + rise, 1, 2, accent);
            block(out, 20 + i, 14 + rise, 1, 2, accent);
        }
        confetti(out, frame, AGENT_CODEX);
    } else if (state == AGENT_ERROR) {
        for (int i = 0; i < 5; ++i) {
            block(out, 11 + i + shake, 14 + i, 1, 1, accent);
            block(out, 15 - i + shake, 14 + i, 1, 1, accent);
            block(out, 20 + i + shake, 14 + i, 1, 1, accent);
            block(out, 24 - i + shake, 14 + i, 1, 1, accent);
        }
    } else if (state == AGENT_WAITING) {
        question(out, 15, 13, frame % 6 < 3 ? accent : agent_theme_mix(accent, theme->ink, 160));
    } else if (state == AGENT_IDLE) {
        bool blink = frame % 18 == 15;
        int gaze = frame % 18 < 6 ? -1 : frame % 18 < 12 ? 1 : 0;
        block(out, 12 + gaze, blink ? 17 : 15, 3, blink ? 1 : 3, accent);
        block(out, 21 + gaze, blink ? 17 : 15, 3, blink ? 1 : 3, accent);
    } else if (!offline) {
        for (int i = 0; i < 4; ++i) {
            block(out, 11 + i, 13 + i, 1, 1, accent);
            block(out, 11 + i, 19 - i, 1, 1, accent);
        }
        if (frame % 4 < 2) block(out, 19, 18, 5, 2, accent);
    } else {
        block(out, 12, 16, 4, 1, accent);
        block(out, 20, 16, 4, 1, accent);
    }
    if (state == AGENT_WORKING) laptop(out, 27, frame, accent, theme);
}

static void claude(uint32_t *out, agent_state_t state, uint64_t frame)
{
    const agent_theme_t *theme = agent_theme_get(AGENT_CLAUDE);
    bool offline = state == AGENT_OFFLINE;
    uint32_t accent = agent_theme_state_color(AGENT_CLAUDE, state);
    uint32_t orange = offline ? accent : theme->brand;
    uint32_t shadow = agent_theme_mix(orange, offline ? OFFLINE_INK : theme->background, 176);
    uint32_t light = agent_theme_mix(orange, offline ? OFFLINE_HIGHLIGHT : theme->text, 170);
    uint32_t eye = offline ? OFFLINE_PANEL : theme->background;
    if (state == AGENT_ERROR || state == AGENT_DONE)
        eye = agent_theme_mix(accent, theme->ink, 70);
    int jump = state == AGENT_DONE ? (frame % 8 < 4 ? 3 : 0) : 0;
    int shift = state == AGENT_ERROR && frame % 8 < 3 ? (int)(frame % 3) - 1 : 0;
    int top = 14 - jump;
    int arm_y = top + 6;
    if (state == AGENT_DONE) arm_y = top - 3 + (int)(frame % 2);
    if (state == AGENT_WORKING) top += (int)(frame % 2);

    /* Wide square face, side mitts and four short feet keep the familiar
     * orange crab silhouette legible even at the screen's native resolution. */
    block(out, 6 + shift, top, 20, 13, shadow);
    block(out, 8 + shift, top, 18, 12, orange);
    block(out, 8 + shift, top, 18, 1, light);
    block(out, 5 + shift, top + 2, 1, 10, shadow);
    block(out, 2 + shift, arm_y, 4, 4, shadow);
    block(out, 3 + shift, arm_y, 3, 3, orange);
    int wave = state == AGENT_WAITING ? (int)(frame % 4 < 2) * 3 : 0;
    block(out, 26 + shift, arm_y - wave, 4, 4, orange);
    for (int i = 0; i < 4; ++i) {
        int x = 7 + i * 5 + shift;
        block(out, x, top + 12, 2, 5, orange);
        block(out, x, top + 16, 3, 1, shadow);
    }
    block(out, 9, 36, 16, 1, offline ? OFFLINE_GRID : theme->grid);

    if (state == AGENT_DONE) {
        for (int i = 0; i < 4; ++i) {
            int dy = i == 0 || i == 3 ? 1 : 0;
            block(out, 9 + i, top + 5 + dy, 1, 1, eye);
            block(out, 20 + i, top + 5 + dy, 1, 1, eye);
        }
        confetti(out, frame, AGENT_CLAUDE);
    } else if (state == AGENT_ERROR) {
        for (int i = 0; i < 3; ++i) {
            block(out, 9 + i + shift, top + 4 + i, 1, 1, eye);
            block(out, 11 - i + shift, top + 4 + i, 1, 1, eye);
            block(out, 20 + i + shift, top + 4 + i, 1, 1, eye);
            block(out, 22 - i + shift, top + 4 + i, 1, 1, eye);
        }
        block(out, 15 + shift, top + 9, 3, 1, shadow);
    } else {
        bool blink = offline || (state == AGENT_IDLE && frame % 18 == 15);
        int look = state == AGENT_THINKING ? (int)(frame / 4 % 3) - 1 : 0;
        block(out, 9 + look, top + 4 + (blink ? 1 : 0), 3, blink ? 1 : 3, eye);
        block(out, 20 + look, top + 4 + (blink ? 1 : 0), 3, blink ? 1 : 3, eye);
    }

    if (state == AGENT_THINKING) {
        uint32_t bubble = agent_theme_mix(theme->edge, theme->panel, 153);
        block(out, 8, 3, 16, 6, bubble);
        block(out, 11, 9, 3, 1, bubble);
        block(out, 10, 10, 2, 1, bubble);
        for (unsigned i = 0; i < 3; ++i)
            block(out, 11 + (int)i * 4, 5, 2, 2,
                  frame % 3 == i ? accent : agent_theme_mix(accent, theme->panel, 96));
        block(out, 25, top + 3, 3, 3, orange);
    } else if (state == AGENT_WAITING) {
        question(out, 14, 3, frame % 6 < 3 ? accent : agent_theme_mix(accent, theme->ink, 160));
    } else if (state == AGENT_WORKING) {
        laptop(out, 26, frame, accent, theme);
        /* Alternating hands are drawn over the keyboard edge. */
        block(out, 6, 26 - (int)(frame % 2), 3, 2, orange);
        block(out, 24, 25 + (int)(frame % 2), 3, 2, orange);
    }
}

void agent_pixel_render(uint32_t *pixels, agent_kind_t provider,
                        agent_state_t state, uint64_t frame)
{
    if (!pixels) return;
    memset(pixels, 0, AGENT_PIXEL_WIDTH * AGENT_PIXEL_HEIGHT * sizeof(*pixels));
    if ((unsigned)state >= AGENT_STATE_COUNT) state = AGENT_OFFLINE;
    if (state == AGENT_OFFLINE) frame = 0;
    if (provider == AGENT_CLAUDE) claude(pixels, state, frame);
    else robot(pixels, state, frame);
}
