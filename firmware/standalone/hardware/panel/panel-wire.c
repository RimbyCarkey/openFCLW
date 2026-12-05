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
#define WAIT_LIMIT 6000000u
#ifndef PHYSICAL_PANEL_OFFSET
#define PHYSICAL_PANEL_OFFSET 0x0a0cu
#endif
extern volatile uint32_t panel_wire_status[4];
extern volatile uint32_t panel_payload_signature;
#if defined(FACECLAW_PANEL_STARTUP_BLACK)
volatile struct {
    uint32_t signature, rows;
} panel_startup_black_report;
#endif

static uint8_t transfer[PANEL_STRIDE * PANEL_HEIGHT + 2]
    __attribute__((section(".panel"), aligned(4)));
static bool ready;
#ifdef PHYSICAL_AMBIENT_SYNC
static bool staged;
#endif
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
    while (!(MSPI(0x204) & 1u) && --remaining) {}
    panel_wire_status[0] = MSPI(0);
    panel_wire_status[1] = MSPI(0x204);
    if (!remaining) return false;

    MSPI(0x208) = UINT32_MAX;
    return true;
}

static bool pio_write(unsigned instruction, unsigned count, uint32_t bytes)
{
    MSPI(0x208) = 1u;
    (void)MSPI(0x204);
    MSPI(0x0c) = instruction;
    MSPI(0x00) = (count << 16) | (instruction ? 0xc1u : 0x81u);
    if (count) MSPI(0x10) = bytes;
    return pio_complete();
}

#if defined(PHYSICAL_PANEL_LUMINANCE_PROBE) || defined(PHYSICAL_AMBIENT_PANEL_LUMINANCE)
static bool pio_read_control(unsigned command, bool address, unsigned count, bool turnaround, uint32_t *value)
#else
static bool pio_read(unsigned command, bool address, unsigned count, uint32_t *value)
#endif
{
    MSPI(0x208) = 1u;
    (void)MSPI(0x204);
    MSPI(address ? 0x08 : 0x0c) = command;
#if defined(PHYSICAL_PANEL_LUMINANCE_PROBE) || defined(PHYSICAL_AMBIENT_PANEL_LUMINANCE)
    const uint32_t ctrl_turnaround = turnaround ? (1u << 10) : 0;
    MSPI(0x00) = (count << 16) | (address ? 0x21u : 0x41u) | ctrl_turnaround;
#else
    MSPI(0x00) = (count << 16) | (address ? 0x421u : 0x441u);
#endif
    if (!pio_complete() || !MSPI(0x1c)) return false;
    *value = MSPI(0x14);
    panel_wire_status[2] = *value;
    return true;
}

#if defined(PHYSICAL_PANEL_LUMINANCE_PROBE) || defined(PHYSICAL_AMBIENT_PANEL_LUMINANCE)
static bool pio_read(unsigned command, bool address, unsigned count, uint32_t *value)
{
    return pio_read_control(command, address, count, true, value);
}

#endif

#ifdef PHYSICAL_PANEL_LUMINANCE_PROBE
static const unsigned trial_luminance = 2400u;
volatile uint32_t panel_drive_probe[6];
#elif defined(PHYSICAL_AMBIENT_PANEL_LUMINANCE)
static const unsigned trial_luminance = PANEL_LUMINANCE_LOW;
volatile uint32_t panel_initial_luminance;
#else
static const unsigned trial_luminance = 333u;
#endif

static bool init_jbd4010(void)
{
    uint32_t reply;
    if (!pio_read(0x9f, false, 4, &reply)) return false;
    /* The qualified G2 reply is 7a 80 20 7b in wire order. The reference
     * extracts its chip code from the two middle bytes. */
    if ((reply & 0x00ffff00u) != 0x00208000u) return false;

    if (!pio_write(0x66, 0, 0)) return false;
    if (!panel_wait(1)) return false;
    if (!pio_write(0x99, 0, 0)) return false;
    if (!panel_wait(50)) return false;
    if (!pio_write(0x06, 0, 0) || !pio_write(0x01, 1, 0x10)) return false;
#if defined(FACECLAW_PANEL_STARTUP_BLACK)
    /* Stock transfers a full frame here, before moving through the offsets.
     * Use an all-black payload and the qualified PIO writer for this comparison. */
#ifdef PHYSICAL_PANEL_TIMING
    uint32_t black_started = panel_timing_now();
#endif
    ready = true;
    bool primed = panel_present_gain(0, 0);
    ready = false;
    if (!primed) return false;
#ifdef PHYSICAL_PANEL_TIMING
    panel_timing_record(PANEL_BLACK_COMMIT, black_started);
#endif
    panel_startup_black_report.signature = panel_payload_signature;
    panel_startup_black_report.rows = panel_wire_status[3];
    if (!panel_wait(2)) return false;
#endif
#ifdef PHYSICAL_PANEL_TIMING
    uint32_t sweep_started = panel_timing_now();
#endif
    if (!pio_write(0xa9, 0, 0)) return false;
#if defined(FACECLAW_PANEL_OFFSET_SWEEP)
    /* Stock startup also visits the four corner offsets before centering. */
    static const uint16_t corner_offsets[] = {0x0000, 0x1400, 0x0018, 0x1418};
    for (unsigned i = 0; i < sizeof(corner_offsets) / sizeof(corner_offsets[0]); ++i) {
        if (!pio_write(0xc0, 2, corner_offsets[i]) || !pio_write(0x97, 0, 0)) return false;
        if (!panel_wait(1)) return false;
    }
#endif
    if (!pio_write(0xc0, 2, PHYSICAL_PANEL_OFFSET) || !pio_write(0x36, 2, ((trial_luminance & 0xffu) << 8) | (trial_luminance >> 8)) || !pio_write(0x46, 1, 0)
        || !pio_write(0x31, 1, 4) || !pio_write(0xa3, 0, 0)
        || !pio_write(0x97, 0, 0)) return false;
    if (!panel_wait(1)) return false;
    bool applied = pio_write(0x73, 0, 0) && pio_write(0x97, 0, 0);
#ifdef PHYSICAL_PANEL_LUMINANCE_PROBE
    if (applied) {
        const uint32_t prior_reply = panel_wire_status[2];
        panel_drive_probe[0] = trial_luminance;
        uint32_t luminance, current, delayed_luminance;
        /* These register replies start immediately after the instruction. */
        const bool delayed_read = pio_read(0x37, false, 2, &delayed_luminance);
        const bool luminance_read = pio_read_control(0x37, false, 2, false, &luminance);
        const bool current_read = pio_read_control(0x47, false, 1, false, &current);
        panel_drive_probe[1] = luminance_read ? ((luminance & 0xffu) << 8) | ((luminance >> 8) & 0xffu) : 0;
        panel_drive_probe[2] = current_read ? current & 0xffu : 0;
        panel_drive_probe[3] = (luminance_read ? 1u : 0u) | (current_read ? 2u : 0u) | (delayed_read ? 4u : 0u);
        panel_drive_probe[4] = delayed_read ? ((delayed_luminance & 0xffu) << 8) | ((delayed_luminance >> 8) & 0xffu) : 0;
        panel_drive_probe[5] = MSPI(0x84);
        panel_wire_status[2] = prior_reply;
    }
#endif
#ifdef PHYSICAL_PANEL_TIMING
    if (applied) panel_timing_record(PANEL_OFFSET_SWEEP, sweep_started);
#endif
    return applied;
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
    MSPI(0x44) = 0x103; /* Apollo510 SERIAL0 pads. */
    MSPI(0x04) = 0;
    MSPI(0x84) = panel_variant == PANEL_HONGSHI ? 0x80021 : 0x02100101;
}

bool panel_start(void)
{
    ready = false;
#ifdef PHYSICAL_AMBIENT_SYNC
    staged = false;
#endif
    panel_variant = configured_variant;
    if (panel_variant == PANEL_UNKNOWN) return false;

    DEVICE_POWER |= MSPI_POWER;
    unsigned wait = WAIT_LIMIT;
    while (!(DEVICE_STATUS & MSPI_POWER) && --wait) {}
    if (!wait) return false;

    /* Preserve the independent MSPI1 fields. Select HFRC 192 MHz, then enable. */
    MSPI_CLOCK = (MSPI_CLOCK & ~31u) | (8u << 1);
    MSPI_CLOCK |= 1u;
    MSPI(0x30) |= 0xc0000000u; /* Release MSPI peripheral and PIO reset. */
    MSPI(0x200) = 0;
    MSPI(0x208) = UINT32_MAX;
    serial_mode();
    ready = panel_variant == PANEL_JBD4010 ? init_jbd4010() : init_hongshi();
#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
    panel_initial_luminance = ready ? panel_read_luminance() : 0;
#endif
    return ready;
}

#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
bool panel_commit_luminance(uint16_t value)
{
    /* Follow the panel's live brightness sequence with the next frame staged. */
    if (!staged || panel_variant != PANEL_JBD4010 || !pio_write(0x06, 0, 0)) return false;
    const bool settings_written = pio_write(0xa9, 0, 0)
        && pio_write(0x36, 2, ((value & 0xffu) << 8) | (value >> 8))
        && pio_write(0x46, 1, PANEL_AMBIENT_CURRENT_CODE)
        && pio_write(0x31, 1, 4);
    /* Resume scan even if a settings write failed after display disable. */
    const bool frame_committed = pio_write(0xa3, 0, 0) && panel_commit_staged();
    return settings_written && frame_committed;
}

uint16_t panel_read_luminance(void)
{
    if (!ready || panel_variant != PANEL_JBD4010) return 0;
    const uint32_t prior_reply = panel_wire_status[2];
    uint32_t value;
    const bool read = pio_read_control(0x37, false, 2, false, &value);
    panel_wire_status[2] = prior_reply;
    return read ? ((value & 0xffu) << 8) | ((value >> 8) & 0xffu) : 0;
}
#endif

#if defined(FACECLAW_PANEL_EMISSION_COMPARE)
bool panel_set_emission(bool enabled)
{
    if (!ready || panel_variant != PANEL_JBD4010) return false;
    /* Stock JBD4010 offset handling disables display with A9 and enables it with A3. */
    serial_mode();
    return pio_write(enabled ? 0xa3u : 0xa9u, 0, 0) && pio_write(0x97, 0, 0);
}
#endif

bool panel_present(const uint8_t *l8)
{
    return panel_present_gain(l8, 1024);
}

#ifdef FACECLAW_FULL_PANEL
static bool write_panel(const uint8_t *l8, uint16_t gain, bool packed)
#elif defined(PHYSICAL_AMBIENT_SYNC)
bool panel_stage_gain(const uint8_t *l8, uint16_t gain)
#else
bool panel_present_gain(const uint8_t *l8, uint16_t gain)
#endif
{
    if (!ready) return false;
    /* Keep the buffer unavailable if the controller ever fails to finish. */
    ready = false;

    for (unsigned i = 0; i < sizeof(transfer); ++i) transfer[i] = 0;
    uint8_t levels[16];
    for (unsigned i = 0; i < 16; ++i) levels[i] = (i * gain + 512u) / 1024u;
#if defined(FACECLAW_PANEL_FULL_BORDER)
    extern bool panel_full_border_enabled;
    (void)l8;
    if (panel_full_border_enabled) {
        /* A four-pixel border at the edges of the packed transfer. */
        const uint8_t packed = (levels[15] << 4) | levels[15];
        for (unsigned y = 0; y < PANEL_HEIGHT; ++y) {
            uint8_t *row = transfer + y * PANEL_STRIDE;
            for (unsigned x = 0; x < 2; ++x) {
                row[x] = packed;
                row[PANEL_STRIDE - 1 - x] = packed;
            }
            if (y < 4 || y >= PANEL_HEIGHT - 4) {
                for (unsigned x = 2; x < PANEL_STRIDE - 2; ++x) row[x] = packed;
            }
        }
    }
#else
    /* A startup black transfer has no scene pixels to pack. */
    if (l8) {
#ifdef FACECLAW_FULL_PANEL
        if (packed) {
            for (unsigned i = 0; i < PANEL_STRIDE * PANEL_HEIGHT; ++i)
                transfer[i] = (levels[l8[i] >> 4] << 4) | levels[l8[i] & 15u];
        } else
#endif
        {
            for (unsigned y = 0; y < HEIGHT; ++y) {
                uint8_t *row = transfer + (Y_ROWS + y) * PANEL_STRIDE + X_BYTES;
                for (unsigned x = 0; x < WIDTH; x += 2) {
                    *row++ = (levels[l8[x] >> 4] << 4) | levels[l8[x + 1] >> 4];
                }
                l8 += WIDTH;
            }
        }
    }
#endif

#if defined(FACECLAW_PANEL_ROW_MARKERS)
    extern bool panel_markers_enabled;
    if (panel_markers_enabled) {
        /* Three short ticks per side, with the shortest nearest the outer edge. */
        static const struct { unsigned row, width; } markers[] = {
            {2, 28}, {26, 48}, {62, 72}, {414, 72}, {450, 48}, {474, 28},
        };
        for (unsigned i = 0; i < sizeof(markers) / sizeof(markers[0]); ++i) {
            const unsigned left = (PANEL_WIDTH - markers[i].width) / 4;
            for (unsigned y = markers[i].row; y < markers[i].row + 4; ++y) {
                uint8_t *row = transfer + y * PANEL_STRIDE + left;
                for (unsigned x = 0; x < markers[i].width / 2; ++x)
                    row[x] = (levels[15] << 4) | levels[15];
            }
        }
#if defined(FACECLAW_PANEL_OUTERMOST_MARKERS)
        /* Offset the two dashes from the original centered ticks. */
        static const unsigned edge_rows[] = {0, PANEL_HEIGHT - 2};
        static const unsigned edge_columns[] = {220, 372};
        const unsigned level = levels[15] < 8 ? levels[15] * 2u : 15u;
        for (unsigned i = 0; i < 2; ++i) {
            for (unsigned y = edge_rows[i]; y < edge_rows[i] + 2; ++y) {
                for (unsigned j = 0; j < 2; ++j) {
                    uint8_t *dash = transfer + y * PANEL_STRIDE + edge_columns[j] / 2;
                    for (unsigned x = 0; x < 24; ++x)
                        dash[x] = (level << 4) | level;
                }
            }
        }
#endif
    }
#endif

    uint32_t signature = 2166136261u;
    for (unsigned i = 0; i < sizeof(transfer); ++i) signature = (signature ^ transfer[i]) * 16777619u;
    panel_payload_signature = signature;
    /* Use addressed PIO rows so no DMA-to-serial handoff is needed. */
    if (panel_variant != PANEL_JBD4010) return false;
    MSPI(0x44) = 0x10f;
    MSPI(0x04) = 5; /* 1-1-4: serial instruction/address, quad payload. */
    MSPI(0x84) = 0x00080161;
    for (unsigned row = 0; row < PANEL_HEIGHT; ++row) {
        const uint8_t *line = transfer + row * PANEL_STRIDE;
        MSPI(0x208) = UINT32_MAX;
        MSPI(0x08) = (row << 18) | 0xff;
        MSPI(0x0c) = 0x62;
        MSPI(0x00) = ((PANEL_STRIDE + 2u) << 16) | 0xe1u;
        for (unsigned x = 0; x <= PANEL_STRIDE; x += 4) {
            unsigned remaining = WAIT_LIMIT;
            while ((MSPI(0x18) & 63u) >= 16u && --remaining) {}
            if (!remaining) {
                panel_wire_status[3] = 0x80000000u | row;
                return false;
            }
            uint32_t value = 0;
            if (x < PANEL_STRIDE) {
                value = line[x] | ((uint32_t)line[x + 1] << 8)
                    | ((uint32_t)line[x + 2] << 16) | ((uint32_t)line[x + 3] << 24);
            }
            MSPI(0x10) = value;
        }
        if (!pio_complete()) {
            panel_wire_status[3] = 0x40000000u | row;
            return false;
        }
        panel_wire_status[3] = row + 1;
    }
    serial_mode();
#ifdef PHYSICAL_AMBIENT_SYNC
    staged = true;
    return true;
}

void panel_discard_staged(void)
{
    if (!staged) return;
    staged = false;
    ready = true;
}

bool panel_commit_staged(void)
{
    if (!staged) return false;
    staged = false;
#endif
    if (!pio_write(0x97, 0, 0)) return false;
    ready = true;
    return true;
}

#ifdef FACECLAW_FULL_PANEL
#ifdef PHYSICAL_AMBIENT_SYNC
bool panel_stage_gain(const uint8_t *l8, uint16_t gain)
{
    return write_panel(l8, gain, false);
}

bool panel_stage_packed(const uint8_t *packed, uint16_t gain)
{
    return write_panel(packed, gain, true);
}
#endif

bool panel_present_packed(const uint8_t *packed, uint16_t gain)
{
#ifdef PHYSICAL_AMBIENT_SYNC
    return panel_stage_packed(packed, gain) && panel_commit_staged();
#else
    return write_panel(packed, gain, true);
#endif
}
#endif

#if defined(PHYSICAL_AMBIENT_SYNC) || defined(FACECLAW_FULL_PANEL)
bool panel_present_gain(const uint8_t *l8, uint16_t gain)
{
#ifdef PHYSICAL_AMBIENT_SYNC
    return panel_stage_gain(l8, gain) && panel_commit_staged();
#else
    return write_panel(l8, gain, false);
#endif
}
#endif

#ifdef PHYSICAL_CONNECTED_SLEEP
bool physical_panel_black_committed(void)
{
    return panel_startup_black_report.rows == PANEL_HEIGHT
        && panel_payload_signature == panel_startup_black_report.signature;
}
#endif
