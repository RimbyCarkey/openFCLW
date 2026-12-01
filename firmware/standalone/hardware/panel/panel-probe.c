/* Dedicated, reversible board-mode-5 right-lens test. */
#include "panel.h"
#include "rev45-scene.h"

#include "panel-power.inc"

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
    panel_pins();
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
