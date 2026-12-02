#ifndef FACECLAW_CORDIO_SESSION_H
#define FACECLAW_CORDIO_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void cordio_session_init(void);
void cordio_session_address(const uint8_t *address);
void cordio_session_connected(uint16_t handle, uint8_t peer_type, const uint8_t *peer,
                              const uint8_t *local_rpa, const uint8_t *peer_rpa);
void cordio_session_disconnected(uint16_t handle, uint8_t reason);
bool cordio_session_auth(const uint8_t *frame);
void cordio_session_smp(uint16_t handle, uint8_t *acl, size_t payload_size);
bool cordio_session_event(const uint8_t *packet, size_t length);
bool cordio_session_ok(void);

bool cordio_accessory_pair(void);
bool cordio_accessory_secure(void);
uint8_t cordio_accessory_error(void);

#endif
