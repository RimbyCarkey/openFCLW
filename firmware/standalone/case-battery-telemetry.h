#ifndef FACECLAW_CASE_BATTERY_TELEMETRY_H
#define FACECLAW_CASE_BATTERY_TELEMETRY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Normal wired polls are about 1.1 seconds apart at the 32,768 Hz crystal. */
enum { CASE_BATTERY_MAX_AGE = 3u * 32768u };

static inline bool case_status_poll_valid(const uint8_t frame[7], uint8_t side)
{
    if (frame[0] != 0x13 || frame[1] || frame[2] != side || frame[3] != 1
        || (frame[4] & 0x7fu) > 100 || frame[5] < 1 || frame[5] > 2) return false;
    uint8_t check = 0x7d + 7;
    for (unsigned i = 0; i < 6; ++i) check += frame[i];
    return frame[6] == check;
}

struct case_battery_reading {
    uint32_t tick;
    uint8_t level_and_charge;
    bool valid;
};

static inline void case_battery_expire(struct case_battery_reading *reading, uint32_t now)
{
    if (now - reading->tick >= CASE_BATTERY_MAX_AGE) reading->valid = false;
}

/* CASE_INFO protobuf. Keep occupancy available for small ATT MTUs and
 * when the UART sample is older than three seconds. */
static inline size_t case_battery_body(uint8_t body[14], uint8_t magic, bool docked,
                                       const struct case_battery_reading *reading, size_t limit)
{
    size_t length = 0;
    body[length++] = 8;
    body[length++] = 1;
    body[length++] = 0x10;
    body[length++] = magic;
    if (magic >= 128) body[length++] = 1;
    body[length++] = 0x1a;
    const size_t size_index = length++;
    if (docked) {
        if (reading->valid && length + 6 <= limit) {
            body[length++] = 8;
            body[length++] = reading->level_and_charge & 0x7f;
            body[length++] = 0x10;
            body[length++] = reading->level_and_charge >> 7;
        }
        body[length++] = 0x20;
        body[length++] = 1;
    }
    body[size_index] = (uint8_t)(length - size_index - 1);
    return length;
}

struct case_battery_reading physical_case_battery_reading(void);

#endif
