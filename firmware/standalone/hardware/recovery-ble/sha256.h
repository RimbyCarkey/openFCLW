#ifndef OPENFCLW_RECOVERY_SHA256_H
#define OPENFCLW_RECOVERY_SHA256_H
#include <stddef.h>
#include <stdint.h>
void recovery_sha256(const uint8_t *data, size_t size, uint8_t digest[32]);
#endif
