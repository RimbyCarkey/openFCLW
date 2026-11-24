#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "nema-prologue.h"

/* This target exercises the pinned Blackwall board's Nema DMA model.
 * Power trim and timings have no physical-hardware qualification. */
#define MMIO(address) (*(volatile uint32_t *)(address))
#define POWER_ENABLE 0x40021004u
#define POWER_STATUS 0x40021008u
#define GPU_POWER (1u << 18)
#define GPU_REG(offset) MMIO(0x40090000u + (offset))
#define WIDTH 576u
#define HEIGHT 288u
#define XY(x, y) ((x) | ((y) << 16))
#define COUNT(array) (sizeof(array) / sizeof(*(array)))

static uint32_t ring[256] __attribute__((section(".display"), aligned(16)));
static uint32_t commands[64] __attribute__((section(".display"), aligned(16)));
static uint8_t frame[WIDTH * HEIGHT] __attribute__((section(".display"), aligned(16)));
static uint32_t cursor;

volatile uint32_t display_phase;
volatile uint32_t display_wakes;

static void field(uint32_t address, uint32_t mask, uint32_t value)
{
    MMIO(address) = (MMIO(address) & ~mask) | value;
}

static bool start_gpu(void)
{
    static const uint32_t trim_registers[] = {
        0x4002036c, 0x40020088, 0x40020044, 0x4002004c, 0x40020374,
        0x40020080, 0x40021108, 0x400201b0, 0x40020344, 0x4002034c,
        0x40020358, 0x40020354,
    };
    for (size_t i = 0; i < COUNT(trim_registers); ++i) {
        (void)MMIO(trim_registers[i]);
    }

    static const uint32_t buck_override[] = {
        0xe000, 0x2e000, 0x6e000, 0xee000, 0xfe000, 0xfe000,
        0xfe00e, 0xfe00f, 0xfe00f, 0xfe1cf, 0xfe1ef,
    };
    for (size_t i = 0; i < COUNT(buck_override); ++i) {
        MMIO(0x40020060) = buck_override[i];
    }
    MMIO(0x40020378) = 0x80000000;
    MMIO(0x4002033c) = 0xf;
    uint32_t core = MMIO(0x40020080) & 1023u;
    field(0x40020080, 1023, core > 7 ? core - 7 : 0);
    MMIO(0x40021100) = 1;
    field(0x40020088, 63, 1);
    field(0x400201b0, 0x18000, 0x10000);
    if ((MMIO(0x40021108) & 0x30) != 0x30) {
        return false;
    }

    uint32_t trim = MMIO(0x4002004c) & 127u;
    field(0x4002004c, 127, trim > 10 ? trim - 10 : 0);
    field(0x40004044, 33, 33);
    field(0x40021000, 3, 2);
    MMIO(0x40021090) = 1;
    MMIO(0x4002108c) = 3;

    core = MMIO(0x40020080) & 1023u;
    field(0x40020080, 1023, core > 1011 ? 1023 : core + 12);
    field(0x40020088, 63, 5);
    static const uint32_t switch_bits[] = {1u << 29, 1u << 28, 1u << 31, 1u << 30};
    for (size_t i = 0; i < COUNT(switch_bits); ++i) {
        field(0x40020380, switch_bits[i], switch_bits[i]);
    }
    field(0x40020344, 0x3e000000, 6u << 25);
    field(0x40020344, 0xf800, 6u << 11);
    field(0x4002034c, 0x3e000000, 5u << 25);
    field(0x4002034c, 0xf800, 5u << 11);
    field(0x40020358, 0x1f00, 13u << 8);
    field(0x40020354, 0x3e0000, 19u << 17);
    for (size_t i = 0; i < COUNT(switch_bits); ++i) {
        field(0x40020380, switch_bits[i], 0);
    }
    field(0x40020080, 1023, core);
    field(0x40020088, 63, 1);
    field(POWER_ENABLE, GPU_POWER, GPU_POWER);
    if (!(MMIO(POWER_STATUS) & GPU_POWER)) {
        return false;
    }

    GPU_REG(0xf8) = 0;
    GPU_REG(0x148) = 0;
    GPU_REG(0xec) = (uint32_t)(uintptr_t)ring | 6u;
    GPU_REG(0xf0) = (uint32_t)(uintptr_t)ring;
    GPU_REG(0xf4) = sizeof(ring);
    if (GPU_REG(0x1ec) != 0x86362000) {
        return false;
    }
    GPU_REG(0xe8) = 0;
    GPU_REG(0xfc) = 0;
    GPU_REG(0x388) = 1;
    for (size_t i = 0; i < COUNT(nema_prologue); ++i) {
        ring[cursor++] = nema_prologue[i];
    }
    return true;
}

static void submit_frame(bool visible, uint32_t id)
{
    size_t length = 0;
    static const uint32_t surface[] = {
        4, 0x09000000u | WIDTH, 8, XY(WIDTH, HEIGHT), 0x110, 0, 0x114, XY(WIDTH, HEIGHT),
        0x1d0, 0x504, 0x118, 0x90000000, 0x11c, 0x141f001f,
        0x12c, 0xff000000, 0x104, 0, 0x108, XY(WIDTH, HEIGHT), 0xff000100, 2,
    };
    commands[length++] = 0;
    commands[length++] = (uint32_t)(uintptr_t)frame;
    for (size_t i = 0; i < COUNT(surface); ++i) {
        commands[length++] = surface[i];
    }
    if (visible) {
        static const uint32_t pattern[] = {
            0x12c, 0xffffffff,
            0x104, XY(48, 40), 0x108, XY(240, 112), 0xff000100, 2,
            0x104, XY(336, 152), 0x108, XY(528, 248), 0xff000100, 2,
        };
        for (size_t i = 0; i < COUNT(pattern); ++i) {
            commands[length++] = pattern[i];
        }
    }

    ring[cursor++] = 0xf0;
    ring[cursor++] = (uint32_t)(uintptr_t)commands;
    ring[cursor++] = 0x200f4;
    ring[cursor++] = (uint32_t)length;
    uint32_t end = (uint32_t)(uintptr_t)&ring[cursor + 8];
    ring[cursor++] = 0x148;
    ring[cursor++] = id;
    ring[cursor++] = 0xf8;
    ring[cursor++] = 1;
    ring[cursor++] = 0xff0000f0;
    ring[cursor++] = end;
    ring[cursor++] = 0xff0000f4;
    ring[cursor++] = sizeof(ring);
    __asm volatile("dsb" ::: "memory");
    GPU_REG(0xec) = end | 4u;
    GPU_REG(0xf8) = 0;
}

#ifdef FACECLAW_DISPLAY_SMOKE
void display_wake_irq(void)
{
    MMIO(0xe000e180) = 1;
    ++display_wakes;
}

void display_run(const volatile uint32_t *timer_interrupts)
{
    if (!start_gpu()) {
        display_phase = UINT32_MAX;
        return;
    }
    submit_frame(true, 1);
    display_phase = 1;

    /* Re-arm the one-shot SysTick used by the standalone startup test. */
    while (*timer_interrupts == 0) {
        __asm volatile("wfi");
    }
    MMIO(0xe000e014) = 99999;
    MMIO(0xe000e018) = 0;
    MMIO(0xe000e010) = 7;
    while (*timer_interrupts < 2) {
        __asm volatile("wfi");
    }
    submit_frame(false, 2);
    /* External IRQ 0 is the synthetic wake input in this profile. */
    MMIO(0xe000e100) = 1;
    display_phase = 2;
    while (!display_wakes) {
        __asm volatile("wfi");
    }
    submit_frame(true, 3);
    display_phase = 3;
}
#elif defined(FACECLAW_TRANSPORT_SMOKE)
bool display_start(void)
{
    return start_gpu();
}

void display_submit(bool visible, uint32_t id)
{
    submit_frame(visible, id);
}
#endif
