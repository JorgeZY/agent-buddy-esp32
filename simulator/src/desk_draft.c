#include "desk_draft.h"
#include "utf8.h"
#include <stdio.h>
#include <string.h>

/* Use the same measured representation for pagination and painting. Never
 * replace missing characters by indistinguishable question marks. */
const char *desk_draft_line(const char *p, const lv_font_t *font, char out[DESK_DRAFT_LINE_BYTES], bool *escaped)
{
    size_t used = 0;
    int width = 0;
    while (*p) {
        uint32_t cp;
        size_t n = agent_utf8_next(p, &cp);
        if (cp == '\n') {
            p += n;
            break;
        }
        const char *display = p;
        char fallback[16];
        size_t bytes = n;
        lv_font_glyph_dsc_t glyph;
        if (cp == '\t') {
            display = "    ";
            bytes = 4;
        } else if (!lv_font_get_glyph_dsc(font, &glyph, cp, 0) || glyph.is_placeholder ||
                   !glyph.adv_w || (!glyph.box_w && cp != ' ')) {
            snprintf(fallback, sizeof(fallback), "[U+%04lX]", (unsigned long)cp);
            display = fallback;
            bytes = strlen(display);
            if (escaped) *escaped = true;
        }
        int advance = lv_text_get_width(display, (uint32_t)bytes, font, 0);
        if (width + advance > 428 || used + bytes >= DESK_DRAFT_LINE_BYTES) break;
        memcpy(out + used, display, bytes);
        width += advance;
        used += bytes;
        p += n;
    }
    out[used] = '\0';
    return p;
}

bool desk_draft_layout(desk_draft_t *layout, const agent_hub_review_t *draft, const lv_font_t *font)
{
    memset(layout, 0, sizeof(*layout));
    char line[DESK_DRAFT_LINE_BYTES];
    if (!draft->answer[0]) return false;
    for (unsigned part = 0; part < 2; ++part) {
        const char *start = part ? draft->source : draft->answer;
        const char *p = start;
        if (part) layout->source = layout->count;
        while (*p) {
            if (layout->count >= DESK_DRAFT_MAX_PAGES) return false;
            layout->offset[layout->count++] = (uint16_t)(p - start);
            for (unsigned i = 0; *p && i < DESK_DRAFT_LINES; ++i) {
                const char *next = desk_draft_line(p, font, line, &layout->escaped);
                if (next == p) return false;
                p = next;
            }
        }
    }
    return layout->count > 0;
}
