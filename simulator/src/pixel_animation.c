/* The default characters are based on this project's codex_pet.h / ui_clawd.ino artwork.
 * Animation is a deterministic, allocation-free series of integer rectangles.
 * Character identities belong to their respective owners; see root README. */
#include "pixel_animation.h"
#include "pixel_robot.h"
#include "agent_theme.h"
#include <stdbool.h>
#include <string.h>

typedef struct {
    uint32_t *pixels;
    int width, height, scale;
    int origin_x, origin_y;
} pixel_canvas_t;

static void block(const pixel_canvas_t *out, int x, int y, int width, int height, uint32_t color)
{
    int left = out->origin_x + x * out->scale;
    int top = out->origin_y + y * out->scale;
    int right = left + width * out->scale;
    int bottom = top + height * out->scale;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > out->width) right = out->width;
    if (bottom > out->height) bottom = out->height;
    for (int yy = top; yy < bottom; ++yy) {
        for (int xx = left; xx < right; ++xx)
            out->pixels[yy * out->width + xx] = 0xFF000000U | color;
    }
}

static void question(const pixel_canvas_t *out, int x, int y, uint32_t color)
{
    static const char *const rows[] = {".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."};
    for (int yy = 0; yy < 7; ++yy)
        for (int xx = 0; xx < 5; ++xx)
            if (rows[yy][xx] == '#') block(out, x + xx, y + yy, 1, 1, color);
}

static void spark(const pixel_canvas_t *out, int x, int y, uint32_t color)
{
    block(out, x + 1, y, 1, 3, color);
    block(out, x, y + 1, 3, 1, color);
}

static void confetti(const pixel_canvas_t *out, uint64_t frame, agent_kind_t provider,
                     const agent_theme_t *theme)
{
    uint32_t done = agent_theme_state_color(provider, AGENT_DONE);
    unsigned phase = (unsigned)(frame % 6);
    spark(out, 1, 3 + (int)(phase % 3), theme->brand);
    spark(out, 27, 7 - (int)(phase % 3), done);
    block(out, 5, 9 + (int)phase, 1, 2, agent_theme_mix(done, theme->text, 190));
    block(out, 26, 17 + (int)(phase % 4), 2, 1, agent_theme_mix(theme->brand, theme->edge, 180));
}

static void laptop(const pixel_canvas_t *out, int y, uint64_t frame, uint32_t accent,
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

static void robot(const pixel_canvas_t *out, agent_state_t state, uint64_t frame)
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
        confetti(out, frame, AGENT_CODEX, theme);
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

static void claude(const pixel_canvas_t *out, agent_state_t state, uint64_t frame)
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
        confetti(out, frame, AGENT_CLAUDE, theme);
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

/* The orange cat has a broad body and rounded cheeks. The tabby has
 * taller ears, a narrow chest, an M-shaped forehead and dark bands. */
static const char *const orange_cat_rows[] = {
    "....##.............##....",
    "...#fl#...........#lf#...",
    "...#fpl#.........#lpf#...",
    "...#fppl#.......#lppf#...",
    "...#fppflffffffflfppf#...",
    "...#fpfllfflflffllfpf#...",
    "..#fffflsslsslsllfffff#..",
    "..#ffffflsflslsflfffff#..",
    ".#fffffffslflsfffffffff#.",
    ".#sfffffffffffffffffffs#.",
    "#ssfffffffffffffffffffss#",
    "#fffffffffffffffffffffff#",
    "#ssfffffffccccccffffffss#",
    "#dfffffffccccccccffffffd#",
    ".#dffffflccccccclfffffd#.",
    "..#dfffflccccccclffffd#..",
    "...#ddffflcccccccffdd#...",
    "...#fdddddddddddddddd#...",
    "..#fffdffffcccffffdfff#..",
    ".#fffffflccccccclffffff#.",
    "#dsfffflcccccccclfffffsd#",
    "#dsfffflcccccccclfffffsd#",
    "#dffffflcccccccclfffffdd#",
    ".#dffccfcccccccccfccffd#.",
    ".#dddccddd#.#dddccddddd#.",
    "..#########.###########..",
};

static const char *const tabby_cat_rows[] = {
    ".##...............##.",
    ".#l#.............#l#.",
    ".#lp#...........#pl#.",
    ".#lpp#.........#ppl#.",
    ".#lppfl#.....#lfppl#.",
    ".#fpfllsflllfsllfpf#.",
    ".#fffllsslllssllfff#.",
    "#ffffllsfslsfsllffff#",
    "#sssfffsffsffsfffsss#",
    "#fssfffffffffffffssf#",
    "#ffsfffffffffffffsff#",
    "#fsssfffcccccfffsssf#",
    ".#dssfffcccccfffssd#.",
    ".#dfsffcccccccffsfd#.",
    "..#dfffcccccccfffd#..",
    "...#ddddccccddddd#...",
    "....#sddddddddds#....",
    "....#dsffcccffsd#....",
    "...#dfsslccclssfd#...",
    "...#dfflccccclffd#...",
    "..#dssflccccclfssd#..",
    "..#dfsslccccclssfd#..",
    "..#dffflccccclfffd#..",
    "..#dlldlfcccfldlld#..",
    "..#dllddd#.#dddlld#..",
    "...#######.#######...",
};

typedef struct {
    uint32_t outline, fur, light, shade, stripe, cream, ear, eye, iris, nose;
} cat_colors_t;

static const cat_colors_t orange_cat_colors = {
    .outline = 0x773C21, .fur = 0xF38A36, .light = 0xFFB65E, .shade = 0xD06B2E,
    .stripe = 0xAC5028, .cream = 0xFFE5B7, .ear = 0xED8C7E,
    .eye = 0x41271E, .iris = 0xAE7136, .nose = 0xA65049
};

static const cat_colors_t tabby_cat_colors = {
    .outline = 0x49372C, .fur = 0x997B62, .light = 0xB99A79, .shade = 0x755846,
    .stripe = 0x3E2D23, .cream = 0xDCC2A0, .ear = 0xB87D6F,
    .eye = 0x302820, .iris = 0xA89861, .nose = 0x87534C
};

static const cat_colors_t offline_cat_colors = {
    .outline = 0x444444, .fur = 0x959595, .light = 0xAEAEAE, .shade = 0x747474,
    .stripe = 0x5F5F5F, .cream = 0xBFBFBF, .ear = 0x818181,
    .eye = 0x353535, .iris = 0x777777, .nose = 0x707070
};

static uint32_t cat_cell_color(char cell, const cat_colors_t *colors)
{
    switch (cell) {
    case '#': return colors->outline;
    case 'l': return colors->light;
    case 'd': return colors->shade;
    case 's': return colors->stripe;
    case 'c': return colors->cream;
    case 'p': return colors->ear;
    default: return colors->fur;
    }
}

static void cat_tail(const pixel_canvas_t *out, int x, int y, bool tabby, uint64_t frame,
                     const cat_colors_t *colors)
{
    int swing = (int)(frame % 8 / 4);
    int tip_x = x + 4 - swing;
    int tip_y = y - (tabby ? 8 : 6) + swing;
    block(out, x, y, 8, 4, colors->outline);
    block(out, x + 1, y + 1, 6, 2, colors->shade);
    block(out, x + 5, y - 2, 4, 5, colors->outline);
    block(out, x + 6, y - 2, 2, 4, colors->fur);
    block(out, tip_x + 2, tip_y + 1, 4, y - tip_y, colors->outline);
    block(out, tip_x + 3, tip_y + 1, 2, y - tip_y, colors->fur);
    block(out, tip_x, tip_y, 5, 3, colors->outline);
    block(out, tip_x + 1, tip_y + 1, 4, 1, colors->shade);
    block(out, tip_x + 3, tip_y + 4, 2, 1, colors->stripe);
    block(out, x + 4, y + 1, 2, 2, colors->stripe);
}

static void cat_eye(const pixel_canvas_t *out, int x, int y, agent_state_t state, uint64_t frame,
                    const cat_colors_t *colors, uint32_t accent)
{
    if (state == AGENT_ERROR) {
        block(out, x, y, 3, 3, colors->eye);
        for (int i = 0; i < 3; ++i) {
            block(out, x + i, y + i, 1, 1, accent);
            block(out, x + 2 - i, y + i, 1, 1, accent);
        }
    } else if (state == AGENT_DONE) {
        block(out, x, y + 1, 1, 1, colors->eye);
        block(out, x + 1, y, 1, 1, colors->eye);
        block(out, x + 2, y + 1, 1, 1, colors->eye);
    } else if (state == AGENT_OFFLINE || (state == AGENT_IDLE && frame % 18 == 15)) {
        block(out, x, y + 1, 3, 1, colors->eye);
    } else {
        int glint = state == AGENT_THINKING ? (int)(frame / 3 % 3) : 1;
        block(out, x, y, 3, 3, colors->eye);
        block(out, x + glint, y, 1, 1, colors->cream);
        block(out, x + 1, y + 2, 2, 1, colors->iris);
    }
}

static void cat_paw(const pixel_canvas_t *out, int x, int y, const cat_colors_t *colors)
{
    block(out, x + 1, y, 3, 4, colors->outline);
    block(out, x, y + 1, 5, 2, colors->outline);
    block(out, x + 1, y + 1, 3, 2, colors->cream);
    block(out, x + 2, y + 2, 1, 1, colors->shade);
}

static void thought_bubble(const pixel_canvas_t *out, uint64_t frame, uint32_t accent,
                           const agent_theme_t *theme)
{
    uint32_t bubble = agent_theme_mix(theme->edge, theme->panel, 153);
    block(out, 9, 1, 14, 6, bubble);
    block(out, 11, 7, 3, 1, bubble);
    for (unsigned i = 0; i < 3; ++i)
        block(out, 11 + (int)i * 4, 3, 2, 2,
              frame % 3 == i ? accent : agent_theme_mix(accent, theme->panel, 96));
}

static void cat(const pixel_canvas_t *out, agent_kind_t provider, agent_state_t state,
                uint64_t frame, agent_theme_id_t theme_id)
{
    bool tabby = theme_id == AGENT_THEME_TABBY;
    bool offline = state == AGENT_OFFLINE;
    const cat_colors_t *colors = offline ? &offline_cat_colors :
        tabby ? &tabby_cat_colors : &orange_cat_colors;
    const agent_theme_t *theme = agent_theme_palette(theme_id, provider);
    uint32_t accent = agent_theme_palette_state_color(theme, state);
    const char *const *rows = tabby ? tabby_cat_rows : orange_cat_rows;
    size_t row_count = tabby ? sizeof(tabby_cat_rows) / sizeof(*tabby_cat_rows) :
        sizeof(orange_cat_rows) / sizeof(*orange_cat_rows);

    int shift = state == AGENT_ERROR && frame % 8 < 3 ? (int)(frame % 3) - 1 : 0;
    int top = state == AGENT_DONE && frame % 8 < 4 ? 6 : 9;
    int left = (tabby ? 4 : 2) + shift;
    int middle = 14 + shift;
    int eye_y = top + (tabby ? 9 : 10);
    int eye_spacing = tabby ? 4 : 5;
    int chin = top + (tabby ? 13 : 14);

    block(out, 7, 36, 18, 1, offline ? OFFLINE_GRID : theme->grid);
    cat_tail(out, (tabby ? 20 : 22) + shift, top + 21, tabby, frame, colors);
    for (size_t y = 0; y < row_count; ++y) {
        for (int x = 0; rows[y][x]; ++x) {
            char cell = rows[y][x];
            if (cell != '.') block(out, left + x, top + (int)y, 1, 1, cat_cell_color(cell, colors));
        }
    }

    cat_eye(out, middle - eye_spacing - 1, eye_y, state, frame, colors, accent);
    cat_eye(out, middle + eye_spacing - 1, eye_y, state, frame, colors, accent);
    block(out, middle - 1, chin - 1, 3, 1, colors->nose);
    block(out, middle, chin, 1, 1, colors->nose);
    block(out, middle - 1, chin + 1, 3, 1, colors->eye);
    block(out, middle - 2, chin, 1, 1, colors->eye);
    block(out, middle + 2, chin, 1, 1, colors->eye);
    uint32_t whisker = agent_theme_mix(colors->cream, colors->stripe, 130);
    block(out, middle - 8, chin - 1, 3, 1, whisker);
    block(out, middle + 6, chin - 1, 3, 1, whisker);
    block(out, middle - 9, chin + 1, 3, 1, whisker);
    block(out, middle + 7, chin + 1, 3, 1, whisker);

    /* The collar uses the provider's accent in both cat themes. */
    uint32_t collar = offline ? colors->shade : agent_theme_get(provider)->brand;
    block(out, middle - 5, chin + 3, 11, 1, collar);
    block(out, middle - 1, chin + 4, 3, 2, colors->outline);
    block(out, middle, chin + 4, 1, 1, offline ? colors->fur : 0xFFCC7F);

    if (state == AGENT_THINKING) {
        thought_bubble(out, frame, accent, theme);
    } else if (state == AGENT_WORKING) {
        laptop(out, 27, frame, accent, theme);
        cat_paw(out, 7, 26 - (int)(frame % 2), colors);
        cat_paw(out, 21, 25 + (int)(frame % 2), colors);
    } else if (state == AGENT_WAITING) {
        question(out, 12, 1, frame % 6 < 3 ? accent : agent_theme_mix(accent, theme->ink, 160));
        cat_paw(out, tabby ? 19 : 21, top + 17 - (int)(frame % 4 < 2) * 2, colors);
    } else if (state == AGENT_DONE) {
        confetti(out, frame, provider, theme);
    }
}

/* Round ears, eye patches and dark limbs keep the panda readable at 1x. */
static const char *const panda_rows[] = {
    "....dddd.........dddd....",
    "...ddaadd.......ddaadd...",
    "..ddaaaadd.....ddaaaadd..",
    "..ddaaaddeeeeeeeddaaadd..",
    "..dddddeehhhhhhheeddddd..",
    "...ddeehhhhhhhhhhheedd...",
    "....ehhhwwwwwwwwwhhhe....",
    "...eswwwwwwwwwwwwwwwse...",
    "..eswwwdddwwwwwdddwwwse..",
    "..eswwdddddwwwdddddwwse..",
    "..eswddddddwwwddddddwse..",
    "..eswddddddwwwddddddwse..",
    "..eswdddddwwwwwdddddwse..",
    "...eswdddwwwwwwwdddwse...",
    "...esswwwwwwwwwwwwwsse...",
    "....essswwwwwwwwwssse....",
    ".....deeeeeeeeeeeeed.....",
    ".....ddddddddddddddd.....",
    "....daadddwwwwwdddaad....",
    "....daaddwwwwwwwddaad....",
    "...daaaswwwwwwwwwsaaad...",
    "...daadswwwwwwwwwsdaad...",
    "...daadswwwwwwwwwsdaad...",
    "...daddswwwwwwwwwsddad...",
    "...dddddsswwwwwssddddd...",
    "....daaddsssssssddaad....",
    "....daaaddd...dddaaad....",
    ".....dddddd...dddddd.....",
};

typedef struct {
    uint32_t dark, dark_light, outline, shadow, coat, highlight;
} panda_colors_t;

static const panda_colors_t panda_colors = {
    .dark = 0x262C34, .dark_light = 0x53606A, .outline = 0x909AA2,
    .shadow = 0xC2CACB, .coat = 0xF0F0E8, .highlight = 0xFAFAF4
};

static const panda_colors_t offline_panda_colors = {
    .dark = 0x262626, .dark_light = 0x565656, .outline = 0x747474,
    .shadow = 0x919191, .coat = 0xB9B9B9, .highlight = 0xD7D7D7
};

static uint32_t panda_cell_color(char cell, const panda_colors_t *colors)
{
    switch (cell) {
    case 'a': return colors->dark_light;
    case 'e': return colors->outline;
    case 's': return colors->shadow;
    case 'w': return colors->coat;
    case 'h': return colors->highlight;
    default: return colors->dark;
    }
}

static void bamboo(const pixel_canvas_t *out, int x, int y, uint64_t frame,
                   const agent_theme_t *theme)
{
    int tip = x + (int)(frame / 4 % 2);
    uint32_t stem = agent_theme_mix(theme->brand, theme->ink, 170);
    uint32_t leaf = theme->brand;
    uint32_t light = agent_theme_mix(leaf, theme->text, 182);
    block(out, x, y - 8, 2, 9, stem);
    block(out, tip, y - 14, 2, 7, stem);
    block(out, x, y - 7, 2, 1, leaf);
    block(out, x, y - 3, 2, 1, leaf);
    block(out, tip, y - 11, 2, 1, leaf);
    block(out, tip - 3, y - 14, 3, 1, light);
    block(out, tip - 2, y - 13, 2, 1, leaf);
    block(out, tip + 2, y - 15, 3, 1, light);
    block(out, tip + 1, y - 14, 3, 1, leaf);
    block(out, tip + 2, y - 10, 3, 1, leaf);
    block(out, tip + 1, y - 9, 3, 1, stem);
    block(out, x - 2, y - 6, 2, 1, leaf);
    block(out, x - 1, y - 5, 2, 1, stem);
}

static void panda_paw(const pixel_canvas_t *out, int x, int y, const panda_colors_t *colors)
{
    block(out, x, y + 1, 5, 3, colors->dark);
    block(out, x + 1, y, 3, 5, colors->dark);
    block(out, x + 1, y + 1, 2, 2, colors->dark_light);
}

static void panda_eye(const pixel_canvas_t *out, int x, int y, agent_state_t state, uint64_t frame,
                      const panda_colors_t *colors, uint32_t accent)
{
    if (state == AGENT_ERROR) {
        for (int i = 0; i < 3; ++i) {
            block(out, x + i, y + i, 1, 1, accent);
            block(out, x + 2 - i, y + i, 1, 1, accent);
        }
    } else if (state == AGENT_DONE) {
        block(out, x, y + 1, 3, 1, colors->shadow);
        block(out, x + 1, y, 1, 1, colors->highlight);
    } else if (state == AGENT_OFFLINE || (state == AGENT_IDLE && frame % 18 == 15)) {
        block(out, x, y + 1, 3, 1, colors->outline);
    } else {
        int gaze = state == AGENT_THINKING ? (int)(frame / 3 % 3) : 1;
        block(out, x + gaze, y, 1, 1, colors->highlight);
        block(out, x + 1, y + 2, 2, 1, colors->dark_light);
    }
}

static void panda(const pixel_canvas_t *out, agent_kind_t provider, agent_state_t state,
                  uint64_t frame, const agent_theme_t *theme)
{
    bool offline = state == AGENT_OFFLINE;
    const panda_colors_t *colors = offline ? &offline_panda_colors : &panda_colors;
    uint32_t accent = agent_theme_palette_state_color(theme, state);
    int shift = state == AGENT_ERROR && frame % 8 < 3 ? (int)(frame % 3) - 1 : 0;
    int top = state == AGENT_DONE && frame % 8 < 4 ? 4 : 7;
    int left = 4 + shift;
    int middle = 16 + shift;

    block(out, 7, 36, 18, 1, offline ? OFFLINE_GRID : theme->grid);
    for (size_t y = 0; y < sizeof(panda_rows) / sizeof(*panda_rows); ++y) {
        for (int x = 0; panda_rows[y][x]; ++x) {
            char cell = panda_rows[y][x];
            if (cell != '.') block(out, left + x, top + (int)y, 1, 1, panda_cell_color(cell, colors));
        }
    }
    panda_eye(out, middle - 6, top + 9, state, frame, colors, accent);
    panda_eye(out, middle + 4, top + 9, state, frame, colors, accent);
    block(out, middle - 1, top + 12, 3, 1, colors->dark);
    block(out, middle, top + 13, 1, 1, colors->dark);
    block(out, middle - 1, top + 14, 3, 1, colors->dark_light);
    if (!offline) {
        uint32_t badge = agent_theme_mix(agent_theme_get(provider)->brand, colors->dark, 170);
        block(out, middle - 1, top + 17, 3, 1, badge);
        block(out, middle, top + 18, 1, 1, badge);
    }

    if (state == AGENT_THINKING) {
        thought_bubble(out, frame, accent, theme);
    } else if (state == AGENT_WORKING) {
        laptop(out, 27, frame, accent, theme);
        panda_paw(out, 7, 25 + (int)(frame % 2), colors);
        panda_paw(out, 22, 26 - (int)(frame % 2), colors);
    } else if (state == AGENT_WAITING) {
        question(out, 14, 0, frame % 6 < 3 ? accent : agent_theme_mix(accent, theme->ink, 160));
        panda_paw(out, 22, top + 18 - (int)(frame % 4 < 2) * 2, colors);
    } else if (state == AGENT_DONE) {
        confetti(out, frame, provider, theme);
    } else if (state == AGENT_IDLE) {
        bamboo(out, 25, top + 25, frame, theme);
        panda_paw(out, 23, top + 20, colors);
    }
}

static void render_actor(uint32_t *pixels, agent_kind_t provider, agent_state_t state,
                         uint64_t frame, agent_theme_id_t theme_id, int scale)
{
    if (!pixels) return;
    const pixel_canvas_t out = {pixels, AGENT_PIXEL_COLUMNS * scale, AGENT_PIXEL_ROWS * scale, scale, 0, 0};
    memset(pixels, 0, (size_t)out.width * out.height * sizeof(*pixels));
    if ((unsigned)state >= AGENT_STATE_COUNT) state = AGENT_OFFLINE;
    if (state == AGENT_OFFLINE) frame = 0;
    if (theme_id == AGENT_THEME_PANDA)
        panda(&out, provider, state, frame, agent_theme_palette(theme_id, provider));
    else if (theme_id == AGENT_THEME_ORANGE || theme_id == AGENT_THEME_TABBY)
        cat(&out, provider, state, frame, theme_id);
    else if (provider == AGENT_CLAUDE) claude(&out, state, frame);
    else robot(&out, state, frame);
}

void agent_pixel_render_grid(uint32_t *pixels, agent_kind_t provider,
                             agent_state_t state, uint64_t frame, agent_theme_id_t theme_id)
{
    render_actor(pixels, provider, state, frame, theme_id, 1);
}

void agent_pixel_render_themed(uint32_t *pixels, agent_kind_t provider,
                               agent_state_t state, uint64_t frame, agent_theme_id_t theme_id)
{
    render_actor(pixels, provider, state, frame, theme_id, AGENT_PIXEL_SCALE);
}

void agent_pixel_render(uint32_t *pixels, agent_kind_t provider,
                        agent_state_t state, uint64_t frame)
{
    agent_pixel_render_themed(pixels, provider, state, frame, AGENT_THEME_DEFAULT);
}

static void clock_sleep_mark(const pixel_canvas_t *out, bool right, uint64_t frame,
                             const agent_theme_t *theme)
{
    int rise = (int)((frame + (right ? 12 : 0)) % 28);
    if (rise >= 8) return;
    int x = 25 + rise / 4;
    int y = 7 - rise / 2;
    uint32_t color = agent_theme_mix(theme->muted, theme->ink, 156 - (unsigned)rise * 10);
    block(out, x, y, 4, 1, color);
    block(out, x + 2, y + 1, 1, 1, color);
    block(out, x + 1, y + 2, 1, 1, color);
    block(out, x, y + 3, 4, 1, color);
}

static void clock_yarn(const pixel_canvas_t *out, uint64_t frame, const agent_theme_t *theme)
{
    int step = (int)(frame / 2 % 20);
    if (step > 10) step = 20 - step;
    int x = 8 + step;
    uint32_t color = agent_theme_mix(theme->muted, theme->brand, 156);
    uint32_t shade = agent_theme_mix(theme->brand, theme->ink, 150);
    uint32_t light = agent_theme_mix(theme->text, theme->brand, 198);
    block(out, 6, 29, x, 1, theme->edge);
    block(out, x - 3, 28, 7, 1, shade);
    block(out, x - 1, 27, 4, 1, color);
    block(out, x + 2, 20, 7, 9, shade);
    block(out, x + 1, 21, 9, 7, color);
    block(out, x, 23, 11, 3, color);
    if (step % 2 == 0) {
        for (int i = 0; i < 5; ++i) {
            block(out, x + 2 + i, 22 + i, 1, 1, light);
            block(out, x + 5 + i, 21 + i, 1, 1, shade);
        }
    } else {
        for (int i = 0; i < 5; ++i) {
            block(out, x + 3 + i, 26 - i, 1, 1, light);
            block(out, x + 6 + i, 27 - i, 1, 1, shade);
        }
    }
}

static void clock_moth(const pixel_canvas_t *out, uint64_t frame, const agent_theme_t *theme)
{
    static const int rise[] = {0, 1, 2, 4, 5, 4, 2, 1};
    int x = 15 + rise[frame / 2 % 8];
    int y = 23 - rise[frame % 8];
    int lift = frame % 4 < 2 ? 3 : 1;
    uint32_t wing = agent_theme_mix(0xBFD3AD, theme->text, 182);
    uint32_t edge = agent_theme_mix(0x859570, theme->muted, 181);
    block(out, x - 6, 29, 12, 1, agent_theme_mix(theme->edge, theme->ink, 116));
    block(out, x - 6, y - lift, 3, 3, edge);
    block(out, x + 4, y - lift, 3, 3, edge);
    block(out, x - 5, y - lift + 1, 5, 2, wing);
    block(out, x + 1, y - lift + 1, 5, 2, wing);
    block(out, x - 4, y, 4, 3, wing);
    block(out, x + 1, y, 4, 3, wing);
    block(out, x - 3, y + 2, 2, 2, edge);
    block(out, x + 2, y + 2, 2, 2, edge);
    block(out, x, y - 1, 1, 5, theme->muted);
    block(out, x - 1, y - 2, 1, 1, theme->muted);
    block(out, x + 1, y - 2, 1, 1, theme->muted);
}

void agent_pixel_render_clock(uint32_t *pixels, bool right, agent_theme_id_t theme_id,
                              uint64_t frame)
{
    if (!pixels) return;
    memset(pixels, 0, AGENT_CLOCK_SPRITE_WIDTH * AGENT_CLOCK_SPRITE_HEIGHT * sizeof(*pixels));
    agent_kind_t provider = right ? AGENT_CODEX : AGENT_CLAUDE;
    const agent_theme_t *theme = agent_theme_palette(theme_id, provider);
    const pixel_canvas_t out = {pixels, AGENT_CLOCK_SPRITE_WIDTH, AGENT_CLOCK_SPRITE_HEIGHT, 2, 0, 0};
    if (theme_id == AGENT_THEME_ORANGE && right) {
        clock_yarn(&out, frame, theme);
    } else if (theme_id == AGENT_THEME_TABBY && !right) {
        clock_moth(&out, frame, theme);
    } else if (theme_id == AGENT_THEME_PANDA) {
        if (right) {
            block(&out, 8, 29, 16, 1, theme->grid);
            bamboo(&out, 13, 28, frame, theme);
            bamboo(&out, 18, 26, frame + 4, theme);
        } else {
            pixel_canvas_t actor = out;
            actor.origin_y = -14;
            uint64_t pose = frame % 28 >= 24 ? 2 : 15;
            panda(&actor, provider, AGENT_IDLE, pose, theme);
            clock_sleep_mark(&out, right, frame, theme);
        }
    } else if (theme_id == AGENT_THEME_ORANGE || theme_id == AGENT_THEME_TABBY) {
        pixel_canvas_t actor = out;
        actor.origin_y = -14;
        cat(&actor, provider, AGENT_IDLE, frame, theme_id);
    } else {
        uint32_t ground = agent_theme_mix(theme->edge, theme->ink, 148);
        block(&out, 7, 29, 18, 1, ground);
        pixel_canvas_t actor = out;
        uint64_t pose = frame % 28 >= 24 ? 2 : 15;
        if (right) {
            actor.scale = 1;
            actor.origin_x = 16;
            actor.origin_y = 19 - (int)(frame % 28 >= 13 && frame % 28 < 17);
            robot(&actor, AGENT_IDLE, pose);
        } else {
            actor.origin_y = -4;
            claude(&actor, AGENT_IDLE, pose);
        }
        clock_sleep_mark(&out, right, frame, theme);
    }
}

void agent_pixel_render_clock_metric(uint32_t *pixels, bool tokens, uint32_t accent, uint32_t shadow)
{
    enum { GRID = AGENT_CLOCK_METRIC_ICON_SIZE / 2 };
    static const char clipboard[GRID][GRID + 1] = {
        "............",
        "....####....",
        "...++++++...",
        "..++....++..",
        "..+......+..",
        "..+.....##..",
        "..+#...##+..",
        "..+##.##.+..",
        "..+.###..+..",
        "..+..#...+..",
        "..++++++++..",
        "............",
    };
    static const char stack[GRID][GRID + 1] = {
        "............",
        "....####....",
        "..##++++##..",
        ".#++####++#.",
        ".+#++++++#+.",
        "..+######+..",
        ".++......++.",
        "..##++++##..",
        ".+..####..+.",
        ".++......++.",
        "..++####++..",
        "............",
    };
    if (!pixels) return;
    memset(pixels, 0, AGENT_CLOCK_METRIC_ICON_SIZE * AGENT_CLOCK_METRIC_ICON_SIZE * sizeof(*pixels));
    const pixel_canvas_t out = {pixels, AGENT_CLOCK_METRIC_ICON_SIZE, AGENT_CLOCK_METRIC_ICON_SIZE, 2, 0, 0};
    const char (*rows)[GRID + 1] = tokens ? stack : clipboard;
    for (int y = 0; y < GRID; ++y) {
        for (int x = 0; x < GRID; ++x) {
            char cell = rows[y][x];
            if (cell != '.') block(&out, x, y, 1, 1, cell == '#' ? accent : shadow);
        }
    }
}
