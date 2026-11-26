/* Dedicated, reversible board-mode-5 right-lens test. */
#include "panel.h"
#include "rev45-scene.h"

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

static uint8_t canvas[WIDTH * HEIGHT] __attribute__((section(".display"), aligned(16)));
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
    panel_delay(3);
    for (unsigned i = 0; i < 2; ++i) {
        if (value[i] == saved[i]) continue;
        changed |= 1u << i;
        if (!pmic_write(settings[i], value[i])) return false;
    }
    buck_on = !(buck & 4u);
    if (buck_on && !pmic_write(0x0400, 1)) return false;
    panel_delay(4);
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

static void pins(void)
{
    PADKEY = 0x73;
    GPIO_PIN(22) = 0x4200;
    GPIO_PIN(23) = 0x4200;
    GPIO_PIN(142) = 0x183;
    GPIO_PIN(68) = 0x183;
    GPIO_PIN(199) = 0x0d81;
    GPIO_PIN(64) = GPIO_PIN(66) = GPIO_PIN(67) = GPIO_PIN(72) = 0x0c80;
    GPIO_PIN(65) = 0x1c80;
    PADKEY = 0;
    RESET_CLEAR = 1u << 14;
}

#if !defined(FACECLAW_PANEL_FULL_BORDER)
static void pattern(bool border)
{
#if defined(FACECLAW_PANEL_EDGE_PROBE)
    /* Repeat the earlier black frame and the matching 4 px inset border. */
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH; ++x) {
            bool inside = x >= 24 && x < WIDTH - 24 && y >= 24 && y < HEIGHT - 24;
            bool interior = x >= 28 && x < WIDTH - 28 && y >= 28 && y < HEIGHT - 28;
            canvas[y * WIDTH + x] = border && inside && !interior ? 255 : 0;
        }
    }
#else
    /* Same 528 x 128 border at two known heights. */
    unsigned top = border ? 112u : 40u;
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH; ++x) {
            bool in_box = x >= 24 && x < WIDTH - 24 && y >= top && y < top + 128u;
            bool in_center = x >= 28 && x < WIDTH - 28 && y >= top + 4u && y < top + 124u;
            canvas[y * WIDTH + x] = in_box && !in_center ? 255 : 0;
        }
    }
#endif
}
#endif

static bool show(bool border)
{
#if defined(FACECLAW_PANEL_FULL_BORDER)
    panel_full_border_enabled = border;
    if (!panel_present_gain(0, 272)) return false;
#else
    pattern(border);
#if defined(FACECLAW_PANEL_ROW_MARKERS)
    panel_markers_enabled = border;
#endif
    if (!panel_present_gain(canvas, 272)) return false;
#endif
    ++panel_report.frames;
    if (border) panel_lower_signature = panel_payload_signature;
    else panel_upper_signature = panel_payload_signature;
    return true;
}

static inline bool start_display(void)
{
    if (!power_on()) return false;
    panel_report.stage = 3;
    panel_delay(3);
    RESET_SET = 1u << 14;
    panel_delay(15);
    REG(0x40010444) = 1u << 4;
    panel_configure(0); /* Standalone JBD4010 device profile for board mode 5. */
    return panel_start();
}

#if defined(FACECLAW_PANEL_EMISSION_COMPARE)
static bool check_powered_rails(volatile uint32_t *status)
{
    uint8_t buck, ldsw;
    if (!pmic_read(0x0434, &buck) || !pmic_read(0x0804, &ldsw)) return false;
    *status = (uint32_t)buck << 8 | ldsw;
    return (buck & 4u) && (ldsw & 12u) == 4u;
}

static void emission_comparison(void)
{
    for (unsigned cycle = 0; cycle < 24; ++cycle) {
        if (!panel_set_emission(true) || !show(true)) return;
        panel_report.stage = 4;
        if (!gpio_bus) feed_existing_watchdog();
        panel_delay(1000);
        if (!show(false) || !check_powered_rails(&panel_emission_report.enabled_rail_status)) return;
        ++panel_emission_report.powered_black_frames;
        panel_report.stage = 5;
        for (unsigned interval = 0; interval < 2; ++interval) {
            if (!gpio_bus) feed_existing_watchdog();
            panel_delay(3000);
        }

        if (!panel_set_emission(false) ||
            !check_powered_rails(&panel_emission_report.disabled_rail_status)) return;
        panel_report.stage = 6;
        for (unsigned interval = 0; interval < 2; ++interval) {
            if (!gpio_bus) feed_existing_watchdog();
            panel_delay(3000);
        }
        if (!check_powered_rails(&panel_emission_report.disabled_rail_status)) return;
        ++panel_emission_report.disabled_phases;
    }
}
#endif

void rev45_ram_test(void)
{
    __asm volatile("cpsid i" ::: "memory");
#if defined(FACECLAW_PANEL_STARTUP_BLACK)
    panel_report.magic = 0x52504e4e;
#elif defined(FACECLAW_PANEL_EMISSION_COMPARE)
    panel_report.magic = 0x52504e4d;
#elif defined(FACECLAW_PANEL_POWER_COMPARE)
    panel_report.magic = 0x52504e4c;
#elif defined(FACECLAW_PANEL_FULL_BORDER)
    panel_report.magic = 0x52504e4b;
#elif defined(FACECLAW_PANEL_OUTERMOST_MARKERS)
    panel_report.magic = 0x52504e4a;
#elif defined(FACECLAW_PANEL_ROW_MARKERS)
    panel_report.magic = 0x52504e49;
#elif defined(FACECLAW_PANEL_EDGE_PROBE)
    panel_report.magic = 0x52504e48;
#else
    panel_report.magic = 0x52504e47;
#endif
    panel_report.stage = 1;
    panel_report.board = REG(0x2007763c);
    if ((panel_report.board & 0xffffu) != 0x0501u) return;
    pins();
    POWER |= 1u << 8;
    unsigned wait = MAX_WAIT;
    while (!(PWR_STATUS & (1u << 8)) && --wait) {}
    if (!wait) return;
    panel_report.stage = 2;
    IOM(0x118) = 0x773b2201u; /* 48 MHz divided to 400 kHz. */
    IOM(0x11c) = (IOM(0x11c) & ~1u) | 0x10;
    IOM(0x200) = 0;
    IOM(0x2c0) = 0x3f270;
    IOM(0x2c4) = 0x6b;
    uint8_t status;
    if (!iom_read(0x0434, &status)) {
        IOM(0x11c) &= ~0x10u;
        RELEASE = SCL | SDA;
        PADKEY = 0x73;
        GPIO_PIN(22) = GPIO_PIN(23) = 0x4213;
        PADKEY = 0;
        gpio_bus = true;
        bit_delay();
        panel_report.iom_status |= (BUS_LEVEL >> 22 & 3u) << 16;
    }

#if defined(FACECLAW_PANEL_POWER_COMPARE)
    for (unsigned cycle = 0; cycle < 24; ++cycle) {
        changed = 0;
        buck_on = false;
        switch_on = false;
        panel_report.stage = 3;
        if (!start_display() || !show(true)) {
            power_off();
            return;
        }
        panel_report.stage = 4;
        if (!gpio_bus) feed_existing_watchdog();
        panel_delay(1000);
        if (!show(false)) {
            power_off();
            return;
        }
        ++panel_power_report.powered_black_frames;
        panel_report.stage = 5;
        for (unsigned interval = 0; interval < 2; ++interval) {
            if (!gpio_bus) feed_existing_watchdog();
            panel_delay(3000);
        }

        power_off();
        panel_delay(30);
        uint8_t buck, ldsw;
        if (panel_report.cleanup != 1 || !pmic_read(0x0434, &buck) ||
            !pmic_read(0x0804, &ldsw)) return;
        panel_power_report.rails_off_status = (uint32_t)buck << 8 | ldsw;
        if ((buck & 4u) || (ldsw & 12u)) return;
        ++panel_power_report.rails_off_checks;
        panel_report.stage = 6;
        for (unsigned interval = 0; interval < 2; ++interval) {
            if (!gpio_bus) feed_existing_watchdog();
            panel_delay(3000);
        }
    }
#else
    if (!start_display()) {
        power_off();
        return;
    }
#if defined(FACECLAW_PANEL_EMISSION_COMPARE)
    emission_comparison();
#else
    panel_report.stage = 4;
    /* Alternate steadily for the viewing window. Keep the existing PMIC watchdog fed. */
    for (unsigned cycle = 0; cycle < 24; ++cycle) {
        if (!show(false)) break;
        panel_report.stage = 5;
        if (!gpio_bus) feed_existing_watchdog();
        panel_delay(4000);
        if (!show(true)) break;
        panel_report.stage = 6;
        if (!gpio_bus) feed_existing_watchdog();
        panel_delay(4000);
        if (!gpio_bus) feed_existing_watchdog();
        panel_delay(4000);
    }
    (void)show(false);
#endif
    power_off();
#endif
}
