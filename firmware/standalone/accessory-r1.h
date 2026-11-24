#ifndef FACECLAW_ACCESSORY_R1_H
#define FACECLAW_ACCESSORY_R1_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void accessory_r1_reset(void);
bool accessory_r1_start(uint16_t link);
bool accessory_r1_att(uint16_t link, const uint8_t *att, size_t size, const uint8_t **report);

#endif
