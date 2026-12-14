#include "desk_review.h"
#include "utf8.h"
#include <stdio.h>
#include <string.h>

/* Keep a compact, volatile per-terminal journal. The host can reorder slots
 * and deliver Stop + SessionEnd between two paints, so use identities and
 * the bridge completion stamp, never slot numbers or global counter deltas. */
static const agent_session_t *lookup(const agent_model_t *model, const review_entry_t *entry)
{
    for (size_t i = 0; i < agent_model_session_count(model); ++i) {
        const agent_session_t *s = &model->sessions[i];
        if (s->agent == entry->agent && !strcmp(s->session_id, entry->id)) return s;
    }
    return NULL;
}

static review_entry_t *track(desk_review_t *review, const agent_model_t *model, const agent_session_t *s)
{
    if (!s->session_id[0] || !strncmp(s->session_id, "offline-", 8)) return NULL;
    for (size_t i = 0; i < review->used; ++i) {
        review_entry_t *row = &review->entries[i];
        if (row->agent == s->agent && !strcmp(s->session_id, row->id)) return row;
    }
    if (review->frozen) return NULL;
    review_entry_t *row = NULL;
    if (review->used < AGENT_SESSION_LIMIT) row = &review->entries[review->used++];
    else {
        for (size_t i = 0; i < review->used; ++i) {
            review_entry_t *old = &review->entries[i];
            if (!lookup(model, old) && (!row || old->kind > row->kind ||
                (old->kind == row->kind && old->changed < row->changed))) row = old;
        }
        if (!row) return NULL;
        memset(row, 0, sizeof(*row));
    }
    strcpy(row->id, s->session_id);
    row->agent = s->agent;
    row->previous = AGENT_OFFLINE;
    row->kind = REVIEW_NONE;
    return row;
}

void desk_review_begin(desk_review_t *review, const agent_model_t *model, uint64_t now, int minute)
{
    memset(review, 0, sizeof(*review));
    review->started = now;
    review->epoch = model->generated_at_ms;
    review->start_minute = minute;
    for (size_t i = 0; i < agent_model_session_count(model); ++i) {
        const agent_session_t *s = &model->sessions[i];
        review_entry_t *row = track(review, model, s);
        if (!row) continue;
        row->previous = s->state;
        row->completed_ms = s->last_completed_ms;
    }
}

static void describe(review_entry_t *row, const agent_session_t *s, const agent_interaction_t *request)
{
    const char *tool = s->last_tool, *preview = s->detail;
    if (request) {
        tool = request->is_question ? "AskUserQuestion" : request->tool;
        preview = request->is_question ? request->questions[0].text : request->preview;
    }
    if (row->kind == REVIEW_DONE) {
        if (s->changed_count)
            snprintf(row->line, sizeof(row->line), "改动 %u 个文件 · %u 次工具调用",
                     (unsigned)s->changed_count, (unsigned)s->tool_count);
        else if (s->tool_count)
            snprintf(row->line, sizeof(row->line), "%u 次工具调用", (unsigned)s->tool_count);
        else strcpy(row->line, "本轮回复结束");
    } else if (tool[0] && preview[0] && strncmp(preview, "Tool: ", 6)) {
        char buf[256];
        snprintf(buf, sizeof(buf), "%.120s · %.128s", tool, preview);
        agent_utf8_copy(row->line, sizeof(row->line), buf);
    } else {
        agent_utf8_copy(row->line, sizeof(row->line), tool[0] ? tool : s->action);
    }
}

static void reorder(desk_review_t *review)
{
    review->count = 0;
    memset(review->totals, 0, sizeof(review->totals));
    for (uint8_t i = 0; i < review->used; ++i) {
        review_entry_t *row = &review->entries[i];
        if (row->kind == REVIEW_NONE) continue;
        ++review->totals[row->kind];
        int j = review->count++;
        while (j > 0) {
            const review_entry_t *prev = &review->entries[review->order[j - 1]];
            if (prev->kind < row->kind || (prev->kind == row->kind && prev->changed >= row->changed)) break;
            review->order[j] = review->order[j - 1];
            --j;
        }
        review->order[j] = i;
    }
}

void desk_review_update(desk_review_t *review, const agent_model_t *model, uint64_t now, int minute,
                        desk_request_fn request, void *owner)
{
    if (!review->frozen) {
        review->end_minute = minute;
        review->duration = now >= review->started ? now - review->started : 0;
    }
    for (size_t i = 0; i < review->used; ++i) review->entries[i].live = false;
    for (size_t i = 0; i < agent_model_session_count(model); ++i) {
        const agent_session_t *s = &model->sessions[i];
        review_entry_t *row = track(review, model, s);
        if (!row) continue;
        const agent_interaction_t *pending = request ? request(owner, s) : NULL;
        if (pending && pending->expires_ms && pending->expires_ms <= now) pending = NULL;
        row->live = s->connected;
        if (pending && !strcmp(row->request, pending->id) && pending->expires_ms &&
            (!row->expires || pending->expires_ms < row->expires)) row->expires = pending->expires_ms;
        if (review->frozen) {
            /* A frozen review may lose actions, never acquire a replacement
             * request or present a resolved error as still outstanding. */
            if ((row->kind == REVIEW_WAIT && (row->request[0] ?
                    !pending || strcmp(row->request, pending->id) : pending || s->state != AGENT_WAITING)) ||
                (row->kind == REVIEW_ERROR && s->state != AGENT_ERROR)) row->kind = REVIEW_NONE;
            continue;
        }
        bool finished = (s->last_completed_ms > row->completed_ms && s->last_completed_ms > review->epoch) ||
                        (s->state == AGENT_DONE && row->previous != AGENT_DONE &&
                         (!s->last_completed_ms || s->last_completed_ms > review->epoch));
        if (finished) row->completed = true;
        if (s->state != AGENT_ERROR) row->error = false;
        else if (row->previous != AGENT_ERROR) row->error = true;
        row->completed_ms = s->last_completed_ms;
        row->previous = s->state;
        bool fresh = pending && strcmp(row->request, pending->id);
        if (pending) strcpy(row->request, pending->id);
        else if (s->state != AGENT_WAITING) row->request[0] = '\0';
        /* A timed-out device interaction cannot become a generic actionable
         * wait simply because its independent status hook is still pending. */
        bool waiting = pending || (s->state == AGENT_WAITING && !row->request[0]);
        review_kind_t kind = waiting ? REVIEW_WAIT : row->error ? REVIEW_ERROR :
                             row->completed ? REVIEW_DONE : REVIEW_NONE;
        if (row->kind != kind || fresh || finished) {
            row->kind = kind;
            row->changed = now;
            row->minute = minute;
            row->expires = pending ? pending->expires_ms : 0;
            const char *name = agent_session_label(s);
            strcpy(row->project, name[0] ? name : agent_provider_name(s->agent));
            if (kind != REVIEW_NONE) describe(row, s, pending);
        }
    }
    for (size_t i = 0; i < review->used; ++i) {
        review_entry_t *row = &review->entries[i];
        if (!row->live && row->kind != REVIEW_DONE) row->kind = REVIEW_NONE;
    }
    reorder(review);
}
