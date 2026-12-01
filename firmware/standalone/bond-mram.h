#ifndef FACECLAW_BOND_MRAM_H
#define FACECLAW_BOND_MRAM_H

#include <stdbool.h>
#include <stdint.h>

extern uint8_t bond_mram_start[], bond_mram_end[];

bool bond_mram_program(volatile void *destination, const void *source, unsigned length);

#endif
