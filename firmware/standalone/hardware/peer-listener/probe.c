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
#define BIAS_SAMPLES 8u
#define GPIO_READ0 REG(0x40010404u)
#define PEER_INPUT (1u << 2)

volatile const uint32_t peer_challenge __attribute__((used)) = 0;

struct PeerWord {
    uint32_t tick, value;
};

volatile struct {
    uint32_t challenge, stage, elapsed_ticks, received, errors;
    uint32_t pmic_reads, pmic_failures, docked_samples, undocked_samples;
    uint32_t first_undock_tick, first_redock_tick;
    uint32_t bias_mode, bias_failures, bias_cycles[2], bias_high[2][3];
    uint32_t pull_samples[2], pull_high[2], pull_words[2], pull_errors[2];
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

#if defined(PEER_PAD_BIAS) || defined(PEER_UART_PULL)

static void set_peer_pad(uint32_t config)
{
    PADKEY = 0x73;
    GPIO_PIN(2) = config;
    PADKEY = 0;
}

#endif

#ifdef PEER_PAD_BIAS
static bool wait_ticks(uint32_t ticks)
{
    const uint32_t initial = TIMER_COUNT;
    for (unsigned retry = 0; retry < MAX_WAIT; ++retry)
        if (TIMER_COUNT - initial >= ticks) return true;
    return false;
}

static void sample_peer_bias(bool docked)
{
    /* Function 3 = GPIO, INPEN = 1, RDZERO/OUTCFG/FORCEOUT = 0. */
    const uint32_t old = GPIO_PIN(2);
    const uint32_t mask = 0x0800e33fu;
    const uint32_t input = (old & ~mask) | 0x13u;
    const uint32_t pulls[] = {0u, 6u << 13, 1u << 13}; /* None, 50 kΩ up, 50 kΩ down. */
    const unsigned side = !docked;
    uint32_t high[3] = {0};

    for (unsigned mode = 0; mode < 3; ++mode) {
        const uint32_t config = input | pulls[mode];
        set_peer_pad(config);
        if ((GPIO_PIN(2) & mask) != (config & mask) || !wait_ticks(32)) goto failed;
        for (unsigned sample = 0; sample < BIAS_SAMPLES; ++sample) {
            if (!wait_ticks(4)) goto failed;
            high[mode] += !!(GPIO_READ0 & PEER_INPUT);
        }
    }
    for (unsigned mode = 0; mode < 3; ++mode) peer_report.bias_high[side][mode] += high[mode];
    ++peer_report.bias_cycles[side];
    set_peer_pad(old);
    return;
failed:
    set_peer_pad(old);
    ++peer_report.bias_failures;
}
#endif

void rev45_ram_test(void)
{
    peer_report.challenge = peer_challenge;
    peer_report.stage = 1;
#ifdef PEER_PAD_BIAS
    peer_report.bias_mode = 1;
    if (TIMER_CONFIG != 0x103u || !enable_power(IOM0_POWER)) return;
#else
#ifdef PEER_UART_PULL
    peer_report.bias_mode = 2;
#endif
    if (TIMER_CONFIG != 0x103u || !enable_power(UART0_POWER | IOM0_POWER)) return;
#endif

    PADKEY = 0x73;
#ifndef PEER_PAD_BIAS
#ifdef PEER_UART_PULL
    GPIO_PIN(2) = (GPIO_PIN(2) & ~0x0800e33fu) | 0x14u;
#else
    GPIO_PIN(2) = (GPIO_PIN(2) & ~0x31fu) | 0x14u;
#endif
#endif
    GPIO_PIN(22) = GPIO_PIN(23) = 0x4200u;
    PADKEY = 0;
    IOM(0x118) = 0x773b2201u;
    IOM(0x11c) = (IOM(0x11c) & ~1u) | 0x10u;
    IOM(0x200) = 0;
    IOM(0x2c0) = 0x3f270u;
    IOM(0x2c4) = 0x6bu;

#ifndef PEER_PAD_BIAS
    UART(0x30) = 0;
    UART(0x38) = 0;
    UART(4) = 0;
    UART(0x24) = 13;
    UART(0x28) = 1;
    UART(0x2c) = 0x70;
    UART(0x30) = 0x219; /* RX only. Leave the TX pad alone. */
#endif

    const uint32_t start = TIMER_COUNT;
    uint32_t last_sample = start - TICKS_PER_SECOND;
#ifdef PEER_UART_PULL
    const uint32_t no_pull = GPIO_PIN(2);
    uint32_t pull_second = UINT32_MAX;
    uint32_t last_raw_sample = start;
#endif
    peer_report.stage = 2;
    for (;;) {
        const uint32_t now = TIMER_COUNT;
        const uint32_t elapsed = now - start;
        if (peer_report.stage == 2) {
            peer_report.elapsed_ticks = elapsed;
#ifdef PEER_UART_PULL
            const uint32_t second = elapsed / TICKS_PER_SECOND;
            const unsigned pull_up = second & 1u;
            if (second != pull_second && elapsed < WINDOW_TICKS) {
                pull_second = second;
                const uint32_t config = no_pull | (pull_up ? (6u << 13) : 0);
                set_peer_pad(config);
                if (GPIO_PIN(2) != config) ++peer_report.bias_failures;
            }
            /* Ignore the first two milliseconds of each epoch, including
               a possible break that the bias change itself produced. */
            const bool settled = elapsed % TICKS_PER_SECOND >= 66u;
            if (!settled) {
                if (!(UART(0x18) & RX_EMPTY)) (void)UART(0);
                UART(4) = 0;
            } else if (now - last_raw_sample >= TICKS_PER_SECOND / 500u) {
                last_raw_sample = now;
                ++peer_report.pull_samples[pull_up];
                peer_report.pull_high[pull_up] += !!(GPIO_READ0 & PEER_INPUT);
            }
#endif
            if (elapsed >= WINDOW_TICKS) peer_report.stage = 3;
#ifndef PEER_PAD_BIAS
#ifdef PEER_UART_PULL
            else if (settled && !(UART(0x18) & RX_EMPTY)) {
#else
            else if (!(UART(0x18) & RX_EMPTY)) {
#endif
                const uint32_t value = UART(0);
#ifdef PEER_UART_PULL
                ++peer_report.pull_words[pull_up];
                if (value > 255u) ++peer_report.pull_errors[pull_up];
#endif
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
#endif
        }
        if (now - last_sample >= TICKS_PER_SECOND / 4u) {
            last_sample = now;
            feed_existing_watchdog();
            if (peer_report.stage != 2) continue;
            uint8_t vbus;
            if (!iom_read(0x0207u, &vbus)) ++peer_report.pmic_failures;
            else {
                ++peer_report.pmic_reads;
#ifdef PEER_PAD_BIAS
                sample_peer_bias(vbus & 1u);
#endif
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
