#ifndef FACECLAW_ACCESSORY_LINK_H
#define FACECLAW_ACCESSORY_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern uint32_t accessory_handle;

bool accessory_poll(uint16_t phone_handle);
bool accessory_event(const uint8_t *packet, size_t length);

#endif
