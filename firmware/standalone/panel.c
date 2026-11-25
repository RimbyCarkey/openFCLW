#include "panel.h"

/* Logical MSPI0 display path. Physical power sequencing and timing
 * require separate board validation. Protocol reference: OpenCFW. */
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
static volatile enum PanelVariant panel_variant;
static enum PanelVariant configured_variant;

void panel_configure(uint32_t board_mode)
{
    switch (board_mode) {
    case 0: configured_variant = PANEL_JBD4010; break;
    case 6: configured_variant = PANEL_HONGSHI; break;
    default: configured_variant = PANEL_UNKNOWN; break;
    }
}

static bool pio_complete(void)
{
    unsigned remaining = WAIT_LIMIT;
    while (!(MSPI(0x00) & 2u) && --remaining) {}
    if (!remaining) return false;

    MSPI(0x208) = UINT32_MAX;
    return true;
}

static bool pio_write(unsigned instruction, unsigned count, uint32_t bytes)
{
    MSPI(0x0c) = instruction;
    MSPI(0x00) = (count << 16) | (instruction ? 0xc1u : 0x81u);
    if (count) MSPI(0x10) = bytes;
    return pio_complete();
}

static bool pio_read(unsigned command, bool address, unsigned count, uint32_t *value)
{
    MSPI(address ? 0x08 : 0x0c) = command;
    MSPI(0x00) = (count << 16) | (address ? 0x421u : 0x441u);
    if (!pio_complete() || !MSPI(0x1c)) return false;
    *value = MSPI(0x14);
    return true;
}

static bool init_jbd4010(void)
{
    uint32_t reply;
    if (!pio_read(0x9f, false, 4, &reply) ||
        (reply & 0xffff00u) == 0 || (reply & 0xffff00u) == 0xffff00u) return false;

    return pio_write(0x66, 0, 0) && pio_write(0x99, 0, 0)
        && pio_write(0x06, 0, 0) && pio_write(0x01, 1, 0x10)
        && pio_read(0x05, false, 1, &reply) && reply != 0x90
        && pio_read(0x35, false, 1, &reply) && reply != 0;
}

static bool init_hongshi(void)
{
    uint32_t reply;
    if (!pio_read(0x7906, true, 1, &reply) || reply != 1) return false;

    /* Bank, register and value from the OpenCFW initialization sequence.
     * Command spacing and power-up/reset timing are outside this model. */
    static const uint8_t writes[][3] = {
        {1, 0x55, 0}, {0, 0xbe, 0x84}, {1, 0x7e, 0x02}, {1, 0xa5, 0x40},
        {0, 0xf1, 0x3f}, {0, 0xe2, 0xff}, {0, 0xf7, 0xfc}, {0, 0x78, 0x0a},
        {0, 0x7c, 0x12}, {0, 0xb7, 0x80}, {0, 0xb0, 0x80}, {0, 0xf0, 0x28},
    };
    for (unsigned i = 0; i < sizeof(writes) / sizeof(*writes); ++i) {
        uint32_t bytes = (writes[i][0] ? 0x7a : 0x78) | ((uint32_t)writes[i][1] << 8)
            | ((uint32_t)writes[i][2] << 16);
        if (!pio_write(0, 3, bytes)) return false;
    }
    return pio_read(0x79f0, true, 1, &reply) && reply == 0x28;
}

static void serial_mode(void)
{
    MSPI(0x04) = 0;
    MSPI(0x84) = panel_variant == PANEL_HONGSHI ? 0x80021 : 1;
}

bool panel_start(void)
{
    ready = false;
    panel_variant = configured_variant;
    if (panel_variant == PANEL_UNKNOWN) return false;

    DEVICE_POWER |= MSPI_POWER;
    if (!(DEVICE_STATUS & MSPI_POWER)) return false;

    /* Preserve the independent MSPI1 fields. Select HFRC 192 MHz, then enable. */
    MSPI_CLOCK = (MSPI_CLOCK & ~31u) | (8u << 1);
    MSPI_CLOCK |= 1u;
    MSPI(0x200) = 0;
    MSPI(0x208) = UINT32_MAX;
    serial_mode();
    ready = panel_variant == PANEL_JBD4010 ? init_jbd4010() : init_hongshi();
    return ready;
}

bool panel_present(const uint8_t *l8)
{
    return panel_present_gain(l8, 1024);
}

bool panel_present_gain(const uint8_t *l8, uint16_t gain)
{
    if (!ready) return false;
    /* Keep the buffer unavailable if the controller ever fails to finish. */
    ready = false;

    for (unsigned i = 0; i < sizeof(transfer); ++i) transfer[i] = 0;
    uint8_t levels[16];
    for (unsigned i = 0; i < 16; ++i) levels[i] = (i * gain + 512u) / 1024u;
    for (unsigned y = 0; y < HEIGHT; ++y) {
        uint8_t *row = transfer + (Y_ROWS + y) * PANEL_STRIDE + X_BYTES;
        for (unsigned x = 0; x < WIDTH; x += 2) {
            *row++ = (levels[l8[x] >> 4] << 4) | levels[l8[x + 1] >> 4];
        }
        l8 += WIDTH;
    }

    /* Both variants use D4 and a 153,600-byte plane plus two tail bytes.
     * Hongshi embeds the 0x2c write in the address phase without an instruction. */
    const bool hongshi = panel_variant == PANEL_HONGSHI;
    MSPI(0x04) = 5;
    MSPI(0x84) = hongshi ? 0x60061 : 0x40161;
    MSPI(0x88) = 0;
    MSPI(0x90) = hongshi ? 0x054c : 0x45ec;
    MSPI(0x94) = hongshi ? 0 : 0x630062;
    const uint32_t descriptors[] = {
        0x400602b8, 0x4080,
        0x400602b8, 0x4000,
        0x40060108, (uint32_t)(uintptr_t)transfer,
        0x4006010c, hongshi ? 0x32002c00 : 0,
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

    serial_mode();
    if (!hongshi && !pio_write(0x97, 0, 0)) return false;
    ready = true;
    return true;
}
