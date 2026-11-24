#ifndef FACECLAW_ACCESSORY_LINK_H
#define FACECLAW_ACCESSORY_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern uint32_t accessory_handle;

bool accessory_poll(uint16_t phone_handle);
bool accessory_event(const uint8_t *packet, size_t length);

#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
bool accessory_available(void);
bool accessory_keyboard_scan(void);
bool accessory_keyboard_stop_scan(void);
bool accessory_keyboard_connect(uint8_t type, const uint8_t address[6]);
bool accessory_keyboard_close(void);
bool accessory_keyboard_pair(void);
bool accessory_keyboard_connected(void);
bool accessory_send_att(uint16_t handle, const uint8_t *att, uint8_t size);
#endif

#endif
