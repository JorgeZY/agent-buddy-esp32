#ifndef AGENT_DEMO_SOURCE_H
#define AGENT_DEMO_SOURCE_H
#include "desk_sound.h"

typedef struct {
    bool playing;
    unsigned phase[AGENT_SESSION_COUNT];
    uint64_t next_ms[AGENT_SESSION_COUNT];
    uint64_t paused_ms;
    desk_sound_events_t sound_events;
} demo_source_t;

bool demo_source_load(agent_model_t *model, const char *path, uint64_t now_ms, char *error, size_t capacity);
/* Shared strict file parser: demo is an array; live is an envelope with an
 * integer UTC generated_at_ms and a sessions array. Failed reads are atomic. */
bool agent_source_load_file(agent_model_t *model, const char *path, uint64_t now_ms,
                            bool live, uint64_t *generated_at_ms, char *error, size_t capacity);
bool agent_source_parse_json(agent_model_t *model, const char *json_text, uint64_t now_ms,
                             bool live, uint64_t *generated_at_ms, char *error, size_t capacity);
/* Reuse private USB staging storage. Never display or accept a failed frame.
 * Slots outside session_count and interaction_count are not initialized. */
bool agent_source_parse_live_frame(agent_model_t *scratch, const char *json_text, uint64_t now_ms,
                                   uint64_t *generated_at_ms, char *error, size_t capacity);
void demo_source_init(demo_source_t *source, const agent_model_t *model, uint64_t now_ms);
void demo_source_play(demo_source_t *source, bool playing, uint64_t now_ms);
void demo_source_tick(demo_source_t *source, agent_model_t *model, uint64_t now_ms);
void demo_source_set_state(demo_source_t *source, agent_model_t *model, agent_state_t state, uint64_t now_ms);
#endif
