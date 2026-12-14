#include "agent_model.h"
#include "utf8.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static const char *const names[] = {"thinking", "working", "waiting", "done", "error", "idle", "offline"};
static const char *const titles[] = {"正在思考", "正在执行", "等你确认", "本轮结束", "执行遇到问题", "准备好了", "连接已断开"};
static const char *const short_titles[] = {"思考", "执行", "待确认", "已完成", "出错", "就绪", "离线"};

const char *agent_provider_name(agent_kind_t agent)
{
    return agent == AGENT_CODEX ? "Codex" : agent == AGENT_CLAUDE ? "Claude Code" : "Unknown";
}

const char *agent_session_label(const agent_session_t *session)
{
    return session->session_name[0] ? session->session_name : session->project;
}

void agent_format_compact_tokens(char out[27], uint64_t total, const char *suffixes)
{
    uint64_t unit = 1000;
    if (total < unit) {
        snprintf(out, 27, "%" PRIu64, total);
        return;
    }
    /* Switch units when rounding would produce 1,000 of the current unit. */
    while (suffixes[1] && total >= unit * 1000 - unit / 20) {
        ++suffixes;
        unit *= 1000;
    }
    uint64_t tenth = unit / 10;
    uint64_t rounded = total / tenth + (total % tenth >= tenth / 2);
    unsigned decimal = (unsigned)(rounded % 10);
    if (decimal)
        snprintf(out, 27, "%" PRIu64 ".%u%c", rounded / 10, decimal, *suffixes);
    else
        snprintf(out, 27, "%" PRIu64 "%c", rounded / 10, *suffixes);
}

bool agent_provider_parse(const char *name, agent_kind_t *agent)
{
    if (!name || !agent) return false;
    if (!strcmp(name, "codex")) { *agent = AGENT_CODEX; return true; }
    if (!strcmp(name, "claude")) { *agent = AGENT_CLAUDE; return true; }
    return false;
}

const char *agent_state_name(agent_state_t s) { return s < AGENT_STATE_COUNT ? names[s] : "unknown"; }
const char *agent_state_title(agent_state_t s) { return s < AGENT_STATE_COUNT ? titles[s] : "未知"; }
const char *agent_state_short(agent_state_t s) { return s < AGENT_STATE_COUNT ? short_titles[s] : "未知"; }

bool agent_state_parse(const char *name, agent_state_t *out)
{
    for (int i = 0; i < AGENT_STATE_COUNT; ++i)
        if (!strcmp(name, names[i])) { *out = (agent_state_t)i; return true; }
    return false;
}

bool agent_session_running(const agent_session_t *s)
{
    return s->connected && (s->state == AGENT_THINKING || s->state == AGENT_WORKING || s->state == AGENT_WAITING);
}

uint64_t agent_session_elapsed(const agent_session_t *s, uint64_t now)
{
    return s->elapsed_ms + (agent_session_running(s) && now >= s->anchor_ms ? now - s->anchor_ms : 0);
}

void agent_session_transition(agent_session_t *s, agent_state_t state,
                              const char *action, const char *detail, uint64_t now)
{
    s->elapsed_ms = agent_session_elapsed(s, now);
    if ((s->state == AGENT_IDLE || s->state == AGENT_DONE) &&
        (state == AGENT_THINKING || state == AGENT_WORKING)) {
        s->elapsed_ms = 0;
        s->elapsed_known = true;
    }
    s->anchor_ms = now;
    s->state = state;
    s->connected = state != AGENT_OFFLINE;
    agent_utf8_copy(s->action, sizeof(s->action), action ? action : "未知");
    if (detail != s->detail)
        agent_utf8_copy(s->detail, sizeof(s->detail), detail ? detail : "");
}

void agent_format_elapsed(char *out, size_t capacity, const agent_session_t *s, uint64_t now)
{
    if (!s->elapsed_known) { snprintf(out, capacity, "--:--"); return; }
    uint64_t seconds = agent_session_elapsed(s, now) / 1000;
    if (seconds < 3600)
        snprintf(out, capacity, "%02llu:%02llu", (unsigned long long)(seconds / 60), (unsigned long long)(seconds % 60));
    else if (seconds < 360000)
        snprintf(out, capacity, "%02llu:%02llu:%02llu", (unsigned long long)(seconds / 3600),
                 (unsigned long long)(seconds / 60 % 60), (unsigned long long)(seconds % 60));
    else snprintf(out, capacity, "99h+");
}
