#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "nema-prologue.h"
#ifdef FACECLAW_PANEL_OUTPUT
#include "panel.h"
#endif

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
#define SUBMISSION_WORDS 12u
#define COUNT(array) (sizeof(array) / sizeof(*(array)))

#ifdef FACECLAW_APP_DISPLAY
#define RING_WORDS 4096u
#else
#define RING_WORDS 256u
#endif
static uint32_t ring[RING_WORDS] __attribute__((section(".display"), aligned(16)));
static uint32_t commands[64] __attribute__((section(".display"), aligned(16)));
static uint8_t frame[WIDTH * HEIGHT] __attribute__((section(".display"), aligned(16)));
static uint32_t cursor;

#ifdef FACECLAW_APP_DISPLAY
static uint8_t staging[WIDTH * HEIGHT] __attribute__((section(".staging"), aligned(16)));
static uint8_t *front;
static uint8_t *back;
static uint32_t completion_id;
#define GPU_IRQ (1u << 28)
#define NVIC_PENDING MMIO(0xe000e200u)
#define NVIC_CLEAR_PENDING MMIO(0xe000e280u)
#endif

volatile uint32_t display_phase;
volatile uint32_t display_wakes;

static void field(uint32_t address, uint32_t mask, uint32_t value)
{
    MMIO(address) = (MMIO(address) & ~mask) | value;
}

static void set_gpu_voltage(bool active)
{
    uint32_t core = MMIO(0x40020080) & 1023u;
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
    field(0x40020358, 0x1f00, (active ? 13u : 7u) << 8);
    field(0x40020354, 0x3e0000, (active ? 19u : 10u) << 17);
    if (!active) {
        field(0x40020080, 1023, core);
        field(0x40020088, 63, 1);
    }
    for (size_t i = 0; i < COUNT(switch_bits); ++i) {
        field(0x40020380, switch_bits[i], 0);
    }
    if (active) {
        field(0x40020080, 1023, core);
        field(0x40020088, 63, 1);
    }
}

static bool initialize_ring(void)
{
    field(POWER_ENABLE, GPU_POWER, GPU_POWER);
    if (!(MMIO(POWER_STATUS) & GPU_POWER)) return false;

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
    cursor = 0;
#ifdef FACECLAW_APP_DISPLAY
    NVIC_CLEAR_PENDING = GPU_IRQ;
    completion_id = 0;
#endif
    for (size_t i = 0; i < COUNT(nema_prologue); ++i) {
        ring[cursor++] = nema_prologue[i];
    }
    return true;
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

    set_gpu_voltage(true);
    return initialize_ring();
}

#ifdef FACECLAW_APP_DISPLAY
static bool recycle_ring(void)
{
    field(POWER_ENABLE, GPU_POWER, 0);
    if (MMIO(POWER_STATUS) & GPU_POWER) return false;
    set_gpu_voltage(false);
    set_gpu_voltage(true);
    return initialize_ring();
}
#endif

static bool submit_frame(uint8_t *pixels, bool visible, uint32_t id, bool scene)
{
#ifdef FACECLAW_APP_DISPLAY
    if (cursor + SUBMISSION_WORDS >= COUNT(ring) && !recycle_ring()) return false;
    id = ++completion_id;
#endif
    size_t length = 0;
    static const uint32_t surface[] = {
        4, 0x09000000u | WIDTH, 8, XY(WIDTH, HEIGHT), 0x110, 0, 0x114, XY(WIDTH, HEIGHT),
        0x1d0, 0x504, 0x118, 0x90000000, 0x11c, 0x141f001f,
        0x12c, 0xff000000, 0x104, 0, 0x108, XY(WIDTH, HEIGHT), 0xff000100, 2,
    };
    commands[length++] = 0;
    commands[length++] = (uint32_t)(uintptr_t)pixels;
    size_t setup_words = scene ? COUNT(surface) - 8 : COUNT(surface);
    for (size_t i = 0; i < setup_words; ++i) {
        commands[length++] = surface[i];
    }
#ifdef FACECLAW_APP_DISPLAY
    if (scene) {
        /* Publish the CPU-written L8 surface through the existing Nema path.
         * Touch one pixel with its current value so the model captures L8. */
        commands[length++] = 0x12c;
        commands[length++] = 0xff000000u | pixels[0] * 0x010101u;
        commands[length++] = 0x104;
        commands[length++] = 0;
        commands[length++] = 0x108;
        commands[length++] = XY(1, 1);
        commands[length++] = 0xff000100;
        commands[length++] = 2;
    }
#endif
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
#ifdef FACECLAW_APP_DISPLAY
    /* The command list and DMA surface stay owned by the GPU until IRQ 28. */
    unsigned remaining = 100000;
    while (!(NVIC_PENDING & GPU_IRQ) && --remaining) {}
    if (!remaining) return false;
#endif
    GPU_REG(0xf8) = 0;
#ifdef FACECLAW_APP_DISPLAY
    NVIC_CLEAR_PENDING = GPU_IRQ;
#endif
    return true;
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
    submit_frame(frame, true, 1, false);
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
    submit_frame(frame, false, 2, false);
    /* External IRQ 0 is the synthetic wake input in this profile. */
    MMIO(0xe000e100) = 1;
    display_phase = 2;
    while (!display_wakes) {
        __asm volatile("wfi");
    }
    submit_frame(frame, true, 3, false);
    display_phase = 3;
}
#endif

#if defined(FACECLAW_TRANSPORT_SMOKE) || defined(FACECLAW_DISPLAY_RING_TEST) || defined(FACECLAW_DISPLAY_PANEL_TEST)
bool display_start(void)
{
#ifdef FACECLAW_APP_DISPLAY
    front = frame;
    back = staging;
#endif
#ifdef FACECLAW_PANEL_OUTPUT
    return start_gpu() && panel_start();
#else
    return start_gpu();
#endif
}

bool display_submit(bool visible, uint32_t id)
{
#ifdef FACECLAW_APP_DISPLAY
    if (!submit_frame(front, visible, id, false)) return false;
#ifdef FACECLAW_PANEL_OUTPUT
    return panel_present(front);
#else
    return true;
#endif
#else
    return submit_frame(frame, visible, id, false);
#endif
}
#endif

#ifdef FACECLAW_APP_DISPLAY
#include "rev45-scene.h"

static bool expand_band(const uint8_t *rle, size_t length, uint8_t *destination, size_t pixels)
{
    size_t written = 0;
    for (size_t offset = 0; offset < length;) {
        uint8_t entry = rle[offset++];
        unsigned count = entry >> 4;
        if (!count) {
            if (offset == length) return false;
            count = rle[offset++];
            if (!count) {
                if (length - offset < 2) return false;
                count = rle[offset] | ((unsigned)rle[offset + 1] << 8);
                offset += 2;
            }
        }
        if (!count || count > pixels - written) return false;
        if (destination) {
            for (unsigned i = 0; i < count; ++i) destination[written + i] = (entry & 15u) * 17u;
        }
        written += count;
    }
    return written == pixels;
}

bool display_write_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows)
{
    size_t pixels = rows * WIDTH;
    return expand_band(rle, length, 0, pixels)
        && expand_band(rle, length, back + y * WIDTH, pixels);
}

struct SceneSurface display_scene_surface(bool right)
{
    return (struct SceneSurface){back, WIDTH, HEIGHT, WIDTH, right};
}

void display_scene_seed(bool from_front)
{
    for (size_t i = 0; i < WIDTH * HEIGHT; ++i) back[i] = from_front ? front[i] : 0;
}

bool display_scene_gain(uint16_t gain)
{
#ifdef FACECLAW_PANEL_OUTPUT
    return panel_present_gain(front, gain);
#else
    (void)gain;
    return true;
#endif
}

bool display_present_scene_gain(uint32_t id, uint16_t gain)
{
    if (!submit_frame(back, false, id, true)) return false;
#ifdef FACECLAW_PANEL_OUTPUT
    if (!panel_present_gain(back, gain)) return false;
#else
    (void)gain;
#endif
    uint8_t *old_front = front;
    front = back;
    back = old_front;
    return true;
}

bool display_present_scene(uint32_t id)
{
    return display_present_scene_gain(id, SCENE_FADE_ONE);
}
#endif
