/* Right-temple UART0 recorder. Its log stays in SRAM across the case reset. */
#include <stdbool.h>
#include <stdint.h>

#define FACECLAW_PANEL_FULL_BORDER
#include "../panel/panel-power.inc"

#define UART(offset) REG(0x40039000u + (offset))
#define UART0_POWER (1u << 9)
#define IOM0_POWER (1u << 8)
#define RX_EMPTY (1u << 4)
#define TIMER_CONFIG REG(0x40008800u)
#define TIMER_COUNT REG(0x40008804u)
#define TICKS_PER_SECOND 32768u
#define WINDOW_SECONDS 180u
#define WINDOW_TICKS (WINDOW_SECONDS * TICKS_PER_SECOND)
#define WORD_CAPACITY 128u

volatile const uint32_t peer_challenge __attribute__((used)) = 0;

struct PeerWord {
    uint32_t tick, value;
};

volatile struct {
    uint32_t challenge, stage, elapsed_ticks, received, errors;
    uint32_t pmic_reads, pmic_failures, docked_samples, undocked_samples;
    uint32_t first_undock_tick, first_redock_tick;
    struct PeerWord words[WORD_CAPACITY];
    /* Low 16 bits count RX words. Upper bytes count docked and undocked samples. */
    uint32_t timeline[WINDOW_SECONDS];
} peer_report;

static bool enable_power(uint32_t modules)
{
    POWER |= modules;
    for (unsigned retry = 0; retry < MAX_WAIT; ++retry)
        if ((PWR_STATUS & modules) == modules) return true;
    return false;
}

void rev45_ram_test(void)
{
    peer_report.challenge = peer_challenge;
    peer_report.stage = 1;
    if (TIMER_CONFIG != 0x103u || !enable_power(UART0_POWER | IOM0_POWER)) return;

    PADKEY = 0x73;
    GPIO_PIN(2) = (GPIO_PIN(2) & ~0x31fu) | 0x14u;
    GPIO_PIN(22) = GPIO_PIN(23) = 0x4200u;
    PADKEY = 0;
    IOM(0x118) = 0x773b2201u;
    IOM(0x11c) = (IOM(0x11c) & ~1u) | 0x10u;
    IOM(0x200) = 0;
    IOM(0x2c0) = 0x3f270u;
    IOM(0x2c4) = 0x6bu;

    UART(0x30) = 0;
    UART(0x38) = 0;
    UART(4) = 0;
    UART(0x24) = 13;
    UART(0x28) = 1;
    UART(0x2c) = 0x70;
    UART(0x30) = 0x219; /* RX only. Leave the TX pad alone. */

    const uint32_t start = TIMER_COUNT;
    uint32_t last_sample = start - TICKS_PER_SECOND;
    peer_report.stage = 2;
    for (;;) {
        const uint32_t now = TIMER_COUNT;
        const uint32_t elapsed = now - start;
        if (peer_report.stage == 2) {
            peer_report.elapsed_ticks = elapsed;
            if (elapsed >= WINDOW_TICKS) peer_report.stage = 3;
            else if (!(UART(0x18) & RX_EMPTY)) {
                const uint32_t value = UART(0);
                const uint32_t index = peer_report.received++ % WORD_CAPACITY;
                peer_report.words[index].tick = elapsed;
                peer_report.words[index].value = value;
                volatile uint32_t *bucket = &peer_report.timeline[elapsed / TICKS_PER_SECOND];
                if ((*bucket & 0xffffu) != 0xffffu) ++*bucket;
                if (value > 255u) {
                    ++peer_report.errors;
                    UART(4) = 0;
                }
            }
        }
        if (now - last_sample >= TICKS_PER_SECOND / 4u) {
            last_sample = now;
            feed_existing_watchdog();
            if (peer_report.stage != 2) continue;
            uint8_t vbus;
            if (!iom_read(0x0207u, &vbus)) ++peer_report.pmic_failures;
            else {
                ++peer_report.pmic_reads;
                if (vbus & 1u) {
                    ++peer_report.docked_samples;
                    peer_report.timeline[elapsed / TICKS_PER_SECOND] += 1u << 16;
                    if (peer_report.undocked_samples && !peer_report.first_redock_tick)
                        peer_report.first_redock_tick = elapsed;
                } else {
                    if (!peer_report.undocked_samples)
                        peer_report.first_undock_tick = elapsed;
                    ++peer_report.undocked_samples;
                    peer_report.timeline[elapsed / TICKS_PER_SECOND] += 1u << 24;
                }
            }
        }
    }
}
