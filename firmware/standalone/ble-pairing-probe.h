#ifndef FACECLAW_BLE_PAIRING_PROBE_H
#define FACECLAW_BLE_PAIRING_PROBE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BLE_SMP_CID 6u

bool ble_pairing_probe_auth(const uint8_t *frame, size_t length);
bool ble_pairing_probe_send(uint16_t handle, uint8_t opcode, uint8_t value);
bool ble_pairing_probe_request(uint16_t handle);
bool ble_pairing_probe_smp(uint16_t handle, const uint8_t *message, size_t length);

#endif
