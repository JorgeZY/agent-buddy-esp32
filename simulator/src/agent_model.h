#ifndef AGENT_MODEL_H
#define AGENT_MODEL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AGENT_SESSION_COUNT 3
#define AGENT_SESSION_LIMIT 30
#define AGENT_DETAIL_CAPACITY 4096
typedef enum { AGENT_CODEX = 0, AGENT_CLAUDE, AGENT_PROVIDER_COUNT } agent_kind_t;
/* The numeric order is also the demo keyboard mapping, 1 through 7. */
typedef enum {
    AGENT_THINKING, AGENT_WORKING, AGENT_WAITING, AGENT_DONE,
    AGENT_ERROR, AGENT_IDLE, AGENT_OFFLINE, AGENT_STATE_COUNT
} agent_state_t;

typedef struct {
    agent_kind_t agent;
    char session_id[64];
    char project[128];
    char action[256];
    char detail[AGENT_DETAIL_CAPACITY];
    agent_state_t state;
    bool connected, demo, elapsed_known;
    uint64_t elapsed_ms, anchor_ms;
} agent_session_t;

typedef struct {
    agent_session_t sessions[AGENT_SESSION_LIMIT];
    size_t session_count;
    size_t selected;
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
