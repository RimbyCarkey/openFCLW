/* Host-only check. Include the store to simulate interrupted writes at the slot boundary. */
#define FACECLAW_BOND_MRAM
#include "cordio-bond-fixture.c"
#include <assert.h>
#include <stdio.h>

_Alignas(struct bond_slot) uint8_t bond_mram_start[2 * sizeof(struct bond_slot)];
static unsigned calls_before_failure = 3;

bool bond_mram_program(volatile void *destination, const void *source, unsigned length)
{
    volatile uint8_t *target = destination;
    const uint8_t *bytes = source;
    if (!calls_before_failure) return false;
    --calls_before_failure;
    for (unsigned i = 0; i < length; ++i) target[i] = bytes[i];
    return true;
}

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
    assert(slots[1].tag == 0);
    assert(bond_store_report.committed == 1 && bond_store_report.unchanged == 1);
    for (unsigned phase = 0; phase < 3; ++phase) {
        calls_before_failure = phase;
        cordio_bond_write(second, irk, 1, peer);
        assert(bond_store_report.failed == phase + 1 && bond_store_report.committed == 1);
        assert(cordio_bond_load() && !memcmp(cordio_bond_key(), first, 16));
    }
    calls_before_failure = 3;
    cordio_bond_write(second, irk, 1, peer);
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), second, 16));
    assert(bond_store_report.committed == 2 && bond_store_report.unchanged == 1);
    slots[1].tag = 0;
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), first, 16));
    slots[1].tag = VALID_TAG;
    slots[1].record[LTK] ^= 1;
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), first, 16));
    slots[1].record[LTK] ^= 1;
    slots[1].generation ^= 1;
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), first, 16));
    slots[1].generation ^= 1;
    slots[1].version++;
    assert(cordio_bond_load() && !memcmp(cordio_bond_key(), first, 16));
    slots[0].tag = 0;
    assert(!cordio_bond_load() && cordio_bond_key() == NULL);
    puts("Save counters, all three write failure phases, fallback and corruption checks passed.");
}
