#ifndef FACECLAW_CORDIO_CRYPTO_H
#define FACECLAW_CORDIO_CRYPTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void cordio_crypto_init(void);
bool cordio_crypto_poll(void);
bool cordio_crypto_event(const uint8_t *packet, size_t size);
bool cordio_crypto_ready(void);

#endif
