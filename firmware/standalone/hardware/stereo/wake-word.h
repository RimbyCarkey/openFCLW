#ifndef FACECLAW_WAKE_WORD_H
#define FACECLAW_WAKE_WORD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool wake_word_arm(void);
bool wake_word_feed(const int16_t *samples, size_t count);

#ifdef __cplusplus
}
#endif

#endif
