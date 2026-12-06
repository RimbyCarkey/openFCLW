#include "slots.h"

#define REG32(address) (*(volatile uint32_t *)(uintptr_t)(address))
#define MEMPWREN REG32(0x40021014u)
#define MEMPWRSTATUS REG32(0x40021018u)
#define ROM_ENABLE (1u << 5)
#define ROM_READY (1u << 7)

enum { PROGRAM_ALIGNMENT = 16, CACHE_LINE = 32, MAX_PROGRAM_BYTES = 256 };
typedef int (*rom_program_fn)(uint32_t key, uint32_t operation, uintptr_t source,
                              uint32_t word_offset, uint32_t words);

/* Shared SRAM is readable by the Boot ROM. Reserve whole cache lines. */
static uint8_t *const program_buffer = (uint8_t *)OTA_PROGRAM_BUFFER;

static void cache_lines(uintptr_t address, unsigned length, uintptr_t maintenance_register)
{
    if (REG32(0xe000ed14u) & (1u << 16)) {
        __asm volatile("dsb" ::: "memory");
        for (uintptr_t line = address & ~(uintptr_t)(CACHE_LINE - 1);
             line < address + length; line += CACHE_LINE) {
            REG32(maintenance_register) = line;
        }
    }
    __asm volatile("dsb\n\tisb" ::: "memory");
}

bool ota_mram_program(uintptr_t address, const void *source, size_t length)
{
    if (!ota_layout_ready() || address < OTA_SLOT_BASE || !length ||
        length > MAX_PROGRAM_BYTES || ((address | length) & (PROGRAM_ALIGNMENT - 1))) return false;
    const uintptr_t relative = address - OTA_SLOT_BASE;
    if (relative >= 2u * OTA_SLOT_STRIDE) return false;
    const uintptr_t offset = relative % OTA_SLOT_STRIDE;
    if (length > OTA_SLOT_STRIDE - offset || (offset < OTA_IMAGE_OFFSET && offset + length > 96u))
        return false;

    uint32_t primask;
    __asm volatile("mrs %0, primask\n\tcpsid i" : "=r"(primask) :: "memory");
    const uint8_t *bytes = source;
    for (unsigned i = 0; i < length; ++i) program_buffer[i] = bytes[i];
    cache_lines((uintptr_t)program_buffer, length, 0xe000ef68u); /* DCCMVAC */

    const uint32_t power_before = MEMPWREN;
    if (!(power_before & ROM_ENABLE)) MEMPWREN = power_before | ROM_ENABLE;
    unsigned attempts = 10000;
    while (attempts && !(MEMPWRSTATUS & ROM_READY)) --attempts;

    bool written = false;
    if (attempts) {
        /* AmbiqSuite Apollo510 nv_program_main2 and its control cleanup. */
        const rom_program_fn program = (rom_program_fn)(uintptr_t)0x0200ff21u;
        const int status = program(0x12344321u, 1, (uintptr_t)program_buffer,
                                   (address - 0x00400000u) / 4, length / 4);
        REG32(0x40014008u) = 0xc3u;
        REG32(0x40014024u) = 0;
        REG32(0x40014008u) = 0;
        cache_lines(address, length, 0xe000ef5cu); /* DCIMVAC */
        written = status == 0;
        const volatile uint8_t *readback = (const volatile uint8_t *)address;
        for (unsigned i = 0; written && i < length; ++i)
            written = readback[i] == program_buffer[i];
    }
    if (!(power_before & ROM_ENABLE)) MEMPWREN = power_before;
    __asm volatile("dsb\n\tisb\n\tmsr primask, %0" :: "r"(primask) : "memory");
    return written;
}
