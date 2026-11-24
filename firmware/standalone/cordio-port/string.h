#ifndef FACECLAW_CORDIO_STRING_H
#define FACECLAW_CORDIO_STRING_H

#include <stddef.h>

void *memcpy(void *destination, const void *source, size_t size);
void *memset(void *destination, int value, size_t size);
int memcmp(const void *first, const void *second, size_t size);

#endif
