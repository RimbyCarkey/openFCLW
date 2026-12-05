#ifndef FACECLAW_BLE_SESSION_H
#define FACECLAW_BLE_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef FACECLAW_ACK_HISTORY
uint16_t ble_peer_att_mtu(void);
#endif

#define BLE_WRITE_HANDLE 0x0042u
#define BLE_NOTIFY_HANDLE 0x0045u

extern bool ble_notifications_enabled;

bool ble_is_ready(void);
#ifdef FACECLAW_FRESH_BOARD_ADC
extern bool ble_diagnostic_only;
#endif
bool ble_startup_receive(const uint8_t *packet, size_t length);
bool ble_att_receive(uint16_t connection, const uint8_t *att, size_t length);
#ifdef FACECLAW_LIVE_HCI
uint8_t ble_touch_source(void);
bool ble_restart_advertising(void);
bool ble_is_prelude(const uint8_t *tpl, size_t length);
bool ble_reply_prelude(uint16_t connection, uint8_t sequence);
bool ble_reply_settings(uint16_t connection, uint8_t sequence, uint8_t magic);
#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_APP_DISPLAY)
bool ble_is_shutdown(const uint8_t *tpl, size_t length, uint8_t *magic);
#endif
#ifdef FACECLAW_APP_DISPLAY
bool ble_reply_shutdown(uint16_t connection, uint8_t sequence, uint8_t magic);
#endif
#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_AWAKE_TOUCH)
bool ble_notify_foreground_touch(uint16_t connection, uint8_t source, uint8_t event);
bool ble_notify_wake(uint16_t connection, uint8_t event, uint16_t nonce);
#endif
#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_WEAR_REPORT)
bool ble_notify_wear(uint16_t connection, uint8_t wearing);
#endif
#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_PHYSICAL_AUDIO_REPLAY) || defined(FACECLAW_PHYSICAL_AUDIO_LIVE)
#include "mic-stream.h"
bool ble_mic_command(uint16_t connection, const uint8_t *tpl, size_t length, uint32_t now_ms, bool *handled);
bool ble_mixed_mic_sample(uint16_t connection, const uint8_t lc3[MIC_LC3_BYTES]);
#endif
#ifdef FACECLAW_PHYSICAL_AUDIO_LIVE
#ifdef PHYSICAL_WAKE_WORD
bool ble_audio_live_poll(uint16_t connection, bool suspended, uint32_t now_ms);
#else
bool ble_audio_live_poll(uint16_t connection);
#endif
#ifdef PHYSICAL_AUDIO_CREDIT_LIMIT
bool physical_audio_credit_available(uint8_t counter);
#endif
#endif
#ifdef FACECLAW_PHYSICAL_AUDIO_REPLAY
bool ble_audio_replay_poll(uint16_t connection, uint32_t now_ms);
#endif
#ifdef FACECLAW_INPUT_FIXTURE
bool ble_mic_sample(uint16_t connection, const uint8_t *pcm, size_t length, uint32_t now_ms);
bool ble_notify_idle_input(uint16_t connection, uint8_t source, uint8_t subtype);
bool ble_notify_keyboard(uint16_t connection, const uint8_t *record, uint8_t size);
bool ble_notify_ring_report(uint16_t connection, const uint8_t report[11]);
#endif
#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_IMU_HEAD_UP)
bool ble_notify_head_motion(uint16_t connection, uint8_t subtype);
#endif
#ifdef FACECLAW_CORDIO_SESSION
bool ble_reply_authentication(uint16_t connection, uint8_t sequence, uint8_t magic);
#endif
#if defined(FACECLAW_BATTERY_FIXTURE) || defined(FACECLAW_PHYSICAL_BATTERY)
bool ble_case_info(const uint8_t *tpl, size_t length, uint8_t *magic);
bool ble_reply_case_info(uint16_t connection, uint8_t sequence, uint8_t magic);
#endif
#endif
bool transport_send(const uint8_t *packet, size_t length);

#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_WAKE_WORD)
bool ble_notify_wake_word(uint16_t connection);
#endif

#endif
