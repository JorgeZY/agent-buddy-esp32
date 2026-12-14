#ifndef AGENT_RADAR_H
#define AGENT_RADAR_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    AGENT_RADAR_OFFLINE, AGENT_RADAR_UNKNOWN, AGENT_RADAR_SEATED, AGENT_RADAR_LEAVING, AGENT_RADAR_AWAY
} agent_radar_presence_t;

enum {
    AGENT_RADAR_TARGET_LIMIT = 3,
    AGENT_RADAR_RANGE_MM = 6000,
    AGENT_RADAR_SEAT_HALF_MM = 500,
    AGENT_RADAR_DEFAULT_DEPTH_MM = 1500,
    AGENT_RADAR_EXIT_MARGIN_MM = 150
};

typedef struct {
    int16_t x, y;
} agent_radar_point_t;

typedef struct {
    int min_x, max_x, min_y, max_y;
} agent_radar_area_t;

static inline bool agent_radar_calibrated(agent_radar_point_t center)
{
    return center.y > 0 && center.y <= AGENT_RADAR_RANGE_MM &&
           center.x >= -AGENT_RADAR_RANGE_MM && center.x <= AGENT_RADAR_RANGE_MM;
}

static inline agent_radar_area_t agent_radar_seat_area(agent_radar_point_t center, int margin)
{
    bool calibrated = agent_radar_calibrated(center);
    int x = calibrated ? center.x : 0;
    int half = AGENT_RADAR_SEAT_HALF_MM + margin;
    int min_y = calibrated ? center.y - half : 1;
    int max_y = calibrated ? center.y + half : AGENT_RADAR_DEFAULT_DEPTH_MM + margin;
    agent_radar_area_t area = {x - half, x + half, min_y < 1 ? 1 : min_y, max_y};
    return area;
}

#endif
