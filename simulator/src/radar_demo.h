#ifndef RADAR_DEMO_H
#define RADAR_DEMO_H

#include "agent_ui.h"
#include "ld2450.h"

/* Replay a seat at (-120, 700) mm or a valid empty report. Use the same
 * parser, debounce and seat calibration as the board, including in tests. */
static inline void radar_demo_frame(agent_ui_t *ui, ld2450_t *radar, bool seated, uint64_t now)
{
    uint8_t frame[30] = {0xAA, 0xFF, 0x03, 0x00, [28] = 0x55, 0xCC};
    if (seated) {
        frame[4] = 0x78;
        frame[6] = 0xBC;
        frame[7] = 0x82;
    }
    ld2450_set_calibration(radar, agent_ui_get_radar_seat(ui));
    ld2450_update(radar, frame, sizeof(frame), now);
    agent_ui_radar_sample(ui, radar->presence, radar->points, radar->targets);
}
#endif
