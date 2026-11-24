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
};

uint16_t faceclaw_crc(const uint8_t *bytes, size_t length);
enum SettingsResult session_settings(struct SessionControls *state, const uint8_t *tpl,
                                     size_t length, uint32_t tick, uint8_t *magic);
void session_expire(struct SessionControls *state, uint32_t tick);
void session_disconnect(struct SessionControls *state);

#endif
