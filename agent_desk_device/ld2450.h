#ifndef LD2450_H
#define LD2450_H

#include "agent_radar.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    agent_radar_presence_t presence;
    uint64_t frame_at, tracked_at, left_at;
    uint32_t received_bytes, frames;
    agent_radar_point_t points[AGENT_RADAR_TARGET_LIMIT], calibration;
    int16_t tracked_x, tracked_y;
    uint8_t targets, seat_frames, outside_frames, frame_length;
    bool tracked_exit;
    uint8_t frame[30];
} ld2450_t;

/* Zero-initialize the state. Call even with no bytes to expire a missing stream. */
void ld2450_update(ld2450_t *radar, const uint8_t *bytes, size_t count, uint64_t now);
void ld2450_reset_stream(ld2450_t *radar);
void ld2450_set_calibration(ld2450_t *radar, agent_radar_point_t center);

#endif
