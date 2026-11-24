#include "panel-jbd4010.h"

/* Full-frame JBD4010 transfer for Blackwall's logical MSPI0 model.
 * The profile assumes the JBD variant is selected and initialized. */
#define MMIO(address) (*(volatile uint32_t *)(address))
#define MSPI(offset) MMIO(0x40060000u + (offset))
#define MSPI_CLOCK MMIO(0x40004110u)
#define DEVICE_POWER MMIO(0x40021004u)
#define DEVICE_STATUS MMIO(0x40021008u)
#define MSPI_POWER (1u << 14)
#define WIDTH 576u
#define HEIGHT 288u
#define PANEL_WIDTH 640u
#define PANEL_HEIGHT 480u
#define PANEL_STRIDE (PANEL_WIDTH / 2u)
#define X_BYTES ((PANEL_WIDTH - WIDTH) / 4u)
#define Y_ROWS ((PANEL_HEIGHT - HEIGHT) / 2u)
#define DMA_DONE (1u << 6)
#define CQ_INDEX_DONE (1u << 9)
#define CQ_PAUSED (1u << 10)
#define WAIT_LIMIT 50000u

static uint8_t transfer[PANEL_STRIDE * PANEL_HEIGHT + 2]
    __attribute__((section(".panel"), aligned(4)));
static uint32_t queue[18];
static bool ready;

bool panel_start(void)
{
    DEVICE_POWER |= MSPI_POWER;
    if (!(DEVICE_STATUS & MSPI_POWER)) return false;

    /* Preserve the independent MSPI1 fields. Select HFRC 192 MHz, then enable. */
    MSPI_CLOCK = (MSPI_CLOCK & ~31u) | (8u << 1);
    MSPI_CLOCK |= 1u;
    MSPI(0x200) = 0;
    MSPI(0x208) = UINT32_MAX;
    ready = true;
    return true;
}

bool panel_present(const uint8_t *l8)
{
    if (!ready) return false;
    /* Keep the buffer unavailable if the controller ever fails to finish. */
    ready = false;

    for (unsigned i = 0; i < sizeof(transfer); ++i) transfer[i] = 0;
    for (unsigned y = 0; y < HEIGHT; ++y) {
        uint8_t *row = transfer + (Y_ROWS + y) * PANEL_STRIDE + X_BYTES;
        for (unsigned x = 0; x < WIDTH; x += 2) {
            *row++ = (l8[x] & 0xf0u) | (l8[x + 1] >> 4);
        }
        l8 += WIDTH;
    }

    /* Stock profile uses D4 mode and a 153,600-byte plane plus two tail bytes. */
    MSPI(0x04) = 5;
    MSPI(0x84) = 0x40161;
    MSPI(0x88) = 0;
    MSPI(0x90) = 0x45ec;
    MSPI(0x94) = 0x630062;
    const uint32_t descriptors[] = {
        0x400602b8, 0x4080,
        0x400602b8, 0x4000,
        0x40060108, (uint32_t)(uintptr_t)transfer,
        0x4006010c, 0,
        0x40060110, sizeof(transfer),
        0x40060100, 0x17,
        0x40060100, 0,
        0x400602b4, 0,
        0x400602c1, 1, /* CURIDX update with interrupt marker. */
    };
    for (unsigned i = 0; i < sizeof(queue) / sizeof(*queue); ++i) queue[i] = descriptors[i];

    MSPI(0x2a8) = (uint32_t)(uintptr_t)queue;
    MSPI(0x2c0) = 0;
    MSPI(0x2c4) = 1;
    MSPI(0x2b8) = 0x4000;
    MSPI(0x2b4) = 0x80;
    __asm volatile("dsb" ::: "memory");
    MSPI(0x2a0) = 3;

    const uint32_t completed = DMA_DONE | CQ_INDEX_DONE | CQ_PAUSED;
    unsigned remaining = WAIT_LIMIT;
    while ((MSPI(0x204) & completed) != completed && --remaining) {}
    if (!remaining) return false;

    MSPI(0x2a0) = 2;
    MSPI(0x208) = UINT32_MAX;

    /* A serial instruction-only commit follows the completed quad transfer. */
    MSPI(0x04) = 0;
    MSPI(0x84) = 1;
    MSPI(0x0c) = 0x97;
    MSPI(0x00) = 0xc1;
    remaining = WAIT_LIMIT;
    while (!(MSPI(0x00) & 2u) && --remaining) {}
    if (!remaining) return false;
    MSPI(0x208) = UINT32_MAX;
    ready = true;
    return true;
}
