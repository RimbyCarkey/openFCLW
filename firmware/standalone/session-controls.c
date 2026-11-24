#include "session-controls.h"

/* Live transport's clock advances once per modeled second. */
#define LEASE_TICKS 90u

uint16_t faceclaw_crc(const uint8_t *bytes, size_t length)
{
    uint16_t value = 0xffff;
    while (length--) {
        value ^= (uint16_t)(*bytes++ << 8);
        for (unsigned bit = 0; bit < 8; ++bit) {
            value = (uint16_t)((value << 1) ^ ((value & 0x8000) ? 0x1021 : 0));
        }
    }
    return value;
}

enum SettingsResult session_settings(struct SessionControls *state, const uint8_t *tpl,
                                     size_t length, uint32_t tick, uint8_t *magic)
{
    /* The phone sends these commands as single, CRC-checked settings records. */
    if (length < 14 || length > 23 || tpl[0] != 0xaa || tpl[1] != 0x21
        || tpl[3] != length - 8 || tpl[4] != 1 || tpl[5] != 1
        || tpl[6] != 9 || tpl[7] != 0x20) {
        return SETTINGS_IGNORED;
    }
    size_t payload = length - 10;
    uint16_t checksum = (uint16_t)(tpl[length - 2] | (tpl[length - 1] << 8));
    const uint8_t *pb = tpl + 8;
    if (checksum != faceclaw_crc(pb, payload) || pb[0] != 8 || pb[2] != 0x10) {
        return SETTINGS_IGNORED;
    }

    if (pb[1] == 2) {
        unsigned id = pb[3];
        size_t body = 4;
        if (id & 0x80u) {
            if (payload < 5 || pb[4] != 1) return SETTINGS_IGNORED;
            ++body;
        }
        if (!id || payload != body + 4 || pb[body] != 0x22 || pb[body + 1] != 2
            || pb[body + 2] != 8 || pb[body + 3] != 1) {
            return SETTINGS_IGNORED;
        }
        ++state->reads;
        *magic = (uint8_t)id;
        return SETTINGS_READ;
    }

    /* Field 101, version 1, zero magic and zero nonce for the four leases.
     * Wake claim and ready have distinct behavior and are unsupported here. */
    if (payload != 13 || pb[1] != 1 || pb[3] != 0 || pb[4] != 0xaa || pb[5] != 6
        || pb[6] != 6 || pb[7] != 'F' || pb[8] != 'C' || pb[9] != 1
        || pb[11] != 0 || pb[12] != 0) {
        return SETTINGS_IGNORED;
    }
    switch (pb[10]) {
    case 1:
        ++state->wake_acquires;
        state->wake_active = true;
        state->wake_renewed = tick;
        break;
    case 2:
        ++state->wake_releases;
        state->wake_active = false;
        break;
    case 5:
        ++state->framebuffer_acquires;
        state->framebuffer_active = true;
        state->framebuffer_renewed = tick;
        break;
    case 6:
        ++state->framebuffer_releases;
        state->framebuffer_active = false;
        break;
    default:
        return SETTINGS_IGNORED;
    }
    return SETTINGS_LEASE;
}

void session_expire(struct SessionControls *state, uint32_t tick)
{
    if (tick - state->framebuffer_renewed >= LEASE_TICKS) state->framebuffer_active = false;
    if (tick - state->wake_renewed >= LEASE_TICKS) state->wake_active = false;
}

void session_disconnect(struct SessionControls *state)
{
    state->framebuffer_active = false;
    state->wake_active = false;
}
