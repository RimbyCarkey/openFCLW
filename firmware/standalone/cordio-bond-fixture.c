#include "cordio-bond-fixture.h"
#ifdef FACECLAW_BOND_MRAM
#include "bond-mram.h"
#endif
#include "session-controls.h"
#include <string.h>

#define VALID_TAG UINT32_C(0x32444e42)
#define FORMAT_VERSION UINT32_C(1)

enum { LTK = 0, IRK = 16, PEER_TYPE = 32, PEER = 33, RECORD_SIZE = 39 };

struct bond_slot {
    uint32_t tag, version, generation, crc;
    uint8_t record[RECORD_SIZE];
    uint8_t reserved[9];
};

_Static_assert(sizeof(struct bond_slot) == 64, "Bond slot layout changed");

#if defined(FACECLAW_BOND_MRAM)
static volatile struct bond_slot *const slots = (volatile void *)bond_mram_start;
#elif defined(FACECLAW_VOLATILE_BOND_STORE)
static volatile struct bond_slot retained[2];
static volatile struct bond_slot *const slots = retained;
#else
/* Provided by Blackwall. This is not a G2 storage address. */
static volatile struct bond_slot *const slots = (volatile struct bond_slot *)UINT32_C(0x27000000);
#endif

volatile struct {
    uint32_t committed, failed, unchanged;
} bond_store_report;

static uint8_t bond[RECORD_SIZE];
static bool valid;
static int active_slot = -1;
static uint32_t generation;

#ifdef FACECLAW_RAM_BOND_SEED
#ifndef FACECLAW_VOLATILE_BOND_STORE
#error RAM bond seed requires the volatile store
#endif
static bool seeded;
#endif

static uint16_t slot_crc(const struct bond_slot *slot)
{
    uint8_t checked[4 + RECORD_SIZE];
    memcpy(checked, &slot->generation, 4);
    memcpy(checked + 4, slot->record, RECORD_SIZE);
    return faceclaw_crc(checked, sizeof(checked));
}

static bool read_slot(unsigned index, struct bond_slot *slot)
{
    const volatile uint8_t *from = (const volatile uint8_t *)&slots[index];
    uint8_t *to = (uint8_t *)slot;
    for (size_t i = 0; i < sizeof(*slot); ++i) to[i] = from[i];
    return slot->tag == VALID_TAG && slot->version == FORMAT_VERSION &&
           slot->record[PEER_TYPE] <= 1 && slot->crc == slot_crc(slot);
}

bool cordio_bond_load(void)
{
#ifdef FACECLAW_RAM_BOND_SEED
    if (!seeded) {
        const volatile uint8_t *source = (const volatile void *)FACECLAW_RAM_BOND_SEED;
        volatile uint8_t *destination = (volatile void *)retained;
        for (size_t i = 0; i < sizeof(retained); ++i) destination[i] = source[i];
        seeded = true;
    }
#endif
    active_slot = -1;
    for (unsigned i = 0; i < 2; ++i) {
        struct bond_slot slot;
        if (!read_slot(i, &slot)) continue;
        uint32_t distance = slot.generation - generation;
        if (active_slot >= 0 && (distance == 0 || distance >= UINT32_C(0x80000000))) continue;
        active_slot = (int)i;
        generation = slot.generation;
        memcpy(bond, slot.record, sizeof(bond));
    }
    valid = active_slot >= 0;
    return valid;
}

static bool program_slot_bytes(volatile void *destination, const void *source, unsigned length)
{
#ifdef FACECLAW_BOND_MRAM
    return bond_mram_program(destination, source, length);
#else
    const uint8_t *from = source;
    volatile uint8_t *to = destination;
    for (unsigned i = 0; i < length; ++i) to[i] = from[i];
    return true;
#endif
}

void cordio_bond_write(const uint8_t *ltk, const uint8_t *irk, uint8_t type, const uint8_t *address)
{
    if (type > 1) {
        ++bond_store_report.failed;
        return;
    }
    struct bond_slot slot = { .version = FORMAT_VERSION, .generation = generation + 1 };
    memcpy(slot.record + LTK, ltk, 16);
    memcpy(slot.record + IRK, irk, 16);
    slot.record[PEER_TYPE] = type;
    memcpy(slot.record + PEER, address, 6);
    if (valid && !memcmp(bond, slot.record, sizeof(bond))) {
        ++bond_store_report.unchanged;
        return;
    }
    slot.crc = slot_crc(&slot);

    unsigned next = active_slot == 0 ? 1 : 0;
    volatile struct bond_slot *target = &slots[next];
    /* A header is one MRAM programming granule. Never publish it before the body. */
    const unsigned header_bytes = offsetof(struct bond_slot, record);
    if (!program_slot_bytes(target, &slot, header_bytes) ||
        !program_slot_bytes(target->record, (const uint8_t *)&slot + header_bytes,
                            sizeof(slot) - header_bytes)) {
        ++bond_store_report.failed;
        return;
    }
    slot.tag = VALID_TAG;
    if (!program_slot_bytes(target, &slot, header_bytes)) {
        ++bond_store_report.failed;
        return;
    }
    ++bond_store_report.committed;

    active_slot = (int)next;
    generation = slot.generation;
    memcpy(bond, slot.record, sizeof(bond));
    valid = true;
}

bool cordio_bond_privacy_commands(uint8_t add[43], uint8_t enable[5])
{
    if (!valid) return false;
    add[0] = 1;
    add[1] = 0x27;
    add[2] = 0x20;
    add[3] = 39;
    add[4] = bond[PEER_TYPE];
    memcpy(add + 5, bond + PEER, 6);
    memcpy(add + 11, bond + IRK, 16);
    /* The fixture advertises using the controller's public address. */
    memset(add + 27, 0, 16);
    const uint8_t command[] = {1, 0x2d, 0x20, 1, 1};
    memcpy(enable, command, sizeof(command));
    return true;
}

bool cordio_bond_matches(uint8_t peer_type, const uint8_t *peer)
{
    return valid && (peer_type & 1u) == bond[PEER_TYPE] && !memcmp(peer, bond + PEER, 6);
}

uint8_t *cordio_bond_key(void)
{
    return valid ? bond + LTK : NULL;
}
