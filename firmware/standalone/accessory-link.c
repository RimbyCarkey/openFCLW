#include "accessory-link.h"
#include "ble-session.h"
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
#include "cordio-session.h"
#include "accessory-r1.h"
#endif

volatile uint32_t accessory_target[2];
uint32_t accessory_handle;
static bool connecting;
static uint8_t scan_state;
static uint8_t ring_id[3];
static uint8_t candidate[6];
static uint8_t candidate_type;

enum { SCAN_IDLE, SCAN_CONFIGURING, SCAN_STARTING, SCAN_ACTIVE, SCAN_STOPPING };

static bool scan_enable(bool enabled)
{
    const uint8_t command[] = {1, 0x0c, 0x20, 2, enabled, 0};
    scan_state = enabled ? SCAN_STARTING : SCAN_STOPPING;
    return transport_send(command, sizeof(command));
}

static bool connect(const uint8_t address[6], uint8_t type)
{
    uint8_t command[] = {1, 0x0d, 0x20, 25, 0x10, 0, 0x10, 0, 0, type,
                         0, 0, 0, 0, 0, 0, 0, 8, 0, 0x18, 0, 0, 0, 0xc8, 0, 0, 0, 0, 0};
    for (unsigned i = 0; i < 6; ++i) command[10 + i] = address[i];
    connecting = true;
    return transport_send(command, sizeof(command));
}

static bool ring_advertisement(const uint8_t *data, size_t length)
{
    static const uint8_t prefix[] = "EVEN R1_";
    static const uint8_t hex[] = "0123456789ABCDEF";
    while (length && data[0]) {
        size_t field = data[0];
        if (field >= length) return false;
        if (data[1] == 9 && field == sizeof(prefix) + 6) {
            for (unsigned i = 0; i < sizeof(prefix) - 1; ++i)
                if (data[2 + i] != prefix[i]) return false;
            for (unsigned i = 0; i < 3; ++i) {
                if (data[10 + 2 * i] != hex[ring_id[i] >> 4]
                    || data[11 + 2 * i] != hex[ring_id[i] & 15]) return false;
            }
            return true;
        }
        data += field + 1;
        length -= field + 1;
    }
    return false;
}

static bool scan_reports(const uint8_t *report, size_t length, unsigned count)
{
    while (count-- && length >= 10) {
        size_t data_length = report[8];
        size_t size = 10 + data_length;
        if (data_length > 31 || size > length) return true;
        if (report[0] == 0 && report[1] <= 1
            && ring_advertisement(report + 9, data_length)) {
            candidate_type = report[1];
            for (unsigned i = 0; i < 6; ++i) candidate[i] = report[2 + i];
            return scan_enable(false);
        }
        report += size;
        length -= size;
    }
    return true;
}

bool accessory_poll(uint16_t phone_handle)
{
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
    if (accessory_handle) {
        if (cordio_accessory_secure()) return accessory_r1_start((uint16_t)accessory_handle);
        return cordio_accessory_pair();
    }
#endif
    uint32_t upper = accessory_target[1];
    if (!phone_handle || !upper || connecting || accessory_handle || scan_state) return true;

    uint32_t lower = accessory_target[0];
    accessory_target[1] = 0;
    if (upper == 0x40000000) {
        for (unsigned i = 0; i < 3; ++i) ring_id[i] = (uint8_t)(lower >> (8u * i));
        const uint8_t parameters[] = {1, 0x0b, 0x20, 7, 0, 0x30, 0, 0x20, 0, 0, 0};
        scan_state = SCAN_CONFIGURING;
        return transport_send(parameters, sizeof(parameters));
    }
    const uint8_t address[] = {lower, lower >> 8, lower >> 16, lower >> 24, upper, upper >> 8};
    return connect(address, 0);
}

static uint16_t handle_at(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | (bytes[1] << 8));
}

bool accessory_event(const uint8_t *packet, size_t length)
{
    if (scan_state && length == 7 && packet[0] == 4 && packet[1] == 0x0e
        && packet[2] == 4 && packet[5] == 0x20) {
        if (scan_state == SCAN_CONFIGURING && packet[4] == 0x0b) {
            if (packet[6]) scan_state = SCAN_IDLE;
            else scan_enable(true);
            return true;
        }
        if (packet[4] == 0x0c) {
            if (scan_state == SCAN_STARTING) scan_state = packet[6] ? SCAN_IDLE : SCAN_ACTIVE;
            else if (scan_state == SCAN_STOPPING) {
                scan_state = SCAN_IDLE;
                if (!packet[6]) connect(candidate, candidate_type);
            }
            return true;
        }
    }
    if (scan_state && length >= 5 && packet[0] == 4 && packet[1] == 0x3e
        && packet[2] + 3u == length && packet[3] == 2) {
        if (scan_state == SCAN_ACTIVE) scan_reports(packet + 5, length - 5, packet[4]);
        return true;
    }
    if (length == 7 && packet[0] == 4 && packet[1] == 0x0f && packet[2] == 4
        && packet[5] == 0x0d && packet[6] == 0x20) {
        if (packet[3]) connecting = false;
        return true;
    }
    if (connecting && length == 22 && packet[0] == 4 && packet[1] == 0x3e
        && packet[2] == 19 && packet[3] == 1 && packet[7] == 0) {
        connecting = false;
        uint16_t handle = handle_at(packet + 5);
        if (!packet[4] && handle && handle <= 0x0eff) {
            accessory_handle = handle;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
            cordio_session_connected(handle, packet[8], packet + 9);
#endif
        }
        return true;
    }
    if (accessory_handle && length == 7 && packet[0] == 4
        && packet[1] == 5 && packet[2] == 4 && packet[3] == 0
        && handle_at(packet + 4) == accessory_handle) {
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
        cordio_session_disconnected((uint16_t)accessory_handle, packet[6]);
        accessory_r1_reset();
#endif
        accessory_handle = 0;
        return true;
    }
    return false;
}
