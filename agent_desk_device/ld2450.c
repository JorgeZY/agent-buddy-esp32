#include "ld2450.h"

#include <stdbool.h>
#include <string.h>

enum {
    TARGET_BYTES = 8,
    MAX_TRACK_STEP_MM = 500,
    MAX_TRACK_GAP_MS = 600,
    SEAT_CONFIRM_FRAMES = 3,
    EXIT_CONFIRM_FRAMES = 2,
    AWAY_DELAY_MS = 5000,
    LOST_TARGET_DELAY_MS = 15000,
    OFFLINE_MS = 1500
};

static const uint8_t header[] = {0xAA, 0xFF, 0x03, 0x00};
static const uint8_t footer[] = {0x55, 0xCC};
static const uint8_t empty_target[TARGET_BYTES] = {0};

static int16_t decode_coordinate(const uint8_t *bytes)
{
    uint16_t value = bytes[0] | ((uint16_t)bytes[1] << 8);
    int16_t magnitude = value & 0x7fff;
    return value & 0x8000 ? magnitude : -magnitude;
}

static bool in_seat(agent_radar_point_t point, agent_radar_area_t area)
{
    return point.x >= area.min_x && point.x <= area.max_x && point.y >= area.min_y && point.y <= area.max_y;
}

static void accept_frame(ld2450_t *radar, uint64_t now)
{
    radar->frame_at = now;
    ++radar->frames;
    radar->targets = 0;
    if (radar->presence == AGENT_RADAR_OFFLINE) radar->presence = AGENT_RADAR_UNKNOWN;

    agent_radar_point_t seat = {0}, tracked = {0};
    /* Use the wider boundary only for an already confirmed occupant. */
    bool occupied = radar->presence == AGENT_RADAR_SEATED || radar->presence == AGENT_RADAR_LEAVING;
    agent_radar_area_t seat_area = agent_radar_seat_area(radar->calibration,
                                                        occupied ? AGENT_RADAR_EXIT_MARGIN_MM : 0);
    int32_t seat_distance = INT32_MAX;
    int64_t track_distance = MAX_TRACK_STEP_MM * MAX_TRACK_STEP_MM + 1;
    bool can_follow = radar->presence == AGENT_RADAR_SEATED && now - radar->tracked_at <= MAX_TRACK_GAP_MS;
    for (size_t i = 0; i < AGENT_RADAR_TARGET_LIMIT; ++i) {
        const uint8_t *record = radar->frame + sizeof(header) + i * TARGET_BYTES;
        if (memcmp(record, empty_target, sizeof(empty_target)) == 0) continue;
        agent_radar_point_t target = {decode_coordinate(record), decode_coordinate(record + 2)};
        radar->points[radar->targets++] = target;
        // Seat tracking is limited to the area in front of the radar.
        if (target.y <= 0) continue;
        int32_t distance = (int32_t)target.x * target.x + (int32_t)target.y * target.y;
        if (distance < seat_distance && in_seat(target, seat_area)) {
            seat = target;
            seat_distance = distance;
        }
        if (can_follow) {
            int64_t dx = (int32_t)target.x - radar->tracked_x;
            int64_t dy = (int32_t)target.y - radar->tracked_y;
            int64_t distance_from_track = dx * dx + dy * dy;
            if (distance_from_track < track_distance) {
                tracked = target;
                track_distance = distance_from_track;
            }
        }
    }

    if (seat.y > 0) {
        radar->tracked_x = seat.x;
        radar->tracked_y = seat.y;
        radar->tracked_at = now;
        radar->outside_frames = 0;
        if (radar->presence == AGENT_RADAR_LEAVING ||
            (radar->presence != AGENT_RADAR_SEATED && ++radar->seat_frames >= SEAT_CONFIRM_FRAMES)) {
            radar->presence = AGENT_RADAR_SEATED;
        }
        return;
    }

    radar->seat_frames = 0;
    if (radar->presence == AGENT_RADAR_LEAVING) {
        unsigned delay = radar->tracked_exit ? AWAY_DELAY_MS : LOST_TARGET_DELAY_MS;
        if (now - radar->left_at >= delay) radar->presence = AGENT_RADAR_AWAY;
        return;
    }
    if (radar->presence != AGENT_RADAR_SEATED) return;

    /* A seated person can briefly disappear. Use the short delay only for a
     * continuous track across the boundary. Empty reports still count, but
     * silence, invalid frames and an empty seat at boot never start a review. */
    if (!radar->outside_frames) radar->tracked_exit = true;
    if (tracked.y) {
        radar->tracked_x = tracked.x;
        radar->tracked_y = tracked.y;
        radar->tracked_at = now;
    } else {
        radar->tracked_exit = false;
    }
    if (++radar->outside_frames >= EXIT_CONFIRM_FRAMES) {
        radar->presence = AGENT_RADAR_LEAVING;
        radar->left_at = now;
    }
}

static void resync_frame(ld2450_t *radar)
{
    for (size_t offset = 1; offset < sizeof(radar->frame); ++offset) {
        size_t remaining = sizeof(radar->frame) - offset;
        size_t prefix = remaining < sizeof(header) ? remaining : sizeof(header);
        if (memcmp(radar->frame + offset, header, prefix) != 0) continue;
        memmove(radar->frame, radar->frame + offset, remaining);
        radar->frame_length = (uint8_t)remaining;
        return;
    }
    radar->frame_length = 0;
}

void ld2450_reset_stream(ld2450_t *radar)
{
    radar->presence = AGENT_RADAR_OFFLINE;
    radar->targets = radar->seat_frames = radar->outside_frames = radar->frame_length = 0;
}

void ld2450_set_calibration(ld2450_t *radar, agent_radar_point_t center)
{
    if (!agent_radar_calibrated(center)) center = (agent_radar_point_t){0};
    if (center.x == radar->calibration.x && center.y == radar->calibration.y) return;
    radar->calibration = center;
    radar->seat_frames = radar->outside_frames = 0;
    if (radar->presence != AGENT_RADAR_OFFLINE) radar->presence = AGENT_RADAR_UNKNOWN;
}

void ld2450_update(ld2450_t *radar, const uint8_t *bytes, size_t count, uint64_t now)
{
    radar->received_bytes += (uint32_t)count;
    if (radar->presence != AGENT_RADAR_OFFLINE && now - radar->frame_at >= OFFLINE_MS)
        ld2450_reset_stream(radar);
    for (size_t i = 0; i < count; ++i) {
        uint8_t byte = bytes[i];
        if (radar->frame_length < sizeof(header) && byte != header[radar->frame_length]) {
            radar->frame_length = 0;
            if (byte != header[0]) continue;
        }
        radar->frame[radar->frame_length++] = byte;
        if (radar->frame_length != sizeof(radar->frame)) continue;
        if (memcmp(radar->frame + sizeof(radar->frame) - sizeof(footer), footer, sizeof(footer)) == 0) {
            accept_frame(radar, now);
            radar->frame_length = 0;
        } else {
            resync_frame(radar);
        }
    }
}
