#ifndef FACECLAW_BLE_SESSION_H
#define FACECLAW_BLE_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BLE_WRITE_HANDLE 0x0042u
#define BLE_NOTIFY_HANDLE 0x0045u

extern bool ble_notifications_enabled;

bool ble_is_ready(void);
bool ble_startup_receive(const uint8_t *packet, size_t length);
bool ble_att_receive(uint16_t connection, const uint8_t *att, size_t length);
#ifdef FACECLAW_LIVE_HCI
bool ble_restart_advertising(void);
bool ble_is_prelude(const uint8_t *tpl, size_t length);
bool ble_reply_prelude(uint16_t connection, uint8_t sequence);
bool ble_reply_settings(uint16_t connection, uint8_t sequence, uint8_t magic);
#endif
bool transport_send(const uint8_t *packet, size_t length);

#endif
