#ifndef FACECLAW_SESSION_CONTROLS_H
#define FACECLAW_SESSION_CONTROLS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum SettingsResult {
    SETTINGS_IGNORED,
    SETTINGS_READ,
    SETTINGS_LEASE,
};

struct SessionControls {
    uint32_t reads;
    uint32_t framebuffer_acquires;
    uint32_t framebuffer_releases;
    uint32_t wake_acquires;
    uint32_t wake_releases;
    uint32_t framebuffer_active;
    uint32_t wake_active;
    uint32_t framebuffer_renewed;
    uint32_t wake_renewed;
    uint32_t wake_started_ms;
    uint32_t wake_delay_ms;
    uint16_t wake_nonce;
    uint16_t wake_sequence;
    bool wake_fallback;
};

uint16_t faceclaw_crc(const uint8_t *bytes, size_t length);
enum SettingsResult session_settings(struct SessionControls *state, const uint8_t *tpl,
                                     size_t length, uint32_t tick, uint32_t now_ms, uint8_t *magic);
uint16_t session_offer_wake(struct SessionControls *state, uint32_t now_ms, bool double_tap);
bool session_take_fallback(struct SessionControls *state, uint32_t now_ms);
void session_expire(struct SessionControls *state, uint32_t tick);
void session_disconnect(struct SessionControls *state);

#endif
