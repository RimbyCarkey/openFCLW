/* Replay addressed UART status and the actual ATT CASE_INFO reply encoder. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define FACECLAW_LIVE_HCI
#define FACECLAW_PHYSICAL_BATTERY
#define FACECLAW_CASE_BATTERY_TELEMETRY
#include "../ble-session.c"

static uint8_t sent[40];
static size_t sent_length;
static bool docked;
static struct case_battery_reading sample;

bool transport_send(const uint8_t *packet, size_t count)
{
    assert(count <= sizeof(sent));
    memcpy(sent, packet, count);
    sent_length = count;
    return true;
}

bool physical_battery_docked(void)
{
    return docked;
}

struct case_battery_reading physical_case_battery_reading(void)
{
    return sample;
}

static void expect_reply(const uint8_t *expected, size_t count, uint8_t magic)
{
    uint8_t tpl[17] = {0xaa, 0x21, 0x57, 0, 1, 1, 0x81, 0x20, 8, 1, 0x10, magic};
    size_t request_length = 12;
    if (magic >= 128) tpl[request_length++] = 1;
    tpl[request_length++] = 0x1a;
    tpl[request_length++] = 0;
    const uint16_t request_crc = faceclaw_crc(tpl + 8, request_length - 8);
    tpl[request_length++] = (uint8_t)request_crc;
    tpl[request_length++] = (uint8_t)(request_crc >> 8);
    tpl[3] = (uint8_t)(request_length - 8);
    uint8_t decoded_magic;
    assert(ble_case_info(tpl, request_length, &decoded_magic) && decoded_magic == magic);
    tpl[request_length - 1] ^= 1;
    assert(!ble_case_info(tpl, request_length, &decoded_magic));

    assert(ble_reply_case_info(0x40, tpl[2], magic));
    assert(sent_length == count + 22 && sent_length - 9 <= peer_mtu);
    assert(sent[0] == 2 && sent[1] == 0x40 && sent[9] == 0x1b);
    assert(sent[14] == tpl[2] && sent[18] == 0x81 && sent[19] == 0);
    assert(!memcmp(sent + 20, expected, count));
    assert(u16(sent + 20 + count) == faceclaw_crc(expected, count));
}

static void checksum(uint8_t frame[7])
{
    frame[6] = 0x7d + 7;
    for (unsigned i = 0; i < 6; ++i) frame[6] += frame[i];
}

int main(void)
{
    uint8_t poll[] = {0x13, 0, 1, 1, 0x80 | 61, 1, 0};
    checksum(poll);
    assert(case_status_poll_valid(poll, 1));
    assert(!case_status_poll_valid(poll, 0));
    poll[6] ^= 1;
    assert(!case_status_poll_valid(poll, 1));
    poll[4] = 0x80 | 101;
    checksum(poll);
    assert(!case_status_poll_valid(poll, 1));
    poll[4] = 0x80 | 61;
    poll[5] = 0;
    checksum(poll);
    assert(!case_status_poll_valid(poll, 1));
    poll[5] = 2;
    checksum(poll);
    assert(case_status_poll_valid(poll, 1));

    const uint8_t full[] = {8, 1, 0x10, 0x80, 1, 0x1a, 6, 8, 61, 0x10, 1, 0x20, 1};
    const uint8_t dock[] = {8, 1, 0x10, 0x80, 1, 0x1a, 2, 0x20, 1};
    const uint8_t out[] = {8, 1, 0x10, 0x80, 1, 0x1a, 0};
    const uint8_t full_zero[] = {8, 1, 0x10, 42, 0x1a, 6, 8, 0, 0x10, 0, 0x20, 1};
    docked = true;
    sample = (struct case_battery_reading){.tick = UINT32_MAX - 5, .level_and_charge = poll[4], .valid = true};
    case_battery_expire(&sample, sample.tick + CASE_BATTERY_MAX_AGE - 1);
    assert(sample.valid);
    peer_mtu = 64;
    expect_reply(full, sizeof(full), 0x80);
    peer_mtu = 23;
    expect_reply(dock, sizeof(dock), 0x80);
    peer_mtu = 64;
    docked = false;
    expect_reply(out, sizeof(out), 0x80);
    docked = true;
    case_battery_expire(&sample, sample.tick + CASE_BATTERY_MAX_AGE);
    assert(!sample.valid);
    expect_reply(dock, sizeof(dock), 0x80);
    sample.valid = true;
    sample.level_and_charge = 0;
    expect_reply(full_zero, sizeof(full_zero), 42);
    puts("Case battery: addressed polls and five exact CRC-valid ATT replies");
    return 0;
}
