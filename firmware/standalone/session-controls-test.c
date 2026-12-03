#include "session-controls.h"

#include <assert.h>
#include <string.h>

static enum SettingsResult command(struct SessionControls *state, const uint8_t *body, size_t size,
                                   uint32_t tick, uint8_t *magic, bool corrupt)
{
    uint8_t tpl[23] = {0xaa, 0x21, 0x45, (uint8_t)(size + 2), 1, 1, 9, 0x20};
    memcpy(tpl + 8, body, size);
    uint16_t crc = faceclaw_crc(body, size);
    tpl[8 + size] = (uint8_t)crc ^ corrupt;
    tpl[9 + size] = (uint8_t)(crc >> 8);
    return session_settings(state, tpl, size + 10, tick, tick, magic);
}

int main(void)
{
    const uint8_t read[] = {8, 2, 0x10, 0x66, 0x22, 2, 8, 1};
    const uint8_t wide_read[] = {8, 2, 0x10, 0xff, 1, 0x22, 2, 8, 1};
    uint8_t lease[] = {8, 1, 0x10, 0, 0xaa, 6, 6, 'F', 'C', 1, 5, 0, 0};
    struct SessionControls state = {0};
    uint8_t magic = 0;
    assert(command(&state, read, sizeof(read), 0, &magic, true) == SETTINGS_IGNORED);
    assert(state.reads == 0);
    assert(command(&state, read, sizeof(read), 0, &magic, false) == SETTINGS_READ && magic == 102);
    assert(command(&state, wide_read, sizeof(wide_read), 0, &magic, false) == SETTINGS_READ && magic == 255);
    assert(command(&state, lease, sizeof(lease), 0, &magic, false) == SETTINGS_LEASE);
    assert(state.framebuffer_active && !state.wake_active);
    lease[10] = 1;
    assert(command(&state, lease, sizeof(lease), 9, &magic, false) == SETTINGS_LEASE);
    assert(state.framebuffer_active && state.wake_active);
    session_expire(&state, 89);
    assert(state.framebuffer_active && state.wake_active);
    session_expire(&state, 90);
    assert(!state.framebuffer_active && state.wake_active);
    lease[10] = 5;
    assert(command(&state, lease, sizeof(lease), 95, &magic, false) == SETTINGS_LEASE);
    lease[10] = 6;
    assert(command(&state, lease, sizeof(lease), 96, &magic, false) == SETTINGS_LEASE);
    assert(!state.framebuffer_active && state.wake_active);
    lease[10] = 2;
    assert(command(&state, lease, sizeof(lease), 98, &magic, false) == SETTINGS_LEASE);
    assert(!state.framebuffer_active && !state.wake_active);
    lease[10] = 5;
    assert(command(&state, lease, sizeof(lease), UINT32_MAX - 5, &magic, false) == SETTINGS_LEASE);
    assert(command(&state, lease, sizeof(lease), 10, &magic, false) == SETTINGS_LEASE);
    session_expire(&state, 99);
    assert(state.framebuffer_active);
    session_expire(&state, 100);
    assert(!state.framebuffer_active);
    assert(command(&state, lease, sizeof(lease), 101, &magic, false) == SETTINGS_LEASE);
    session_disconnect(&state);
    assert(!state.framebuffer_active && !state.wake_active && state.framebuffer_acquires == 5);
    lease[10] = 3;
    assert(command(&state, lease, sizeof(lease), 101, &magic, false) == SETTINGS_IGNORED);
    lease[10] = 5;
    lease[11] = 1;
    assert(command(&state, lease, sizeof(lease), 101, &magic, false) == SETTINGS_IGNORED);
    assert(!state.framebuffer_active);

    state = (struct SessionControls){.wake_active = true};
    uint32_t start = UINT32_MAX - 199;
    uint16_t nonce = session_offer_wake(&state, start, true);
    assert(nonce == 1 && !session_take_fallback(&state, start + 399));
    assert(session_take_fallback(&state, start + 400));
    assert(!session_take_fallback(&state, start + 401));

    nonce = session_offer_wake(&state, 1000, false);
    assert(nonce == 2 && !session_offer_wake(&state, 1100, false));
    lease[10] = 3;
    lease[11] = 34;
    assert(command(&state, lease, sizeof(lease), 1200, &magic, false) == SETTINGS_LEASE);
    assert(state.wake_nonce == 34 && !session_take_fallback(&state, 6199));
    lease[10] = 4;
    lease[11] = 33;
    assert(command(&state, lease, sizeof(lease), 6199, &magic, false) == SETTINGS_IGNORED);
    lease[11] = 34;
    assert(command(&state, lease, sizeof(lease), 6199, &magic, false) == SETTINGS_LEASE);
    assert(!session_take_fallback(&state, 6200));

    nonce = session_offer_wake(&state, 7000, true);
    assert(nonce == 3);
    lease[10] = 3;
    lease[11] = (uint8_t)nonce;
    assert(command(&state, lease, sizeof(lease), 7100, &magic, false) == SETTINGS_LEASE);
    assert(!state.framebuffer_active && !session_take_fallback(&state, 12099));
    assert(session_take_fallback(&state, 12100));
    assert(state.wake_active && !state.framebuffer_active);
    lease[10] = 4;
    assert(command(&state, lease, sizeof(lease), 12101, &magic, false) == SETTINGS_IGNORED);
    assert(!session_take_fallback(&state, 12101));

    nonce = session_offer_wake(&state, 13000, true);
    assert(nonce == 4 && !session_offer_wake(&state, 13001, true));
    assert(session_take_fallback(&state, 13001));
    session_disconnect(&state);
    assert(!session_offer_wake(&state, 14000, true) && session_take_fallback(&state, 14000));
}
