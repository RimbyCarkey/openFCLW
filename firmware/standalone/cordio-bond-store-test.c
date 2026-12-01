/* Host-only check. Include the store to simulate interrupted writes at the slot boundary. */
#define FACECLAW_VOLATILE_BOND_STORE
#include "cordio-bond-fixture.c"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    const uint8_t first[16] = {11};
    const uint8_t second[16] = {22};
    const uint8_t irk[16] = {33};
    const uint8_t peer[6] = {44};
    assert(!cordio_bond_load());
    cordio_bond_write(first, irk, 1, peer);
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), first, 16));
    cordio_bond_write(first, irk, 1, peer);
    assert(retained[1].tag == 0);
    cordio_bond_write(second, irk, 1, peer);
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), second, 16));
    retained[1].tag = 0;
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), first, 16));
    retained[1].tag = VALID_TAG;
    retained[1].record[LTK] ^= 1;
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), first, 16));
    retained[1].record[LTK] ^= 1;
    retained[1].generation ^= 1;
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), first, 16));
    retained[1].generation ^= 1;
    retained[1].version++;
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), first, 16));
    retained[0].tag = 0;
    assert(!cordio_bond_load() && cordio_bond_key() == NULL);
    puts("Blank, duplicate, replacement, interrupted marker, corruption, and invalid slots passed.");
}
