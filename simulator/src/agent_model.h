#ifndef AGENT_MODEL_H
#define AGENT_MODEL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define AGENT_SESSION_COUNT 3
#define AGENT_SESSION_LIMIT 30
#define AGENT_SESSION_LABEL_CAPACITY 128
#define AGENT_DETAIL_CAPACITY 4096
#define AGENT_PAST_TOOL_LIMIT 4
#define AGENT_WORKER_LIMIT 8
#define AGENT_CONTEXT_SAMPLES 12
#define AGENT_TOOL_NAME_CAPACITY 121
#define AGENT_CHANGED_FILE_LIMIT 5
#define AGENT_CHANGED_FILE_CAPACITY 256
#define AGENT_TOKEN_HISTORY_DAYS 30
#define AGENT_TOKEN_HISTORY_MODELS 32
#define AGENT_TOKEN_MODEL_CAPACITY 64
#define AGENT_INTERACTION_LIMIT 8
#define AGENT_INTERACTION_QUESTION_LIMIT 4
#define AGENT_INTERACTION_OPTION_LIMIT 4
#define AGENT_INTERACTION_ID_BYTES 33
typedef enum { AGENT_CODEX = 0, AGENT_CLAUDE, AGENT_PROVIDER_COUNT } agent_kind_t;
/* The numeric order is also the demo keyboard mapping, 1 through 7. */
typedef enum {
    AGENT_THINKING, AGENT_WORKING, AGENT_WAITING, AGENT_DONE,
    AGENT_ERROR, AGENT_IDLE, AGENT_OFFLINE, AGENT_STATE_COUNT
} agent_state_t;

typedef enum { AGENT_RESULT_UNKNOWN, AGENT_RESULT_OK, AGENT_RESULT_FAILED } agent_tool_status_t;

typedef struct {
    agent_tool_status_t status;
    uint32_t duration_ms;
    bool duration_known;
} agent_tool_outcome_t;

typedef struct {
    char name[AGENT_TOOL_NAME_CAPACITY];
    char preview[513];
    agent_tool_outcome_t outcome;
} agent_past_tool_t;

typedef struct {
    char id[25], role[41], tool[AGENT_TOOL_NAME_CAPACITY], preview[161];
    agent_state_t state;
    uint32_t elapsed_seconds;
} agent_worker_t;

typedef struct {
    /* Nonzero tokens selects a trend relative to peak, never window usage. */
    uint32_t tokens, peak;
    uint8_t samples[AGENT_CONTEXT_SAMPLES], count, before, after;
    bool compacting : 1, has_before : 1, has_after : 1;
} agent_context_t;

typedef struct {
    agent_kind_t agent;
    char session_id[64];
    char project[AGENT_SESSION_LABEL_CAPACITY];
    char session_name[AGENT_SESSION_LABEL_CAPACITY];
    char action[256];
    char detail[AGENT_DETAIL_CAPACITY];
    char last_tool[AGENT_TOOL_NAME_CAPACITY];
    uint32_t tool_count;
    agent_tool_outcome_t last_outcome;
    size_t previous_count;
    agent_past_tool_t previous_tools[AGENT_PAST_TOOL_LIMIT];
    size_t changed_count;
    char changed_files[AGENT_CHANGED_FILE_LIMIT][AGENT_CHANGED_FILE_CAPACITY];
    uint64_t last_completed_ms;
    agent_context_t context;
    uint8_t worker_count;
    agent_worker_t workers[AGENT_WORKER_LIMIT];
    agent_state_t state;
    bool connected, demo, elapsed_known;
    uint64_t elapsed_ms, anchor_ms;
} agent_session_t;

typedef struct {
    /* ISO local date from the host bridge. An empty date means counts are unknown. */
    char date[11];
    uint32_t counts[AGENT_PROVIDER_COUNT];
} agent_daily_completed_t;

typedef struct {
    /* ISO local date from the host bridge. An empty date means usage is unknown. */
    char date[11];
    uint64_t total;
} agent_daily_tokens_t;

typedef struct {
    char date[11];
    uint64_t tokens[AGENT_TOKEN_HISTORY_MODELS];
} agent_token_day_t;

typedef struct {
    bool available;
    size_t count, model_count;
    /* An empty identifier means unknown. "*" groups models beyond the limit. */
    char models[AGENT_TOKEN_HISTORY_MODELS][AGENT_TOKEN_MODEL_CAPACITY];
    /* Dates are the bridge host's local dates, oldest first. */
    agent_token_day_t days[AGENT_TOKEN_HISTORY_DAYS];
} agent_token_history_t;

typedef struct {
    char label[129];
    char description[257];
} agent_interaction_option_t;

typedef struct {
    char text[513];
    size_t option_count;
    bool multi_select;
    agent_interaction_option_t options[AGENT_INTERACTION_OPTION_LIMIT];
} agent_interaction_question_t;

typedef struct {
    char id[AGENT_INTERACTION_ID_BYTES];
    char session_id[40];
    char project[AGENT_SESSION_LABEL_CAPACITY];
    char tool[121];
    char preview[513];
    char detail[1537];
    /* Local monotonic deadline. Zero means an older bridge provided no TTL. */
    uint64_t expires_ms;
    bool is_question;
    size_t question_count;
    agent_interaction_question_t questions[AGENT_INTERACTION_QUESTION_LIMIT];
} agent_interaction_t;

/* Presentation only. Keys below are opaque screen-local markers for deduplication.
 * They cannot be used to look up letters, routes or approvals. */
#define AGENT_HUB_SLOTS 3
#define AGENT_HUB_LIMIT 6
typedef enum {
    HUB_OPEN, HUB_ACCEPTED, HUB_WORKING, HUB_REPLIED, HUB_DONE,
    HUB_DECLINED, HUB_CANCELLED, HUB_EXPIRED, HUB_STAGE_COUNT
} agent_hub_stage_t;
typedef enum { HUB_IN, HUB_OUT, HUB_SIDES } agent_hub_side_t;
/* The other member can choose a local Agent to carry their question.
 * Neither the picture nor the optional role is used for routing. */
typedef struct {
    uint8_t avatar[128];
    char role[81];
    bool visible;
} agent_hub_visitor_t;
typedef enum {
    HUB_OP_NONE, HUB_OP_START, HUB_OP_REVIEW, HUB_OP_STARTING, HUB_OP_STARTED,
    HUB_OP_LOADING, HUB_OP_SENDING, HUB_OP_SENT, HUB_OP_FAILED, HUB_OP_QUEUE, HUB_OP_QUEUED, HUB_OP_COUNT
} agent_hub_op_t;

#define AGENT_HUB_TICKET 33
/* Only one full draft is held at a time, in the existing PSRAM arenas. */
typedef struct {
    char ticket[AGENT_HUB_TICKET], send[AGENT_HUB_TICKET];
    char answer[4000 * 4 + 1], source[300 * 4 + 1];
} agent_hub_review_t;

typedef struct {
    char key[17], peer[81], role[81], topic[241];
    agent_hub_op_t op;
    char ticket[AGENT_HUB_TICKET];
    char mission[961]; /* role description at the time of delegation, up to 240 UTF-8 characters */
    uint8_t avatar[128];
    agent_hub_visitor_t visitor;
    agent_hub_stage_t stage;
} agent_hub_question_t;
typedef enum { HUB_SEND, HUB_ACCEPT, HUB_REPLY, HUB_REVIEW } agent_hub_kind_t;
typedef struct {
    char peer[41], role[41];
    uint8_t avatar[128]; /* two palette indices per byte, high nibble first */
    agent_hub_visitor_t visitor;
    agent_hub_kind_t kind;
} agent_hub_slot_t;

typedef struct {
    bool available;
    uint16_t pending;
    uint8_t count;
    agent_hub_slot_t slots[AGENT_HUB_SLOTS];
    char stream[17], notice[17];
    uint8_t size[HUB_SIDES];
    agent_hub_question_t rows[HUB_SIDES][AGENT_HUB_LIMIT];
    char draft[17];
    agent_hub_review_t review;
} agent_hub_t;

static inline const agent_hub_question_t *agent_hub_find(const agent_hub_t *hub,
                                                         unsigned side, const char *key)
{
    if (!hub->available || side >= HUB_SIDES || !hub->stream[0] || !key[0]) return NULL;
    for (unsigned i = 0; i < hub->size[side] && i < AGENT_HUB_LIMIT; ++i)
        if (!strcmp(hub->rows[side][i].key, key)) return &hub->rows[side][i];
    return NULL;
}

/* Serial actions carry only a one-use capability. Check the current live
 * frame again at the output boundary, not just the row that received touch. */
static inline bool agent_hub_allows(const agent_hub_t *hub, const char *ticket, const char *action)
{
    if (!hub->available || !hub->stream[0] || !ticket || !action ||
        strlen(ticket) != AGENT_HUB_TICKET - 1 || strspn(ticket, "0123456789abcdef") != AGENT_HUB_TICKET - 1)
        return false;
    const agent_hub_review_t *view = &hub->review;
    for (unsigned i = 0; i < hub->size[HUB_IN] && i < AGENT_HUB_LIMIT; ++i) {
        const agent_hub_question_t *q = &hub->rows[HUB_IN][i];
        if (q->stage > HUB_WORKING) continue;
        if (view->send[0]) {
            if (q->stage == HUB_WORKING && q->op == HUB_OP_REVIEW && view->answer[0] &&
                !strcmp(q->ticket, view->ticket) && !strcmp(ticket, view->send))
                return !strcmp(action, "send") || !strcmp(action, "close");
        } else if (!strcmp(ticket, q->ticket)) {
            return ((q->op == HUB_OP_START || q->op == HUB_OP_QUEUE) && !strcmp(action, "start")) ||
                   (q->op == HUB_OP_REVIEW && q->stage == HUB_WORKING && !strcmp(action, "review"));
        }
    }
    return false;
}

typedef struct {
    agent_session_t sessions[AGENT_SESSION_LIMIT];
    size_t session_count;
    uint64_t generated_at_ms;
    size_t selected;
    agent_daily_completed_t daily_completed;
    agent_daily_tokens_t daily_tokens;
    agent_token_history_t token_history;
    agent_hub_t hub;
    size_t interaction_count;
    agent_interaction_t interactions[AGENT_INTERACTION_LIMIT];
} agent_model_t;

/* Existing callers may construct a model with only the original three slots. */
static inline size_t agent_model_session_count(const agent_model_t *model)
{
    size_t count = model->session_count;
    return count >= AGENT_SESSION_COUNT && count <= AGENT_SESSION_LIMIT ? count : AGENT_SESSION_COUNT;
}

const char *agent_provider_name(agent_kind_t agent);
const char *agent_session_label(const agent_session_t *session);
bool agent_provider_parse(const char *name, agent_kind_t *agent);
const char *agent_state_name(agent_state_t state);
const char *agent_state_title(agent_state_t state);
const char *agent_state_short(agent_state_t state);
bool agent_state_parse(const char *name, agent_state_t *state);
bool agent_session_running(const agent_session_t *session);
uint64_t agent_session_elapsed(const agent_session_t *session, uint64_t now_ms);
void agent_session_transition(agent_session_t *session, agent_state_t state,
                              const char *action, const char *detail, uint64_t now_ms);
void agent_format_elapsed(char *out, size_t capacity, const agent_session_t *session, uint64_t now_ms);
void agent_format_compact_tokens(char out[27], uint64_t total, const char *suffixes);
#endif
