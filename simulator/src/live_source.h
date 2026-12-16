#ifndef AGENT_LIVE_SOURCE_H
#define AGENT_LIVE_SOURCE_H
#include "desk_sound.h"

#define AGENT_LIVE_POLL_MS 500
#define AGENT_LIVE_STALE_MS 10000
typedef struct {
    uint64_t next_poll_ms, generated_at_ms, expires_ms;
    bool has_snapshot, stale;
    desk_sound_events_t sound_events;
} live_source_t;

/* Live initialization is always offline; it never imports demo state. */
void live_source_init(live_source_t *source, agent_model_t *model, uint64_t now_ms);
bool live_source_expire(live_source_t *source, agent_model_t *model, uint64_t now_ms);
/* incoming is scratch storage. Preserve the selected session. */
bool live_source_accept(live_source_t *source, agent_model_t *model, agent_model_t *incoming,
                        uint64_t generated_at_ms, uint64_t age_ms, uint64_t now_ms);
/* wall_ms is UTC epoch milliseconds, now_ms is the platform monotonic clock.
 * Returns true when visible model data changed, including stale -> offline.
 * Error text is empty for unchanged/throttled reads and valid snapshots. */
bool live_source_tick(live_source_t *source, agent_model_t *model, const char *path,
                      uint64_t now_ms, uint64_t wall_ms, char *error, size_t capacity);
#endif
