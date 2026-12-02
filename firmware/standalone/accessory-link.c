#include "accessory-link.h"
#include "ble-session.h"
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
#include "cordio-session.h"
#include "accessory-r1.h"
#include "accessory-keyboard.h"
#endif

volatile uint32_t accessory_target[2];
uint32_t accessory_handle;
static bool connecting;
static uint8_t scan_state;
static uint8_t ring_id[3];
static uint8_t candidate[6];
static uint8_t candidate_type;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
static bool keyboard_scanning, keyboard_owned, keyboard_pairing, keyboard_secured;
static bool rejected_ring;
#endif

enum { SCAN_IDLE, SCAN_CONFIGURING, SCAN_STARTING, SCAN_ACTIVE, SCAN_STOPPING };

static bool scan_enable(bool enabled)
{
    uint8_t command[] = {1, 0x0c, 0x20, 2, enabled, 0};
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
    command[5] = enabled && keyboard_scanning;
#endif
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

static bool scan_start(bool active)
{
    const uint8_t parameters[] = {1, 0x0b, 0x20, 7, active, 0x30, 0, 0x20, 0, 0, 0};
    scan_state = SCAN_CONFIGURING;
    return transport_send(parameters, sizeof(parameters));
}

#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
bool accessory_send_att(uint16_t handle, const uint8_t *att, uint8_t size)
{
    if (!handle || !size || size > 23) return false;
    uint8_t packet[9 + 23];
    const uint8_t header[] = {2, handle, handle >> 8, size + 4, 0, size, 0, 4, 0};
    for (unsigned i = 0; i < sizeof(header); ++i) packet[i] = header[i];
    for (unsigned i = 0; i < size; ++i) packet[9 + i] = att[i];
    return transport_send(packet, size + 9u);
}

bool accessory_available(void)
{
    return !scan_state && !connecting && !accessory_handle;
}

bool accessory_keyboard_scan(void)
{
    keyboard_scanning = true;
    return scan_start(true);
}

bool accessory_keyboard_stop_scan(void)
{
    return !keyboard_scanning || scan_state != SCAN_ACTIVE || scan_enable(false);
}

bool accessory_keyboard_connect(uint8_t type, const uint8_t address[6])
{
    keyboard_owned = true;
    if (connect(address, type)) return true;
    keyboard_owned = connecting = false;
    return false;
}

bool accessory_keyboard_close(void)
{
    if (!keyboard_owned) return true;
    if (connecting) {
        const uint8_t cancel[] = {1, 0x0e, 0x20, 0};
        return transport_send(cancel, sizeof(cancel));
    }
    uint16_t handle = (uint16_t)accessory_handle;
    const uint8_t disconnect[] = {1, 0x06, 0x04, 3, handle, handle >> 8, 0x13};
    return !handle || transport_send(disconnect, sizeof(disconnect));
}

bool accessory_keyboard_pair(void)
{
    if (!keyboard_owned || keyboard_pairing || keyboard_secured) return false;
    keyboard_pairing = true;
    return true;
}

bool accessory_keyboard_connected(void)
{
    return keyboard_owned;
}

static void scan_complete(uint8_t status)
{
    keyboard_scanning = false;
    keyboard_scan_event(0x25, status);
}
#endif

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
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
        if (keyboard_scanning) {
            keyboard_advertisement(report);
        } else
#endif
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
        uint8_t error = cordio_accessory_error();
        if (error) {
            if (keyboard_owned && keyboard_pairing) {
                keyboard_pairing = false;
                keyboard_connection_event(0x2b, error);
            } else if (!keyboard_owned && !rejected_ring) {
                rejected_ring = true;
                uint16_t handle = (uint16_t)accessory_handle;
                const uint8_t disconnect[] = {1, 0x06, 0x04, 3, handle, handle >> 8, 0x13};
                return transport_send(disconnect, sizeof(disconnect));
            }
            return true;
        }
        if (keyboard_owned) {
            if (keyboard_pairing && cordio_accessory_secure()) {
                keyboard_pairing = false;
                keyboard_secured = true;
                keyboard_connection_event(0x2c, 0);
            }
            return !keyboard_pairing || cordio_accessory_pair();
        }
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
        return scan_start(false);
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
            if (packet[6]) {
                scan_state = SCAN_IDLE;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
                if (keyboard_scanning) scan_complete(packet[6]);
#endif
            } else {
                scan_enable(true);
            }
            return true;
        }
        if (packet[4] == 0x0c) {
            if (scan_state == SCAN_STARTING) {
                scan_state = packet[6] ? SCAN_IDLE : SCAN_ACTIVE;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
                if (keyboard_scanning) {
                    if (packet[6]) scan_complete(packet[6]);
                    else keyboard_scan_event(0x24, 0);
                }
#endif
            } else if (scan_state == SCAN_STOPPING) {
                scan_state = SCAN_IDLE;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
                if (keyboard_scanning) scan_complete(packet[6]);
                else
#endif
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
        if (packet[3]) {
            connecting = false;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
            if (keyboard_owned) {
                keyboard_owned = false;
                keyboard_connection_event(0x27, packet[3]);
            }
#endif
        }
        return true;
    }
    if (connecting && length == 22 && packet[0] == 4 && packet[1] == 0x3e
        && packet[2] == 19 && packet[3] == 1 && packet[7] == 0) {
        connecting = false;
        uint16_t handle = handle_at(packet + 5);
        if (!packet[4] && handle && handle <= 0x0eff) {
            accessory_handle = handle;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
            cordio_session_connected(handle, packet[8], packet + 9, NULL, NULL);
#endif
        }
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
        if (keyboard_owned) {
            uint8_t status = accessory_handle ? 0 : packet[4] ? packet[4] : 2;
            if (status) keyboard_owned = false;
            keyboard_connection_event(0x27, status);
        }
#endif
        return true;
    }
    if (accessory_handle && length == 7 && packet[0] == 4
        && packet[1] == 5 && packet[2] == 4 && packet[3] == 0
        && handle_at(packet + 4) == accessory_handle) {
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
        cordio_session_disconnected((uint16_t)accessory_handle, packet[6]);
        if (keyboard_owned) keyboard_connection_event(0x28, 0);
        keyboard_owned = keyboard_pairing = keyboard_secured = rejected_ring = false;
        accessory_r1_reset();
#endif
        accessory_handle = 0;
        return true;
    }
    return false;
}
