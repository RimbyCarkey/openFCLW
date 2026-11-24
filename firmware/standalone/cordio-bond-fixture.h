#ifndef FACECLAW_CORDIO_BOND_FIXTURE_H
#define FACECLAW_CORDIO_BOND_FIXTURE_H

#include <stdbool.h>
#include <stdint.h>

bool cordio_bond_load(void);
void cordio_bond_write(const uint8_t *ltk, const uint8_t *irk, uint8_t type, const uint8_t *address);
bool cordio_bond_privacy_commands(uint8_t add[43], uint8_t enable[5]);
bool cordio_bond_matches(uint8_t peer_type, const uint8_t *peer);
uint8_t *cordio_bond_key(void);

#endif
