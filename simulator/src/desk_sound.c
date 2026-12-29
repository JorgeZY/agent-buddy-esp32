#include "desk_sound.h"
#include <math.h>
#include <string.h>

enum {
    ALERTS = (1 << DESK_SOUND_COUNT) - 1,
    MUTE = 1 << 11, QUIET_AWAY = 1 << 12,
    FADE_SAMPLES = DESK_SOUND_RATE * 4 / 1000
};
_Static_assert(DESK_SOUND_COUNT <= 3, "Sound preferences reserve three alert bits");
_Static_assert(DESK_SOUND_COUNT * AGENT_PROVIDER_COUNT <= 6, "Reserve two bits for Hub alerts");

desk_sound_settings_t desk_sound_defaults(void)
{
    return (desk_sound_settings_t){25, ALERTS, false, true};
}

uint16_t desk_sound_pack(desk_sound_settings_t settings)
{
    return settings.volume | (settings.alerts << 8) |
           (settings.muted ? MUTE : 0) | (settings.quiet_away ? QUIET_AWAY : 0);
}

desk_sound_settings_t desk_sound_unpack(uint16_t value)
{
    if ((value & 255) > 100 || (value & ~(255 | (ALERTS << 8) | MUTE | QUIET_AWAY)))
        return desk_sound_defaults();
    return (desk_sound_settings_t){value & 255, (value >> 8) & ALERTS,
                                   (value & MUTE) != 0, (value & QUIET_AWAY) != 0};
}

static desk_sound_events_t event_bit(agent_kind_t provider, desk_sound_kind_t kind)
{
    if ((unsigned)provider >= AGENT_PROVIDER_COUNT) return 0;
    return 1u << (kind * AGENT_PROVIDER_COUNT + provider);
}

desk_sound_events_t desk_sound_event(agent_kind_t provider, agent_state_t state)
{
    if (state == AGENT_WAITING) return event_bit(provider, DESK_SOUND_WAIT);
    if (state == AGENT_ERROR) return event_bit(provider, DESK_SOUND_ERROR);
    if (state == AGENT_DONE) return event_bit(provider, DESK_SOUND_DONE);
    return 0;
}

static const agent_session_t *lookup(const agent_model_t *model, agent_kind_t agent, const char *id)
{
    for (size_t i = 0; i < agent_model_session_count(model); ++i) {
        const agent_session_t *s = &model->sessions[i];
        if (s->agent == agent && !strcmp(s->session_id, id)) return s;
    }
    return NULL;
}

static bool has_request(const agent_model_t *model, const char *session, const char *id)
{
    for (size_t i = 0; i < model->interaction_count; ++i) {
        const agent_interaction_t *r = &model->interactions[i];
        if (!strcmp(r->session_id, session) && (!id || !strcmp(r->id, id))) return true;
    }
    return false;
}

desk_sound_events_t desk_sound_changes(const agent_model_t *before, const agent_model_t *after, uint64_t now)
{
    desk_sound_events_t events = 0;
    const agent_hub_t *old_hub = &before->hub, *hub = &after->hub;
    if (old_hub->available && hub->available && !after->interaction_count &&
        !strcmp(old_hub->stream, hub->stream) && strcmp(old_hub->notice, hub->notice)) {
        const agent_hub_question_t *q = agent_hub_find(hub, HUB_IN, hub->notice);
        const agent_hub_question_t *a = agent_hub_find(hub, HUB_OUT, hub->notice);
        if (q && q->stage == HUB_OPEN) events |= DESK_NEW_QUESTION;
        if (a && a->stage == HUB_REPLIED) events |= DESK_NEW_ANSWER;
    }
    if (hub->available && old_hub->available && !after->interaction_count && hub->draft[0] &&
        !strcmp(old_hub->stream, hub->stream) && strcmp(old_hub->draft, hub->draft))
        events |= DESK_NEW_ANSWER;
    for (size_t i = 0; i < agent_model_session_count(after); ++i) {
        const agent_session_t *s = &after->sessions[i];
        if (!s->session_id[0] || !strncmp(s->session_id, "offline-", 8)) continue;
        const agent_session_t *old = lookup(before, s->agent, s->session_id);
        if (s->connected && (!old || s->state != old->state)) {
            /* The interaction and its asynchronous waiting hook can arrive
             * in either order. Count them as one request. */
            if (s->state == AGENT_WAITING &&
                !(s->agent == AGENT_CLAUDE && has_request(before, s->session_id, NULL)))
                events |= event_bit(s->agent, DESK_SOUND_WAIT);
            if (s->state == AGENT_ERROR) events |= event_bit(s->agent, DESK_SOUND_ERROR);
            if (s->state == AGENT_DONE && old && old->connected && !s->last_completed_ms)
                events |= event_bit(s->agent, DESK_SOUND_DONE);
        }
        /* Stop and SessionEnd can share a frame. Ignore historical imports,
         * but accept a late Codex log entry for a turn still running on screen. */
        bool ended = old && old->connected && (agent_session_running(old) || old->state == AGENT_ERROR) &&
                     (s->state == AGENT_DONE || s->state == AGENT_OFFLINE);
        if (s->last_completed_ms && (!old || s->last_completed_ms > old->last_completed_ms) &&
            (ended || s->last_completed_ms > before->generated_at_ms))
            events |= event_bit(s->agent, DESK_SOUND_DONE);
    }
    for (size_t i = 0; i < after->interaction_count; ++i) {
        const agent_interaction_t *r = &after->interactions[i];
        if ((r->expires_ms && r->expires_ms <= now) || has_request(before, r->session_id, r->id)) continue;
        const agent_session_t *old = lookup(before, AGENT_CLAUDE, r->session_id);
        if (!old || old->state != AGENT_WAITING || has_request(before, r->session_id, NULL))
            events |= event_bit(AGENT_CLAUDE, DESK_SOUND_WAIT);
    }
    return events;
}

desk_sound_command_t desk_sound_choose(desk_sound_events_t events, desk_sound_settings_t settings, bool away)
{
    if (!settings.muted && !(away && settings.quiet_away)) {
        for (int k = 0; k < DESK_SOUND_COUNT; ++k) {
            if (!(settings.alerts & (1u << k))) continue;
            for (int p = 0; p < AGENT_PROVIDER_COUNT; ++p)
                if (events & event_bit((agent_kind_t)p, (desk_sound_kind_t)k))
                    return (desk_sound_command_t){(desk_sound_kind_t)k, (agent_kind_t)p, settings.volume};
        }
        if ((events & DESK_NEW_QUESTION) && (settings.alerts & (1u << DESK_SOUND_WAIT)))
            return (desk_sound_command_t){DESK_SOUND_QUESTION, AGENT_CLAUDE, settings.volume};
        if ((events & DESK_NEW_ANSWER) && (settings.alerts & (1u << DESK_SOUND_DONE)))
            return (desk_sound_command_t){DESK_SOUND_ANSWER, AGENT_CLAUDE, settings.volume};
    }
    return (desk_sound_command_t){0};
}

typedef struct { uint16_t hz, ms; } note_t;
/* Two spaced pings, a falling minor third, and a resolving major triad.
 * Claude uses a lower key and a stronger, quickly decaying octave. */
static const note_t melodies[DESK_SOUND_CUE_COUNT][4] = {
    [DESK_SOUND_WAIT]  = {{880, 128}, {0, 46}, {1175, 208}},
    [DESK_SOUND_ERROR] = {{784, 158}, {659, 255}},
    [DESK_SOUND_DONE]  = {{659, 94}, {831, 94}, {988, 220}},
    [DESK_SOUND_QUESTION] = {{1090, 65}, {0, 24}, {1590, 157}},
    [DESK_SOUND_ANSWER] = {{1720, 64}, {1300, 68}, {1970, 186}}
};

void desk_sound_start(desk_sound_synth_t *synth, desk_sound_command_t command)
{
    if ((unsigned)command.kind >= DESK_SOUND_CUE_COUNT || (unsigned)command.provider >= AGENT_PROVIDER_COUNT ||
        command.volume > 100) command.volume = 0;
    if (synth->current.volume) {
        synth->pending = command;
        if (!synth->fade) synth->fade = FADE_SAMPLES;
    } else {
        *synth = (desk_sound_synth_t){.current = command};
    }
}

void desk_sound_render(desk_sound_synth_t *synth, int16_t *samples, size_t count)
{
    while (count && synth->current.volume) {
        desk_sound_command_t cmd = synth->current;
        const note_t *notes = melodies[cmd.kind];
        note_t note = notes[synth->note];
        unsigned length = note.ms * (DESK_SOUND_RATE / 1000);
        bool warm = cmd.provider == AGENT_CLAUDE;
        float step = (6.28318531f / DESK_SOUND_RATE) * note.hz * (warm ? 0.75f : 1.0f);
        float volume = cmd.volume * 0.01f;
        /* Leave headroom even at 100%. Interpolate between linear and
         * quadratic gain to give the low end finer steps. */
        float gain = 9800.0f * volume * (0.5f + 0.5f * volume);
        unsigned n = length - synth->offset;
        if (synth->fade && n > synth->fade) n = synth->fade;
        if (n > count) n = (unsigned)count;
        for (unsigned i = 0; i < n; ++i) {
            unsigned t = synth->offset + i;
            float phase = step * t;
            float env = (float)(length - 1 - t) / length;
            float wave = sinf(phase) + (warm ? 0.30f : 0.09f) * env * sinf(phase * 2);
            env *= env;
            if (t < FADE_SAMPLES) env *= (float)t / FADE_SAMPLES;
            if (synth->fade) env *= (float)(synth->fade - 1 - i) / FADE_SAMPLES;
            *samples++ = (int16_t)(gain * env * wave);
        }
        count -= n;
        synth->offset += n;
        if (synth->fade) {
            synth->fade -= n;
            if (!synth->fade || synth->offset == length) {
                *synth = (desk_sound_synth_t){.current = synth->pending};
                continue;
            }
        }
        if (synth->offset == length) {
            synth->offset = 0;
            if (!notes[++synth->note].ms) synth->current.volume = 0;
        }
    }
    if (count) memset(samples, 0, count * sizeof(*samples));
}
