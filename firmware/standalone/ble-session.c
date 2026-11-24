#include "ble-session.h"

/* Bounded session fixture. The controller and air link live in Blackwall. */
#define CCCD_HANDLE 0x0046u
#define SERVICE_HANDLE 0x0040u
#define ATT_MTU 23u
#define UUID(tail) 0x##tail, 0x54, 0x2e, 0xc7, 0x8a, 0x0e, 0x73, 0x90, \
                  0xe1, 0x11, 0xc2, 0x08, 0x60, 0x27, 0x00, 0x00

static const uint8_t reset[] = {1, 0x03, 0x0c, 0};
/* Enable LE Meta at the controller and Connection Complete in its LE mask. */
static const uint8_t event_mask[] = {1, 0x01, 0x0c, 8, 0, 0, 0, 0, 0, 0, 0, 0x20};
static const uint8_t le_event_mask[] = {1, 0x01, 0x20, 8, 1, 0, 0, 0, 0, 0, 0, 0};
static const uint8_t adv_parameters[] = {
    1, 0x06, 0x20, 15, 0xa0, 0, 0xa0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 0,
};
static const uint8_t adv_data[36] = {
    1, 0x08, 0x20, 32, 21, 2, 1, 6, 17, 7, UUID(50),
};
static const uint8_t adv_enable[] = {1, 0x0a, 0x20, 1, 1};
static const struct {
    const uint8_t *bytes;
    size_t length;
} commands[] = {
    {reset, sizeof(reset)},
    {event_mask, sizeof(event_mask)},
    {le_event_mask, sizeof(le_event_mask)},
    {adv_parameters, sizeof(adv_parameters)},
    {adv_data, sizeof(adv_data)},
    {adv_enable, sizeof(adv_enable)},
};

#define COMMAND_COUNT (sizeof(commands) / sizeof(commands[0]))

uint32_t ble_startup_step;
bool ble_notifications_enabled;

bool ble_startup_receive(const uint8_t *packet, size_t length)
{
    static const uint8_t active_event[] = {4, 0xff, 1, 1};
    size_t step = ble_startup_step;
    if (step == 0) {
        if (length != sizeof(active_event) || packet[0] != active_event[0]
            || packet[1] != active_event[1] || packet[2] != active_event[2]
            || packet[3] != active_event[3]) {
            return false;
        }
    } else if (step > COMMAND_COUNT || length != 7 || packet[0] != 4
               || packet[1] != 0x0e || packet[2] != 4 || packet[3] == 0
               || packet[4] != commands[step - 1].bytes[1]
               || packet[5] != commands[step - 1].bytes[2] || packet[6] != 0) {
        return false;
    }
    ++ble_startup_step;
    return step == COMMAND_COUNT || transport_send(commands[step].bytes, commands[step].length);
}

bool ble_is_ready(void)
{
    return ble_startup_step == COMMAND_COUNT + 1;
}

static uint16_t u16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | (bytes[1] << 8));
}

static bool reply(uint16_t connection, const uint8_t *att, size_t length)
{
    uint8_t packet[9 + ATT_MTU];
    packet[0] = 2;
    packet[1] = (uint8_t)connection;
    packet[2] = (uint8_t)(connection >> 8);
    packet[3] = (uint8_t)(length + 4);
    packet[4] = 0;
    packet[5] = (uint8_t)length;
    packet[6] = 0;
    packet[7] = 4;
    packet[8] = 0;
    for (size_t i = 0; i < length; ++i) {
        packet[9 + i] = att[i];
    }
    return transport_send(packet, length + 9);
}

bool ble_att_receive(uint16_t connection, const uint8_t *att, size_t length)
{
    uint8_t op = att[0];
    uint16_t first = length >= 3 ? u16(att + 1) : 0;
    uint16_t last = length >= 5 ? u16(att + 3) : 0;
    bool range = first != 0 && first <= last;

    switch (op) {
    case 0x02: /* Exchange MTU */
        if (length == 3 && first >= ATT_MTU) {
            static const uint8_t mtu[] = {3, ATT_MTU, 0};
            return reply(connection, mtu, sizeof(mtu));
        }
        break;
    case 0x10: /* Read By Group Type (primary service). */
        if (length == 7 && range && u16(att + 5) == 0x2800
            && first <= SERVICE_HANDLE && last >= SERVICE_HANDLE) {
            static const uint8_t service[] = {
                0x11, 20, SERVICE_HANDLE, 0, CCCD_HANDLE, 0, UUID(50),
            };
            return reply(connection, service, sizeof(service));
        }
        break;
    case 0x08: /* Read By Type (one characteristic declaration fits at MTU 23). */
        if (length == 7 && range && u16(att + 5) == 0x2803) {
            static const uint8_t declarations[][23] = {
                {9, 21, 0x41, 0, 0x04, BLE_WRITE_HANDLE, 0, UUID(01)},
                {9, 21, 0x44, 0, 0x10, BLE_NOTIFY_HANDLE, 0, UUID(02)},
            };
            for (size_t i = 0; i < sizeof(declarations) / sizeof(declarations[0]); ++i) {
                uint16_t handle = declarations[i][2];
                if (first <= handle && handle <= last) {
                    return reply(connection, declarations[i], sizeof(declarations[i]));
                }
            }
        }
        break;
    case 0x04: /* Find Information (the notification configuration descriptor). */
        if (length == 5 && range && first <= CCCD_HANDLE && CCCD_HANDLE <= last) {
            static const uint8_t descriptor[] = {5, 1, CCCD_HANDLE, 0, 2, 0x29};
            return reply(connection, descriptor, sizeof(descriptor));
        }
        break;
    case 0x12: /* Write Request (CCCD). */
        if (length == 5 && first == CCCD_HANDLE && last <= 1) {
            static const uint8_t written[] = {0x13};
            ble_notifications_enabled = last == 1;
            return reply(connection, written, sizeof(written));
        }
        break;
    default:
        /* Unhandled ATT commands have no response. */
        if (op & 0x40) {
            return true;
        }
        break;
    }
    bool discovery = op == 0x10 || op == 0x08 || op == 0x04;
    uint8_t error[] = {1, op, (uint8_t)first, (uint8_t)(first >> 8),
                       discovery ? 0x0a : op == 0x12 ? 0x13 : 0x06};
    return reply(connection, error, sizeof(error));
}
