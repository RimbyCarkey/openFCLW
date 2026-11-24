#ifndef FACECLAW_CORDIO_PAIRING_H
#define FACECLAW_CORDIO_PAIRING_H

#include <stdbool.h>
#include <stdint.h>

bool cordio_pairing_init(void);
bool cordio_pairing_poll(uint32_t ticks);
bool cordio_pairing_request(uint16_t handle);
void cordio_pairing_finish(uint16_t handle);

#endif
