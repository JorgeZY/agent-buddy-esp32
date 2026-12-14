#include "ld2450.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); exit(1); } } while (0)

static void put_coordinate(uint8_t *bytes, int coordinate)
{
    uint16_t value = (uint16_t)(coordinate < 0 ? -coordinate : 0x8000 + coordinate);
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static void make_frame(uint8_t bytes[30], int x, int y)
{
    static const uint8_t empty[30] = {0xAA, 0xFF, 0x03, 0x00, [28] = 0x55, 0xCC};
    memcpy(bytes, empty, sizeof(empty));
    if (y > 0) {
        put_coordinate(bytes + 4, x);
        put_coordinate(bytes + 6, y);
    }
}

static void report(ld2450_t *radar, uint64_t now, int x, int y)
{
    uint8_t bytes[30];
    make_frame(bytes, x, y);
    ld2450_update(radar, bytes, sizeof(bytes), now);
}

static void sit(ld2450_t *radar, uint64_t now)
{
    report(radar, now, -120, 700);
    report(radar, now + 100, -120, 700);
    report(radar, now + 200, -120, 700);
    CHECK(radar->presence == AGENT_RADAR_SEATED);
}

static void step_out(ld2450_t *radar, uint64_t now)
{
    report(radar, now, -430, 700);
    report(radar, now + 100, -560, 700);
    report(radar, now + 200, -690, 700);
    CHECK(radar->presence == AGENT_RADAR_SEATED);
    report(radar, now + 300, -820, 700);
    CHECK(radar->presence == AGENT_RADAR_LEAVING);
}

static void protocol_report(void)
{
    // LD2450 protocol V1.03, section 2.3. The two unused target records are all zeroes.
    const uint8_t sample[30] = {
        0xAA, 0xFF, 0x03, 0x00, 0x0E, 0x03, 0xB1, 0x86, 0x10, 0x00, 0x40, 0x01,
        [28] = 0x55, 0xCC
    };
    ld2450_t radar = {0};
    ld2450_update(&radar, sample, sizeof(sample), 0);
    CHECK(radar.received_bytes == 30 && radar.frames == 1 && radar.targets == 1);
    CHECK(radar.presence == AGENT_RADAR_UNKNOWN);

    uint8_t bytes[30];
    make_frame(bytes, -120, 700);
    bytes[18] = 0x40;
    bytes[19] = 0x01; // Target 2 has Y=0 and a nonzero distance resolution.
    put_coordinate(bytes + 20, -200);
    put_coordinate(bytes + 22, -500);
    ld2450_update(&radar, bytes, sizeof(bytes), 100);
    CHECK(radar.targets == 3 && radar.frames == 2 && radar.received_bytes == 60);
    CHECK(radar.tracked_x == -120 && radar.tracked_y == 700 && radar.presence == AGENT_RADAR_UNKNOWN);
    report(&radar, 200, 0, 0);
    CHECK(radar.targets == 0 && radar.frames == 3);
}

static void frame_sync(void)
{
    ld2450_t radar = {0};
    uint8_t bytes[30];
    make_frame(bytes, -120, 700);
    const uint8_t noise[] = {0xFD, 0xFC, 0xAA, 0xFF, 0x02};
    ld2450_update(&radar, noise, sizeof(noise), 10);
    CHECK(radar.received_bytes == sizeof(noise) && radar.frames == 0);
    ld2450_update(&radar, bytes, 2, 20);
    CHECK(radar.presence == AGENT_RADAR_OFFLINE);
    ld2450_update(&radar, bytes + 2, sizeof(bytes) - 2, 30);
    CHECK(radar.frames == 1 && radar.targets == 1 && radar.presence == AGENT_RADAR_UNKNOWN);
    CHECK(radar.tracked_x == -120 && radar.tracked_y == 700);

    // A truncated report must not consume the next report's header.
    ld2450_update(&radar, bytes, 28, 100);
    ld2450_update(&radar, bytes, sizeof(bytes), 120);
    report(&radar, 220, -120, 700);
    CHECK(radar.frames == 3 && radar.presence == AGENT_RADAR_SEATED);

    ld2450_update(&radar, bytes, 4, 300);
    uint32_t received_bytes = radar.received_bytes;
    ld2450_reset_stream(&radar);
    CHECK(radar.presence == AGENT_RADAR_OFFLINE && radar.received_bytes == received_bytes && radar.frames == 3);
    ld2450_update(&radar, bytes + 4, sizeof(bytes) - 4, 400);
    CHECK(radar.presence == AGENT_RADAR_OFFLINE && radar.frames == 3);
    report(&radar, 500, -120, 700);
    CHECK(radar.presence == AGENT_RADAR_UNKNOWN && radar.frames == 4);
}

static void departures(void)
{
    ld2450_t radar = {0};
    report(&radar, 0, 0, 0);
    CHECK(radar.presence == AGENT_RADAR_UNKNOWN && radar.targets == 0);
    for (uint64_t time = 100; time <= 20000; time += 100) report(&radar, time, 0, 0);
    CHECK(radar.presence == AGENT_RADAR_UNKNOWN);
    sit(&radar, 20100);
    for (uint64_t time = 20400; time < 35500; time += 100) report(&radar, time, 0, 0);
    CHECK(radar.presence == AGENT_RADAR_LEAVING);
    report(&radar, 35500, 0, 0);
    CHECK(radar.presence == AGENT_RADAR_AWAY);
    sit(&radar, 35600);
    for (uint64_t time = 35900; time < 41500; time += 100) report(&radar, time, 0, 0);
    CHECK(radar.presence == AGENT_RADAR_LEAVING);
    report(&radar, 41500, 590, 700); /* Reappeared in the outer margin. */
    CHECK(radar.presence == AGENT_RADAR_SEATED);
    for (uint64_t time = 41600; time <= 56800; time += 100) report(&radar, time, 1550, 2300);
    CHECK(radar.presence == AGENT_RADAR_AWAY); /* A bystander outside the seat cannot hold it open. */

    sit(&radar, 120600);
    step_out(&radar, 120900);
    for (uint64_t time = 121300; time < 126200; time += 100) report(&radar, time, 0, 0);
    CHECK(radar.presence == AGENT_RADAR_LEAVING);
    report(&radar, 126200, 0, 0);
    CHECK(radar.presence == AGENT_RADAR_AWAY);
    report(&radar, 126300, -120, 700);
    report(&radar, 126400, -120, 700);
    CHECK(radar.presence == AGENT_RADAR_AWAY);
    report(&radar, 126500, -120, 700);
    CHECK(radar.presence == AGENT_RADAR_SEATED);

    step_out(&radar, 126600);
    report(&radar, 127000, -200, 700);
    CHECK(radar.presence == AGENT_RADAR_SEATED);
    step_out(&radar, 127100);
    ld2450_update(&radar, NULL, 0, 128900);
    CHECK(radar.presence == AGENT_RADAR_OFFLINE && radar.targets == 0);
    report(&radar, 129000, 0, 0);
    CHECK(radar.presence == AGENT_RADAR_UNKNOWN);
}

static void dropouts(void)
{
    ld2450_t radar = {0};
    sit(&radar, 0);
    for (uint64_t t = 300; t < 15100; t += 100) report(&radar, t, 0, 0);
    CHECK(radar.presence == AGENT_RADAR_LEAVING);
    /* No valid frames during the deadline: don't infer an empty seat. */
    uint8_t garbage[30] = {0};
    ld2450_update(&radar, garbage, sizeof(garbage), 15500);
    CHECK(radar.presence == AGENT_RADAR_LEAVING);
    report(&radar, 16500, 0, 0);
    CHECK(radar.presence == AGENT_RADAR_UNKNOWN);
    sit(&radar, 16600);
    step_out(&radar, 16900);
    uint8_t frame[30];
    make_frame(frame, 1000, 2000);
    put_coordinate(frame + 12, 250);
    put_coordinate(frame + 14, 800);
    ld2450_update(&radar, frame, sizeof(frame), 17300);
    CHECK(radar.targets == 2 && radar.presence == AGENT_RADAR_SEATED);
}

static void calibrated_area(void)
{
    ld2450_t radar = {0};
    const agent_radar_point_t center = {910, 1850};
    for (uint64_t now = 0; now < 300; now += 100) report(&radar, now, center.x, center.y);
    CHECK(radar.presence == AGENT_RADAR_UNKNOWN && radar.points[0].x == center.x && radar.points[0].y == center.y);

    ld2450_set_calibration(&radar, center);
    for (uint64_t now = 300; now < 600; now += 100) report(&radar, now, center.x, center.y);
    CHECK(radar.presence == AGENT_RADAR_SEATED);
    report(&radar, 600, 1340, center.y);
    report(&radar, 700, 1470, center.y);
    report(&radar, 800, 1590, center.y);
    CHECK(radar.presence == AGENT_RADAR_SEATED);
    report(&radar, 900, 1710, center.y);
    CHECK(radar.presence == AGENT_RADAR_LEAVING);
    ld2450_set_calibration(&radar, (agent_radar_point_t){0});
    CHECK(radar.presence == AGENT_RADAR_UNKNOWN && radar.targets == 1);
    sit(&radar, 1000);
}

int main(void)
{
    protocol_report();
    frame_sync();
    departures();
    dropouts();
    calibrated_area();
    puts("PASS: LD2450 frame recovery, stationary target loss, tracked departure, return and disconnect");
    return 0;
}
