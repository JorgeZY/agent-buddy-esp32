#ifndef DESK_SOUND_H
#define DESK_SOUND_H

#include "agent_model.h"

/* Order also defines priority when several sessions change in one frame. */
typedef enum {
    DESK_SOUND_WAIT, DESK_SOUND_ERROR, DESK_SOUND_DONE, DESK_SOUND_COUNT,
    /* Use the existing waiting / completion switches without changing saved preferences. */
    DESK_SOUND_QUESTION = DESK_SOUND_COUNT, DESK_SOUND_ANSWER, DESK_SOUND_CUE_COUNT
} desk_sound_kind_t;

typedef struct {
    uint8_t volume;       /* 0..100. Mute preserves the volume. */
    uint8_t alerts;       /* One bit per desk_sound_kind_t. */
    bool muted, quiet_away;
} desk_sound_settings_t;

typedef struct {
    desk_sound_kind_t kind;
    agent_kind_t provider;
    uint8_t volume;       /* Zero cancels playback, including any pending note. */
} desk_sound_command_t;

desk_sound_settings_t desk_sound_defaults(void);
uint16_t desk_sound_pack(desk_sound_settings_t settings);
desk_sound_settings_t desk_sound_unpack(uint16_t value);

/* Coalesce changes across all sessions until the next UI update. */
typedef uint8_t desk_sound_events_t;
#define DESK_NEW_QUESTION (1u << 6)
#define DESK_NEW_ANSWER (1u << 7)
desk_sound_events_t desk_sound_event(agent_kind_t provider, agent_state_t state);
desk_sound_events_t desk_sound_changes(const agent_model_t *before, const agent_model_t *after, uint64_t now);
desk_sound_command_t desk_sound_choose(desk_sound_events_t events, desk_sound_settings_t settings, bool away);

/* The speaker and desktop use the same mono PCM generator. Zero-initialize
 * before first use. Only the audio thread advances the oscillator. */
#define DESK_SOUND_RATE 16000
typedef struct {
    desk_sound_command_t current, pending;
    unsigned note, offset, fade;
} desk_sound_synth_t;
void desk_sound_start(desk_sound_synth_t *synth, desk_sound_command_t command);
void desk_sound_render(desk_sound_synth_t *synth, int16_t *samples, size_t count);
#endif
