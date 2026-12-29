#ifndef DESK_DRAFT_H
#define DESK_DRAFT_H

#include "agent_model.h"
#include "lvgl.h"

/* Worst case is one line per codepoint, including blank lines. Byte offsets
 * point into the original UTF-8 buffers, not a shortened display string. */
#define DESK_DRAFT_LINES 7
#define DESK_DRAFT_LINE_BYTES 176
#define DESK_DRAFT_MAX_PAGES ((4000 + 300) / DESK_DRAFT_LINES + 2)
typedef struct {
    uint16_t offset[DESK_DRAFT_MAX_PAGES];
    uint16_t page, count, source;
    bool escaped;
} desk_draft_t;

bool desk_draft_layout(desk_draft_t *layout, const agent_hub_review_t *draft, const lv_font_t *font);
const char *desk_draft_line(const char *p, const lv_font_t *font, char out[DESK_DRAFT_LINE_BYTES], bool *escaped);

#endif
