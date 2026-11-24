#include "accessory-link.h"
#include "ble-session.h"

volatile uint32_t accessory_target[2];
uint32_t accessory_handle;
static bool connecting;

bool accessory_poll(uint16_t phone_handle)
{
    uint32_t upper = accessory_target[1];
    if (!phone_handle || !upper || connecting || accessory_handle) return true;

    uint32_t lower = accessory_target[0];
    accessory_target[1] = 0;
    /* Legacy LE Create Connection for the known public address supplied by the lab. */
    static uint8_t command[] = {1, 0x0d, 0x20, 25, 0x10, 0, 0x10, 0, 0, 0,
                         0, 0, 0, 0, 0, 0, 0, 8, 0, 0x18, 0, 0, 0, 0xc8, 0, 0, 0, 0, 0};
    for (unsigned i = 0; i < 4; ++i) command[10 + i] = (uint8_t)(lower >> (8u * i));
    command[14] = (uint8_t)upper;
    command[15] = (uint8_t)(upper >> 8);
    connecting = true;
    return transport_send(command, sizeof(command));
}

static uint16_t handle_at(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | (bytes[1] << 8));
}

bool accessory_event(const uint8_t *packet, size_t length)
{
    if (length == 7 && packet[0] == 4 && packet[1] == 0x0f && packet[2] == 4
        && packet[5] == 0x0d && packet[6] == 0x20) {
        if (packet[3]) connecting = false;
        return true;
    }
    if (connecting && length == 22 && packet[0] == 4 && packet[1] == 0x3e
        && packet[2] == 19 && packet[3] == 1 && packet[7] == 0) {
        connecting = false;
        uint16_t handle = handle_at(packet + 5);
        if (!packet[4] && handle && handle <= 0x0eff) accessory_handle = handle;
        return true;
    }
    if (accessory_handle && length == 7 && packet[0] == 4
        && packet[1] == 5 && packet[2] == 4 && packet[3] == 0
        && handle_at(packet + 4) == accessory_handle) {
        accessory_handle = 0;
        return true;
    }
    return false;
}
