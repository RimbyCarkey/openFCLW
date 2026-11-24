#include "input-peer.h"
#include "session-controls.h"

#define MMIO(address) (*(volatile uint32_t *)(address))
#define UART0(offset) MMIO(0x40039000u + (offset))
#define UART0_POWER (1u << 9)
#define FRAME_START 0xa7u

static uint8_t frame[15], used, expected;

static uint8_t length_for(uint8_t kind)
{
    switch (kind) {
    case INPUT_PEER_RING: return 11;
    case INPUT_PEER_TOUCH: return 9;
    case INPUT_PEER_WAKE: return 1;
    default: return 0;
    }
}

bool input_peer_start(void)
{
    MMIO(0x40021004) |= UART0_POWER;
    for (unsigned tries = 0; tries < 1000; ++tries) {
        if (!(MMIO(0x40021008) & UART0_POWER)) continue;
        UART0(0x24) = 13;
        UART0(0x28) = 1;
        UART0(0x2c) = 0x70;
        UART0(0x38) = 0;
        UART0(0x30) = 0x319;
        return true;
    }
    return false;
}

static bool send_byte(uint8_t value)
{
    for (unsigned tries = 0; tries < 1000; ++tries) {
        if (!(UART0(0x18) & (1u << 5))) {
            UART0(0) = value;
            return true;
        }
    }
    return false;
}

bool input_peer_send(uint8_t kind, const uint8_t *data)
{
    uint8_t length = length_for(kind);
    if (!length) return false;
    uint8_t packet[15] = {FRAME_START, kind};
    for (unsigned index = 0; index < length; ++index) packet[2 + index] = data[index];
    uint16_t crc = faceclaw_crc(packet, length + 2);
    packet[length + 2] = (uint8_t)crc;
    packet[length + 3] = (uint8_t)(crc >> 8);
    for (unsigned index = 0; index < length + 4u; ++index) {
        if (!send_byte(packet[index])) return false;
    }
    return true;
}

bool input_peer_poll(struct InputPeerRecord *record)
{
    for (unsigned budget = 0; budget < 32 && !(UART0(0x18) & (1u << 4)); ++budget) {
        uint32_t value = UART0(0);
        if (value > UINT8_MAX) {
            used = 0;
            UART0(4) = 0;
            continue;
        }
        if (!used && value != FRAME_START) continue;
        if (used == 1) {
            uint8_t length = length_for((uint8_t)value);
            if (!length) {
                used = value == FRAME_START ? 1 : 0;
                continue;
            }
            expected = length + 4;
        }
        frame[used++] = (uint8_t)value;
        if (used < 2 || used != expected) continue;
        used = 0;
        uint16_t crc = (uint16_t)(frame[expected - 2] | frame[expected - 1] << 8);
        if (faceclaw_crc(frame, expected - 2) != crc) continue;
        record->kind = frame[1];
        for (unsigned index = 0; index < expected - 4u; ++index) record->data[index] = frame[index + 2];
        return true;
    }
    return false;
}

void input_peer_clear(void)
{
    used = 0;
    for (unsigned budget = 0; budget < 32 && !(UART0(0x18) & (1u << 4)); ++budget) (void)UART0(0);
}
