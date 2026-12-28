#include "desk_sound.h"
#include "live_source.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
static agent_model_t current, incoming;
static live_source_t live;

static void settings_and_priority(void)
{
    desk_sound_settings_t s = desk_sound_defaults();
    CHECK(s.volume == 25 && !s.muted && s.quiet_away && s.alerts == 7);
    CHECK(desk_sound_pack(desk_sound_unpack(101)) == desk_sound_pack(s));
    CHECK(desk_sound_pack(desk_sound_unpack(0xffff)) == desk_sound_pack(s));
    for (uint16_t flags = 0; flags < 32; ++flags)
        for (uint16_t v = 0; v <= 100; ++v) {
            uint16_t packed = (flags << 8) + v;
            CHECK(desk_sound_pack(desk_sound_unpack(packed)) == packed);
        }
    desk_sound_events_t events = desk_sound_event(AGENT_CODEX, AGENT_DONE) |
                                 desk_sound_event(AGENT_CLAUDE, AGENT_ERROR) |
                                 desk_sound_event(AGENT_CODEX, AGENT_WAITING);
    CHECK(!desk_sound_choose(events, s, true).volume);
    s.quiet_away = false;
    CHECK(desk_sound_choose(events, s, true).volume == s.volume);
    CHECK(desk_sound_choose(events, s, false).kind == DESK_SOUND_WAIT);
    s.alerts &= ~(1u << DESK_SOUND_WAIT);
    desk_sound_command_t cmd = desk_sound_choose(events, s, false);
    CHECK(cmd.kind == DESK_SOUND_ERROR && cmd.provider == AGENT_CLAUDE && cmd.volume == 25);
    s.alerts &= ~(1u << DESK_SOUND_ERROR);
    CHECK(desk_sound_choose(events, s, false).kind == DESK_SOUND_DONE);
    s.muted = true;
    CHECK(!desk_sound_choose(events, s, false).volume);
    s.muted = false;
    s.alerts = 0;
    CHECK(!desk_sound_choose(events, s, false).volume);
    CHECK(!desk_sound_event(AGENT_CODEX, AGENT_WORKING));
    CHECK(!desk_sound_event(AGENT_CLAUDE, AGENT_OFFLINE));
}

static void put_session(size_t i, agent_kind_t provider, const char *id, agent_state_t state, uint64_t completed)
{
    agent_session_t *s = &incoming.sessions[i];
    s->agent = provider;
    strcpy(s->session_id, id);
    s->state = state;
    s->connected = state != AGENT_OFFLINE;
    s->last_completed_ms = completed;
}

static void accept_frame(uint64_t now, desk_sound_events_t expected)
{
    incoming.generated_at_ms = 10000 + now;
    CHECK(live_source_accept(&live, &current, &incoming, incoming.generated_at_ms, 0, now));
    CHECK(live.sound_events == expected);
    live.sound_events = 0;
}

static void transitions(void)
{
    const desk_sound_events_t wait = desk_sound_event(AGENT_CLAUDE, AGENT_WAITING);
    const desk_sound_events_t done = desk_sound_event(AGENT_CODEX, AGENT_DONE);
    const desk_sound_events_t error = desk_sound_event(AGENT_CLAUDE, AGENT_ERROR);
    live_source_init(&live, &current, 0);
    incoming.session_count = AGENT_SESSION_LIMIT;
    put_session(0, AGENT_CLAUDE, "a", AGENT_WAITING, 0);
    put_session(29, AGENT_CODEX, "b", AGENT_DONE, 9999);
    accept_frame(1, 0);
    accept_frame(2, 0);
    put_session(29, AGENT_CLAUDE, "a", AGENT_WAITING, 0);
    put_session(0, AGENT_CODEX, "b", AGENT_DONE, 9999);
    accept_frame(3, 0); /* Slot reorder, including an off-screen session. */
    put_session(29, AGENT_CLAUDE, "a", AGENT_WORKING, 0);
    put_session(0, AGENT_CODEX, "b", AGENT_THINKING, 9999);
    accept_frame(4, 0);
    put_session(29, AGENT_CLAUDE, "a", AGENT_ERROR, 0);
    put_session(0, AGENT_CODEX, "b", AGENT_DONE, 10003); /* Log lag. */
    accept_frame(5, error | done);
    accept_frame(6, 0);
    put_session(0, AGENT_CODEX, "b", AGENT_OFFLINE, 10007); /* Stop + SessionEnd. */
    accept_frame(8, done);
    put_session(0, AGENT_CODEX, "old", AGENT_DONE, 9857); /* History import. */
    accept_frame(9, 0);
    put_session(0, AGENT_CODEX, "old", AGENT_WORKING, 0);
    accept_frame(10, 0);
    put_session(0, AGENT_CODEX, "old", AGENT_DONE, 0); /* No stamp on an older bridge. */
    accept_frame(11, done);

    agent_interaction_t *request = &incoming.interactions[0];
    strcpy(request->session_id, "a");
    strcpy(request->id, "first");
    incoming.interaction_count = 1;
    accept_frame(12, wait);
    put_session(29, AGENT_CLAUDE, "a", AGENT_WAITING, 0);
    accept_frame(13, 0); /* The hook follows the interaction. */
    strcpy(request->id, "second");
    request->is_question = true;
    accept_frame(14, wait);
    accept_frame(15, 0);
    incoming.interaction_count = 0;
    accept_frame(16, 0);
    put_session(29, AGENT_CLAUDE, "a", AGENT_WORKING, 0);
    accept_frame(17, 0);
    put_session(29, AGENT_CLAUDE, "a", AGENT_WAITING, 0);
    accept_frame(18, wait);
    incoming.interaction_count = 1;
    strcpy(request->id, "third");
    accept_frame(19, 0); /* The interaction follows the hook. */
    strcpy(request->id, "expired");
    request->expires_ms = 19;
    accept_frame(20, 0);
    CHECK(!current.interaction_count);
    put_session(29, AGENT_CLAUDE, "a", AGENT_ERROR, 0);
    CHECK(!live_source_accept(&live, &current, &incoming, 10019, 0, 21));
    CHECK(!live.sound_events);
    CHECK(live_source_expire(&live, &current, 10020));
    accept_frame(10021, 0);
    put_session(29, AGENT_CLAUDE, "a", AGENT_WAITING, 0);
    accept_frame(20022, 0); /* Lease elapsed before the next expiry poll. */
}

enum { SAMPLES = DESK_SOUND_RATE / 2 };
static int16_t reference[SAMPLES], actual[SAMPLES];

static int peak(const int16_t *samples, size_t count)
{
    int value = 0;
    for (size_t i = 0; i < count; ++i)
        if (abs(samples[i]) > value) value = abs(samples[i]);
    return value;
}

static void synthesize(void)
{
    desk_sound_synth_t synth = {0};
    memset(actual, 1, sizeof(actual));
    desk_sound_render(&synth, actual, SAMPLES);
    CHECK(!peak(actual, SAMPLES));
    for (int k = 0; k < DESK_SOUND_CUE_COUNT; ++k) {
        for (int p = 0; p < AGENT_PROVIDER_COUNT; ++p) {
            desk_sound_command_t command = {(desk_sound_kind_t)k, (agent_kind_t)p, 100};
            desk_sound_start(&synth, command);
            desk_sound_render(&synth, reference, SAMPLES);
            CHECK(!synth.current.volume && !reference[0] && !peak(reference + 7000, SAMPLES - 7000));
            int maximum = peak(reference, SAMPLES);
            CHECK(maximum > 7000 && maximum < 13000);
            if (k == DESK_SOUND_WAIT) CHECK(!peak(reference + 128 * 16, 46 * 16));
            /* 96-frame DMA and arbitrary SDL boundaries produce identical PCM. */
            desk_sound_start(&synth, command);
            for (unsigned i = 0; i < SAMPLES; i += 96)
                desk_sound_render(&synth, actual + i, SAMPLES - i < 96 ? SAMPLES - i : 96);
            CHECK(!memcmp(reference, actual, sizeof(actual)));
            command.volume = 25;
            desk_sound_start(&synth, command);
            desk_sound_render(&synth, actual, SAMPLES);
            CHECK(peak(actual, SAMPLES) > maximum / 8 && peak(actual, SAMPLES) < maximum / 5);
            desk_sound_start(&synth, command);
            desk_sound_render(&synth, actual, 125);
            desk_sound_start(&synth, (desk_sound_command_t){0});
            desk_sound_render(&synth, actual, SAMPLES);
            CHECK(!peak(actual + 63, SAMPLES - 63) && !synth.current.volume);
        }
    }
    desk_sound_start(&synth, (desk_sound_command_t){DESK_SOUND_ERROR, AGENT_CLAUDE, 65});
    desk_sound_render(&synth, actual, 125);
    desk_sound_start(&synth, (desk_sound_command_t){DESK_SOUND_DONE, AGENT_CODEX, 100});
    desk_sound_start(&synth, (desk_sound_command_t){DESK_SOUND_WAIT, AGENT_CLAUDE, 15});
    desk_sound_render(&synth, actual, 128);
    CHECK(synth.current.volume == 15 && synth.current.kind == DESK_SOUND_WAIT);
    desk_sound_start(&synth, (desk_sound_command_t){DESK_SOUND_CUE_COUNT, AGENT_CODEX, 100});
    desk_sound_render(&synth, actual, SAMPLES);
    CHECK(!peak(actual + 64, SAMPLES - 64));
}

static void question_changes(void)
{
    memset(&incoming, 0, sizeof(incoming));
    live_source_init(&live, &current, 0);
    agent_hub_t *hub = &incoming.hub;
    hub->available = true;
    strcpy(hub->stream, "1111111111111111");
    hub->size[HUB_IN] = hub->size[HUB_OUT] = 1;
    strcpy(hub->rows[HUB_IN][0].key, "aaaaaaaaaaaaaaaa");
    strcpy(hub->rows[HUB_OUT][0].key, "bbbbbbbbbbbbbbbb");
    accept_frame(1, 0);
    strcpy(hub->notice, hub->rows[HUB_IN][0].key);
    accept_frame(2, DESK_NEW_QUESTION);
    accept_frame(3, 0);
    hub->rows[HUB_IN][0].stage = HUB_ACCEPTED;
    accept_frame(4, 0);
    hub->rows[HUB_OUT][0].stage = HUB_REPLIED;
    strcpy(hub->notice, hub->rows[HUB_OUT][0].key);
    accept_frame(5, DESK_NEW_ANSWER);
    accept_frame(6, 0);
    hub->available = false;
    accept_frame(7, 0);
    hub->available = true;
    hub->rows[HUB_IN][0].stage = HUB_OPEN;
    strcpy(hub->notice, hub->rows[HUB_IN][0].key);
    accept_frame(8, 0);
    strcpy(hub->stream, "2222222222222222");
    strcpy(hub->notice, hub->rows[HUB_OUT][0].key);
    accept_frame(9, 0);
    CHECK(live_source_expire(&live, &current, 20000));
    accept_frame(20001, 0);
    desk_sound_settings_t s = desk_sound_defaults();
    CHECK(desk_sound_choose(DESK_NEW_QUESTION, s, false).kind == DESK_SOUND_QUESTION);
    CHECK(desk_sound_choose(DESK_NEW_ANSWER, s, false).kind == DESK_SOUND_ANSWER);
    CHECK(!desk_sound_choose(DESK_NEW_ANSWER, s, true).volume);
    CHECK(desk_sound_choose(desk_sound_event(AGENT_CLAUDE, AGENT_WAITING) | DESK_NEW_QUESTION,
                            s, false).kind == DESK_SOUND_WAIT);
    s.muted = true;
    CHECK(!desk_sound_choose(DESK_NEW_QUESTION, s, false).volume);
    s.muted = false;
    s.alerts = 0;
    CHECK(!desk_sound_choose(DESK_NEW_QUESTION | DESK_NEW_ANSWER, s, false).volume);
}

int main(void)
{
    settings_and_priority();
    transitions();
    question_changes();
    synthesize();
    puts("PASS: sound preferences, priorities, snapshot edges, request deduplication, PCM and mute");
    return 0;
}
