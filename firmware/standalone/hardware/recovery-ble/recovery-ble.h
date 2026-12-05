#ifndef OPENFCLW_RECOVERY_BLE_H
#define OPENFCLW_RECOVERY_BLE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool recovery_ble_att(uint16_t link, const uint8_t *att, size_t length);
void recovery_ble_disconnect(void);
void recovery_ble_poll(uint32_t ticks);
#endif
