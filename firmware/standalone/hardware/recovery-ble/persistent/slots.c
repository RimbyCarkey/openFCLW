#include "slots.h"
#include "../sha256.h"

enum {
    META = 0, DIGEST = 16, READY = 48, TRIED = 64, CONFIRMED = 80,
    METADATA_MAGIC = 0x474d494fu, READY_MAGIC = 0x59444152u,
    TRIED_MAGIC = 0x44495254u, CONFIRMED_MAGIC = 0x464e4f43u,
    HANDOFF_MAGIC = 0x544f4f42u, CHUNK = 256,
};

struct Slot {
    uintptr_t base;
    uint32_t generation, length;
    bool confirmed, unused_trial;
};
static volatile uint32_t *const handoff = (volatile uint32_t *)OTA_HANDOFF;

const uint32_t ota_layout_tag[4] __attribute__((section(".ota_tag"), used)) = {
    0x4154574fu, 0x6ba20319u, 0x90d884deu, 0x5fea8b41u,
};

bool ota_layout_ready(void)
{
    const volatile uint32_t *tag = (const volatile uint32_t *)OTA_LAYOUT_TAG;
    for (unsigned i = 0; i < 4; ++i) {
        if (tag[i] != ota_layout_tag[i]) return false;
    }
    return true;
}

static bool exact_marker(uintptr_t address, uint32_t magic, uint32_t generation)
{
    const volatile uint32_t *record = (const volatile uint32_t *)address;
    return record[0] == magic && record[1] == generation &&
           record[2] == ~magic && record[3] == ~generation;
}

static bool empty_marker(uintptr_t address)
{
    const volatile uint32_t *record = (const volatile uint32_t *)address;
    return !(record[0] | record[1] | record[2] | record[3]);
}

static bool write_marker(uintptr_t address, uint32_t magic, uint32_t generation)
{
    const uint32_t record[] = {magic, generation, ~magic, ~generation};
    return ota_mram_program(address, record, sizeof(record)) && exact_marker(address, magic, generation);
}

static bool valid_image(const uint8_t *image, size_t length)
{
    if (length < 0x402u || length > OTA_LIMIT) return false;
    uint32_t stack = 0, reset = 0;
    for (unsigned i = 0; i < 4; ++i) {
        stack |= (uint32_t)image[i] << (8u * i);
        reset |= (uint32_t)image[i + 4] << (8u * i);
    }
    return stack == OTA_STACK && (reset & 1u) && (reset & ~1u) >= OTA_ITCM + 0x400u
        && (reset & ~1u) < OTA_ITCM + length;
}

static struct Slot read_slot(unsigned index)
{
    const uintptr_t base = OTA_SLOT_BASE + index * OTA_SLOT_STRIDE;
    struct Slot slot = {.base = base};
    const volatile uint32_t *meta = (const volatile uint32_t *)(base + META);
    const uint32_t generation = meta[1], length = meta[2];
    if (!generation || meta[0] != METADATA_MAGIC || meta[3] != ~length ||
        !exact_marker(base + READY, READY_MAGIC, generation) ||
        !valid_image((const uint8_t *)(base + OTA_IMAGE_OFFSET), length)) return slot;
    uint8_t digest[32];
    recovery_sha256((const uint8_t *)(base + OTA_IMAGE_OFFSET), length, digest);
    const volatile uint8_t *expected = (const volatile uint8_t *)(base + DIGEST);
    for (unsigned i = 0; i < sizeof(digest); ++i) if (expected[i] != digest[i]) return slot;
    slot.generation = generation;
    slot.length = length;
    slot.confirmed = exact_marker(base + CONFIRMED, CONFIRMED_MAGIC, generation);
    slot.unused_trial = empty_marker(base + TRIED) && empty_marker(base + CONFIRMED);
    return slot;
}

static struct Slot confirmed_slot(const struct Slot slots[2])
{
    if (slots[1].confirmed && (!slots[0].confirmed || slots[1].generation > slots[0].generation))
        return slots[1];
    if (slots[0].confirmed) return slots[0];
    return (struct Slot){0};
}

bool ota_install_verified(const uint8_t *image, size_t length)
{
    if (!ota_layout_ready() || !valid_image(image, length)) return false;
    const struct Slot slots[2] = {read_slot(0), read_slot(1)};
    const struct Slot good = confirmed_slot(slots);
    if (!good.base) return false;
    const struct Slot spare = good.base == slots[0].base ? slots[1] : slots[0];
    if (spare.generation > good.generation && spare.unused_trial) return false;
    if (handoff[0] == HANDOFF_MAGIC && handoff[1] == spare.base &&
        handoff[2] == spare.generation) return false;
    const uint32_t highest = good.generation > spare.generation ? good.generation : spare.generation;
    if (highest == UINT32_MAX) return false;
    const uintptr_t base = spare.base;
    const uint32_t generation = highest + 1;
    const uint32_t empty[4] = {0};
    /* Invalidate the spare before changing any of its bytes. */
    if (!ota_mram_program(base + READY, empty, sizeof(empty)) ||
        !ota_mram_program(base + TRIED, empty, sizeof(empty)) ||
        !ota_mram_program(base + CONFIRMED, empty, sizeof(empty))) return false;
    for (size_t offset = 0; offset < length; offset += CHUNK) {
        uint8_t block[CHUNK];
        const size_t used = length - offset < CHUNK ? length - offset : CHUNK;
        const size_t padded = (used + 15u) & ~15u;
        for (size_t i = 0; i < padded; ++i) block[i] = i < used ? image[offset + i] : 0;
        if (!ota_mram_program(base + OTA_IMAGE_OFFSET + offset, block, padded)) return false;
    }
    uint8_t digest[32];
    recovery_sha256(image, length, digest);
    const uint32_t meta[] = {METADATA_MAGIC, generation, length, ~(uint32_t)length};
    return ota_mram_program(base + META, meta, sizeof(meta)) &&
           ota_mram_program(base + DIGEST, digest, sizeof(digest)) &&
           write_marker(base + READY, READY_MAGIC, generation);
}

uintptr_t ota_select_boot(void)
{
    handoff[0] = 0;
    if (!ota_layout_ready()) return 0;
    const struct Slot slots[2] = {read_slot(0), read_slot(1)};
    const struct Slot good = confirmed_slot(slots);
    if (!good.base) return 0;
    const struct Slot candidate = slots[good.base == slots[0].base];
    if (candidate.generation > good.generation && candidate.unused_trial &&
        write_marker(candidate.base + TRIED, TRIED_MAGIC, candidate.generation)) {
        handoff[1] = candidate.base;
        handoff[2] = candidate.generation;
        handoff[0] = HANDOFF_MAGIC;
        return candidate.base + OTA_IMAGE_OFFSET;
    }
    return good.base + OTA_IMAGE_OFFSET;
}

bool ota_confirm_running(void)
{
    if (!ota_layout_ready() || handoff[0] != HANDOFF_MAGIC) return false;
    for (unsigned i = 0; i < 2; ++i) {
        const struct Slot slot = read_slot(i);
        if (slot.base != handoff[1] || slot.generation != handoff[2]) continue;
        if (!exact_marker(slot.base + TRIED, TRIED_MAGIC, slot.generation)) return false;
        if (!write_marker(slot.base + CONFIRMED, CONFIRMED_MAGIC, slot.generation)) return false;
        handoff[0] = 0;
        return true;
    }
    return false;
}
