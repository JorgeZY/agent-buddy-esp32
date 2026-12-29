#include "live_source.h"
#include "demo_source.h"
#include "utf8.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void live_source_init(live_source_t *source, agent_model_t *model, uint64_t now)
{
    memset(source, 0, sizeof(*source));
    memset(model, 0, sizeof(*model));
    source->stale = true;
    model->session_count = AGENT_SESSION_COUNT;
    for (size_t i = 0; i < AGENT_SESSION_COUNT; ++i) {
        agent_session_t *s = &model->sessions[i];
        s->agent = i == 0 ? AGENT_CODEX : AGENT_CLAUDE;
        snprintf(s->session_id, sizeof(s->session_id), "offline-%s-%u", i == 0 ? "codex" : "claude", (unsigned)i + 1);
        agent_utf8_copy(s->project, sizeof(s->project), agent_provider_name(s->agent));
        agent_session_transition(s, AGENT_OFFLINE, "等待连接", "", now);
    }
}

static bool expire_interactions(agent_model_t *model, uint64_t now)
{
    size_t kept = 0;
    for (size_t i = 0; i < model->interaction_count; ++i) {
        const agent_interaction_t *request = &model->interactions[i];
        if (request->expires_ms && request->expires_ms <= now) continue;
        if (kept != i) model->interactions[kept] = *request;
        ++kept;
    }
    if (kept == model->interaction_count) return false;
    memset(model->interactions + kept, 0, (model->interaction_count - kept) * sizeof(*model->interactions));
    model->interaction_count = kept;
    return true;
}

bool live_source_expire(live_source_t *source, agent_model_t *model, uint64_t now)
{
    if (!source->has_snapshot || source->stale) return false;
    if (now < source->expires_ms) return expire_interactions(model, now);
    size_t count = agent_model_session_count(model);
    for (size_t i = 0; i < count; ++i) {
        agent_session_t *s = &model->sessions[i];
        if (s->connected)
            agent_session_transition(s, AGENT_OFFLINE, "实时状态未知", s->detail, source->expires_ms);
    }
    memset(model->interactions, 0, model->interaction_count * sizeof(*model->interactions));
    model->interaction_count = 0;
    memset(&model->hub, 0, sizeof(model->hub));
    source->stale = true;
    source->sound_events = 0;
    return true;
}

bool live_source_accept(live_source_t *source, agent_model_t *model, agent_model_t *incoming,
                        uint64_t generated, uint64_t age, uint64_t now)
{
    if (incoming->interaction_count > AGENT_INTERACTION_LIMIT || age >= AGENT_LIVE_STALE_MS ||
        (source->has_snapshot && generated <= source->generated_at_ms)) return false;
    size_t old_count = agent_model_session_count(model);
    size_t count = agent_model_session_count(incoming);
    size_t old_selected = model->selected < old_count ? model->selected : 0;
    const agent_session_t *selected = &model->sessions[old_selected];
    incoming->selected = old_selected < count ? old_selected : count - 1;
    for (size_t i = 0; i < count; ++i) {
        agent_session_t *s = &incoming->sessions[i];
        if (agent_session_running(s)) s->elapsed_ms += age;
        if (s->agent == selected->agent && !strcmp(s->session_id, selected->session_id)) incoming->selected = i;
    }
    if (!incoming->daily_completed.date[0]) incoming->daily_completed = model->daily_completed;
    if (!incoming->daily_tokens.date[0]) incoming->daily_tokens = model->daily_tokens;
    if (!incoming->token_history.available) incoming->token_history = model->token_history;
    expire_interactions(incoming, now + age);
    for (size_t i = 0; i < incoming->interaction_count; ++i) {
        agent_interaction_t *request = &incoming->interactions[i];
        if (request->expires_ms) request->expires_ms -= age;
        for (size_t j = 0; j < model->interaction_count; ++j) {
            const agent_interaction_t *old = &model->interactions[j];
            if (!strcmp(old->id, request->id) && old->expires_ms &&
                (!request->expires_ms || old->expires_ms < request->expires_ms))
                request->expires_ms = old->expires_ms;
        }
    }
    expire_interactions(incoming, now);
    /* A draft has a local cursor independent of the Hub's incoming/replied
     * notice. Opening and closing the preview must not ring a second time. */
    agent_hub_t *hub = &incoming->hub;
    const agent_hub_t *previous = &model->hub;
    if (hub->available && previous->available && !strcmp(hub->stream, previous->stream)) {
        const agent_hub_question_t *current = agent_hub_find(hub, HUB_IN, previous->draft);
        if (!strcmp(hub->notice, previous->notice) && current &&
            (current->op == HUB_OP_REVIEW || current->op == HUB_OP_LOADING))
            strcpy(hub->draft, previous->draft);
        for (unsigned i = 0; i < hub->size[HUB_IN] && i < AGENT_HUB_LIMIT; ++i) {
            const agent_hub_question_t *q = &hub->rows[HUB_IN][i];
            if (q->op != HUB_OP_REVIEW) continue;
            const agent_hub_question_t *old = agent_hub_find(previous, HUB_IN, q->key);
            if (old && old->op != HUB_OP_REVIEW && old->op != HUB_OP_LOADING) {
                strcpy(hub->draft, q->key);
                break;
            }
        }
    }
    /* Compare the two existing buffers before replacing the stable model.
     * Startup and recovery after a lost lease only establish a baseline. */
    if (source->has_snapshot && !source->stale && now < source->expires_ms)
        source->sound_events |= desk_sound_changes(model, incoming, now);
    else source->sound_events = 0;
    /* The UI holds a stable model pointer. Avoid copying unused slots from
     * the scratch buffer on every heartbeat, and clear slots that just left. */
    memcpy(model->sessions, incoming->sessions, count * sizeof(*model->sessions));
    if (old_count > count) memset(model->sessions + count, 0, (old_count - count) * sizeof(*model->sessions));
    model->session_count = count;
    model->generated_at_ms = incoming->generated_at_ms;
    model->selected = incoming->selected;
    model->daily_completed = incoming->daily_completed;
    model->daily_tokens = incoming->daily_tokens;
    model->token_history = incoming->token_history;
    model->hub = incoming->hub;
    size_t requests = incoming->interaction_count;
    memcpy(model->interactions, incoming->interactions, requests * sizeof(*model->interactions));
    if (model->interaction_count > requests)
        memset(model->interactions + requests, 0, (model->interaction_count - requests) * sizeof(*model->interactions));
    model->interaction_count = requests;
    source->generated_at_ms = generated;
    source->expires_ms = now + AGENT_LIVE_STALE_MS - age;
    source->has_snapshot = true;
    source->stale = false;
    return true;
}

bool live_source_tick(live_source_t *source, agent_model_t *model, const char *path,
                      uint64_t now, uint64_t wall, char *error, size_t cap)
{
    if (cap) error[0] = '\0';
    bool changed = live_source_expire(source, model, now);
    if (now < source->next_poll_ms) return changed;
    source->next_poll_ms = now + AGENT_LIVE_POLL_MS;
    agent_model_t *incoming = malloc(sizeof(*incoming));
    if (!incoming) { snprintf(error, cap, "Out of memory"); return changed; }
    uint64_t generated;
    if (agent_source_load_file(incoming, path, now, true, &generated, error, cap)) {
        /* Old or future timestamps cannot renew the lease. */
        uint64_t age = wall > generated ? wall - generated : 0;
        if ((generated > wall && generated - wall > 5000) || age >= AGENT_LIVE_STALE_MS) {
            snprintf(error, cap, "Live snapshot timestamp is stale or in the future");
        } else {
            changed = live_source_accept(source, model, incoming, generated, age, now) || changed;
        }
    }
    free(incoming);
    return changed;
}
