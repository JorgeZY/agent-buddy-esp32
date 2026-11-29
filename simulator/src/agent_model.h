#ifndef AGENT_MODEL_H
#define AGENT_MODEL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AGENT_SESSION_COUNT 3
#define AGENT_SESSION_LIMIT 30
#define AGENT_SESSION_LABEL_CAPACITY 128
#define AGENT_DETAIL_CAPACITY 4096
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

typedef struct {
    agent_kind_t agent;
    char session_id[64];
    char project[AGENT_SESSION_LABEL_CAPACITY];
    char session_name[AGENT_SESSION_LABEL_CAPACITY];
    char action[256];
    char detail[AGENT_DETAIL_CAPACITY];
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
    char detail[1537];
    bool is_question;
    size_t question_count;
    agent_interaction_question_t questions[AGENT_INTERACTION_QUESTION_LIMIT];
} agent_interaction_t;

typedef struct {
    agent_session_t sessions[AGENT_SESSION_LIMIT];
    size_t session_count;
    size_t selected;
    agent_daily_completed_t daily_completed;
    agent_daily_tokens_t daily_tokens;
    agent_token_history_t token_history;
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
#endif
