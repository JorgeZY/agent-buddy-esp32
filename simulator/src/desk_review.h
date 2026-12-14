#ifndef DESK_REVIEW_H
#define DESK_REVIEW_H
#include "agent_model.h"

typedef enum { REVIEW_WAIT, REVIEW_ERROR, REVIEW_DONE, REVIEW_NONE } review_kind_t;
typedef const agent_interaction_t *(*desk_request_fn)(void *owner, const agent_session_t *s);

typedef struct {
    char id[64], project[AGENT_SESSION_LABEL_CAPACITY], line[129];
    char request[AGENT_INTERACTION_ID_BYTES];
    uint64_t completed_ms, changed, expires;
    agent_kind_t agent;
    agent_state_t previous;
    review_kind_t kind;
    int minute;
    bool completed, error, live;
} review_entry_t;

typedef struct {
    review_entry_t entries[AGENT_SESSION_LIMIT];
    uint8_t order[AGENT_SESSION_LIMIT], totals[REVIEW_NONE], count, used;
    uint64_t started, duration, epoch;
    int start_minute, end_minute;
    bool frozen;
} desk_review_t;

void desk_review_begin(desk_review_t *review, const agent_model_t *model, uint64_t now, int minute);
void desk_review_update(desk_review_t *review, const agent_model_t *model, uint64_t now, int minute,
                        desk_request_fn request, void *owner);
#endif
