#ifndef FACECLAW_ACCESSORY_KEYBOARD_H
#define FACECLAW_ACCESSORY_KEYBOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool keyboard_control_frame(const uint8_t *frame, size_t length);
bool keyboard_poll(uint16_t phone_handle, uint32_t now);
void keyboard_phone_disconnected(void);
void keyboard_scan_event(uint8_t event, uint8_t status);
void keyboard_advertisement(const uint8_t *report);
void keyboard_connection_event(uint8_t event, uint8_t status);
bool keyboard_receive_att(const uint8_t *att, size_t size);

#endif
