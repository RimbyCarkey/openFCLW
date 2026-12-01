/* Shared PMIC and panel-pin sequence for the standalone driver and board probe. */
#define REG(a) (*(volatile uint32_t *)(a))
#define GPIO_PIN(n) REG(0x40010000u + 4u * (n))
#define IOM(o) REG(0x40057000u + (o))
#define POWER REG(0x40021004u)
#define PWR_STATUS REG(0x40021008u)
#define PADKEY REG(0x40010400u)
#define RESET_SET REG(0x4001044cu)
#define RESET_CLEAR REG(0x40010468u)
#if !defined(FACECLAW_PANEL_FULL_BORDER)
#define WIDTH 576u
#define HEIGHT 288u

#ifdef FACECLAW_PHYSICAL_TRANSPORT
static uint8_t frames[WIDTH * HEIGHT] __attribute__((section(".display"), aligned(16)));
#else
static uint8_t canvas[WIDTH * HEIGHT] __attribute__((section(".display"), aligned(16)));
#endif
#endif

volatile struct {
    uint32_t magic, stage, board, iom_status, pmic, frames, cleanup, unexpected;
} panel_report;
volatile uint32_t panel_wire_status[4];
volatile uint32_t panel_payload_signature;
volatile uint32_t panel_upper_signature, panel_lower_signature;
#if defined(FACECLAW_PANEL_ROW_MARKERS)
bool panel_markers_enabled;
#endif
#if defined(FACECLAW_PANEL_FULL_BORDER)
bool panel_full_border_enabled;
#endif
#if defined(FACECLAW_PANEL_POWER_COMPARE)
volatile struct {
    uint32_t powered_black_frames, rails_off_checks, rails_off_status;
} panel_power_report;
#endif
#if defined(FACECLAW_PANEL_EMISSION_COMPARE)
extern bool panel_set_emission(bool enabled);
volatile struct {
    uint32_t powered_black_frames, disabled_phases, enabled_rail_status, disabled_rail_status;
} panel_emission_report;
#endif

enum { MAX_WAIT = 400000 };
static const uint16_t settings[] = {0x040f, 0x0408, 0x0807, 0x0809};
static uint8_t saved[4];
static unsigned changed;
static bool buck_on, switch_on;

#ifdef FACECLAW_PHYSICAL_TRANSPORT
#if defined(PHYSICAL_PANEL_TIMING) || defined(PHYSICAL_PANEL_XTAL_DELAYS)
#include "panel-clock.inc"
#endif
#ifndef PHYSICAL_PANEL_XTAL_DELAYS
void panel_delay(unsigned ms)
{
    volatile uint32_t *counter = (volatile uint32_t *)0xe0001004u;
    REG(0xe000edfc) |= 1u << 24;
    REG(0xe0001000) |= 1u;
    uint32_t started = *counter;
    uint32_t cycles = ms * 250000u;
    for (uint32_t wait = 0; wait < cycles && *counter - started < cycles; ++wait) {}
}
#endif
#else
void panel_delay(unsigned ms)
{
    /* Poll core-clock SysTick. Even at 250 MHz this waits at least 1 ms. */
    REG(0xe000e010) = 0;
    REG(0xe000e014) = 249999u;
    REG(0xe000e018) = 0;
    REG(0xe000e010) = 5;
    while (ms--) {
        unsigned tries = MAX_WAIT;
        while (!(REG(0xe000e010) & (1u << 16)) && --tries) {}
        if (!tries) break;
    }
    REG(0xe000e010) = 0;
}
#endif

static bool command(unsigned command)
{
    IOM(0x208) = 0x7fffu;  /* Clear stale interrupt status. */
    IOM(0x120) = command;
    for (unsigned i = 0; i < MAX_WAIT; ++i) {
        unsigned status = IOM(0x204);
        if (status & 0x27cu) {
            panel_report.iom_status = status;
            return false;
        }
        if (status & 1u) return true;
    }
    panel_report.iom_status = IOM(0x204);
    return false;
}

static bool iom_read(uint16_t reg, uint8_t *out)
{
    IOM(0x10c) = (reg >> 8) | ((reg & 255u) << 8);
    if (!command(0x201) || !command(0x102)) return false;
    *out = IOM(0x108);
    return true;
}

static bool iom_write(uint16_t reg, uint8_t value)
{
    IOM(0x10c) = (reg >> 8) | ((reg & 255u) << 8) | ((uint32_t)value << 16);
    return command(0x301);
}

/* Open-drain GPIO fallback isolates the IOM7 setup from the wire and never
 * drives either line high. The stock mode uses GPIO22 and GPIO23. */
#define SCL (1u << 22)
#define SDA (1u << 23)
#define BUS_LEVEL REG(0x40010404u)
#define RELEASE REG(0x4001043cu)
#define PULL_LOW REG(0x40010458u)
static bool gpio_bus;

static void bit_delay(void)
{
    for (unsigned i = 500; i; --i) __asm volatile("nop");
}

static bool clock_high(void)
{
    RELEASE = SCL;
    for (unsigned i = 0; i < 5000; ++i) {
        if (BUS_LEVEL & SCL) { bit_delay(); return true; }
    }
    return false;
}

static bool wire_start(void)
{
    RELEASE = SDA;
    if (!clock_high() || !(BUS_LEVEL & SDA)) return false;
    PULL_LOW = SDA;
    bit_delay();
    PULL_LOW = SCL;
    return true;
}

static void wire_stop(void)
{
    PULL_LOW = SCL | SDA;
    bit_delay();
    (void)clock_high();
    RELEASE = SDA;
    bit_delay();
}

static bool wire_byte(uint8_t value)
{
    for (unsigned mask = 128; mask; mask >>= 1) {
        if (value & mask) RELEASE = SDA;
        else PULL_LOW = SDA;
        bit_delay();
        if (!clock_high()) return false;
        PULL_LOW = SCL;
    }
    RELEASE = SDA;
    bit_delay();
    if (!clock_high()) return false;
    bool ack = !(BUS_LEVEL & SDA);
    PULL_LOW = SCL;
    return ack;
}

static bool wire_address(uint16_t reg)
{
    panel_report.iom_status |= 1u << 24;
    if (!wire_start()) return false;
    panel_report.iom_status |= 1u << 25;
    if (!wire_byte(0xd6)) return false;
    panel_report.iom_status |= 1u << 26;
    return wire_byte(reg >> 8) && wire_byte(reg);
}

static bool pmic_read(uint16_t reg, uint8_t *out)
{
    if (!gpio_bus) return iom_read(reg, out);
    bool ok = wire_address(reg) && wire_start() && wire_byte(0xd7);
    uint8_t value = 0;
    for (unsigned i = 0; ok && i < 8; ++i) {
        RELEASE = SDA;
        bit_delay();
        ok = clock_high();
        value = (value << 1) | !!(BUS_LEVEL & SDA);
        PULL_LOW = SCL;
    }
    if (ok) {
        ok = clock_high(); /* NAK after the last byte. */
        PULL_LOW = SCL;
    }
    wire_stop();
    if (ok) *out = value;
    return ok;
}

static bool pmic_write(uint16_t reg, uint8_t value)
{
    if (!gpio_bus) return iom_write(reg, value);
    bool ok = wire_address(reg) && wire_byte(value);
    wire_stop();
    return ok;
}

static void feed_existing_watchdog(void)
{
    /* Same profile check and kick as the installed recovery bootloader. */
    IOM(0x10c) = 0x0507u;
    if (!command(0x281u) || !command(0x602u) || ((IOM(0x100) >> 16) & 255u) < 6u) return;
    uint32_t lo = IOM(0x108), hi = IOM(0x108);
    if ((lo & 0xff0000ffu) == 0x0au && (hi & 0xffffu) == 0x003cu) {
        (void)pmic_write(0x0704, 1);
    }
}

static bool power_on(void)
{
    uint8_t buck, ldsw;
    if (!pmic_read(0x0434, &buck) || !pmic_read(0x0804, &ldsw)) return false;
#if defined(FACECLAW_PANEL_POWER_COMPARE)
    /* Only cycle rails that this probe can restore to an inactive baseline. */
    if ((buck & 4u) || (ldsw & 12u)) return false;
#endif
    for (unsigned i = 0; i < 4; ++i) if (!pmic_read(settings[i], &saved[i])) return false;
    panel_report.pmic = (uint32_t)ldsw << 24 | (uint32_t)buck << 16 |
                        (uint32_t)saved[0] << 8 | saved[1];
    /* Require plausible values before using the stock mode-5 sequence. */
    if ((ldsw & ~31u) || (saved[0] & ~3u) ||
        saved[1] > 24u || saved[3] > 1u) return false;
    uint8_t value[] = {saved[0] | 1u, 1, (saved[2] & ~0x32u) | 0x30u, 0};
    if (((buck & 4u) && (value[0] != saved[0] || value[1] != saved[1])) ||
        ((ldsw & 12u) && ((ldsw & 8u) || value[2] != saved[2] || value[3] != saved[3]))) return false;
    for (unsigned i = 2; i < 4; ++i) {
        if (value[i] == saved[i]) continue;
        changed |= 1u << i;
        if (!pmic_write(settings[i], value[i])) return false;
    }
    switch_on = !(ldsw & 12u);
    if (switch_on && !pmic_write(0x0802, 1)) return false;
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    if (!panel_wait(3)) return false;
#else
    panel_delay(3);
#endif
    for (unsigned i = 0; i < 2; ++i) {
        if (value[i] == saved[i]) continue;
        changed |= 1u << i;
        if (!pmic_write(settings[i], value[i])) return false;
    }
    buck_on = !(buck & 4u);
    if (buck_on && !pmic_write(0x0400, 1)) return false;
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    if (!panel_wait(4)) return false;
#else
    panel_delay(4);
#endif
    if (!pmic_read(0x0434, &buck) || !pmic_read(0x0804, &ldsw)) return false;
    panel_report.unexpected = (uint32_t)buck << 8 | ldsw;
    return (buck & 4u) && (ldsw & 4u);
}

static void power_off(void)
{
    REG(0x40010460) = 1u << 4;
    RESET_CLEAR = 1u << 14;
    bool restored = true;
    if (buck_on && !pmic_write(0x0401, 1)) restored = false;
    if (switch_on && !pmic_write(0x0803, 1)) restored = false;
    for (unsigned i = 4; i--;) {
        uint8_t current;
        if ((changed & (1u << i)) && (!pmic_write(settings[i], saved[i]) ||
            !pmic_read(settings[i], &current) || current != saved[i])) restored = false;
    }
    panel_report.cleanup = restored ? 1 : 2;
}

static void panel_pins(void)
{
    PADKEY = 0x73;
#ifndef FACECLAW_PHYSICAL_TRANSPORT
    GPIO_PIN(22) = 0x4200;
    GPIO_PIN(23) = 0x4200;
#endif
    GPIO_PIN(142) = 0x183;
    GPIO_PIN(68) = 0x183;
    GPIO_PIN(199) = 0x0d81;
    GPIO_PIN(64) = GPIO_PIN(66) = GPIO_PIN(67) = GPIO_PIN(72) = 0x0c80;
    GPIO_PIN(65) = 0x1c80;
    PADKEY = 0;
    RESET_CLEAR = 1u << 14;
}
