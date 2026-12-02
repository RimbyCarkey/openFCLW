/* Bounded mono capture through the Apollo510 PDM0 FIFO. */
#include <stdint.h>

#define REG(address) (*(volatile uint32_t *)(address))
#define PAD(pin) REG(0x40010000u + 4u * (pin))
#define PAD_KEY REG(0x40010400u)
#define TIMER_CONFIG REG(0x40008800u)
#define TIMER_COUNTER REG(0x40008804u)
#define AUDIO_ENABLE REG(0x4002100cu)
#define AUDIO_STATUS REG(0x40021010u)
#define PLL_MUX REG(0x400204e8u)
#if defined(FACECLAW_PDM_SENSOR_RAIL) || defined(FACECLAW_PDM_MIC_POWER)
#define GPIO_OUTPUT_4 REG(0x40010434u)
#define GPIO_SET_4 REG(0x4001044cu)
#define GPIO_CLEAR_4 REG(0x40010464u)
#ifdef FACECLAW_PDM_MIC_POWER
#define POWER_PIN 143u /* PDM supply enable in the G2 PDM driver. */
#else
#define POWER_PIN 134u /* Shared sensor supply comparison. */
#endif
#define POWER_MASK (1u << (POWER_PIN - 128u))
#endif
#define PDM_CTRL REG(0x40201000u)
#define PDM_CORE0 REG(0x40201004u)
#define PDM_CORE1 REG(0x40201008u)
#define PDM_FIFO_COUNT REG(0x40201010u)
#define PDM_FIFO_READ REG(0x40201014u)
#define PDM_FIFO_FLUSH REG(0x40201018u)
#define PDM_INT_STATUS REG(0x40201104u)
#define PDM_INT_CLEAR REG(0x40201108u)

enum {
    STARTED = 0x50444d31, COMPLETE = 0x50444d32,
    WINDOWS = 32, WINDOW_TICKS = 8192, STALLED_LIMIT = 50000,
    PDM_POWER = 4, PDM_RESET_RELEASE = 0x10, PDM_HFRC = 4,
    PDM_CLOCK_ENABLE = 1, PDM_ENABLE = 0x40,
};

struct Tone {
    int32_t last, previous;
};

struct Window {
    uint32_t samples;
    int32_t minimum, maximum;
    struct Tone tones[2];
};

volatile struct {
    uint32_t marker, timer_config, windows, error, fifo_status, board;
    struct Window window[WINDOWS];
} pdm_report;

_Static_assert(sizeof(pdm_report) == 920, "Unexpected PDM readback layout");

static void measure(struct Tone *tone, int32_t sample, int32_t coefficient)
{
    int32_t next = sample + (int32_t)(((int64_t)coefficient * tone->last) >> 14)
        - tone->previous;
    tone->previous = tone->last;
    tone->last = next;
}

void rev45_ram_test(void)
{
    __asm volatile("cpsid i" ::: "memory");
    pdm_report.marker = STARTED;
    pdm_report.timer_config = TIMER_CONFIG;
    pdm_report.error = 1;
    pdm_report.board = REG(0x2007763c);

    const uint32_t original_power = AUDIO_ENABLE;
    AUDIO_ENABLE = original_power | PDM_POWER;
    pdm_report.error = 2;
    unsigned timeout = STALLED_LIMIT;
    while (!(AUDIO_STATUS & PDM_POWER) && --timeout) {}
    if (!timeout) {
        AUDIO_ENABLE = original_power;
        return;
    }

    const uint32_t original_mux = PLL_MUX;
    const uint32_t original_clock_pad = PAD(50), original_data_pad = PAD(51);
#if defined(FACECLAW_PDM_SENSOR_RAIL) || defined(FACECLAW_PDM_MIC_POWER)
    const uint32_t original_rail_pad = PAD(POWER_PIN);
    const uint32_t original_rail_level = GPIO_OUTPUT_4 & POWER_MASK;
#endif
    PDM_CTRL = 0;
    PLL_MUX = (original_mux & ~3u) | 2u;
    PAD_KEY = 0x73;
    PAD(50) = 0x100; /* PDM0 clock, push-pull. */
    PAD(51) = 0x10; /* PDM0 data, input enabled. */
#if defined(FACECLAW_PDM_SENSOR_RAIL) || defined(FACECLAW_PDM_MIC_POWER)
    GPIO_SET_4 = POWER_MASK;
    PAD(POWER_PIN) = 0x183u;
#endif
    PAD_KEY = 0;
    /* HFRC 24 MHz / 2 / 8 = 1.5 MHz. Sinc ratio 96 targets 15,625 Hz. */
    PDM_CORE0 = (8u << 26) | (8u << 21) | (48u << 14) | (7u << 10) | (3u << 5);
#ifdef FACECLAW_PDM_RIGHT_LANE
    PDM_CORE1 = (1u << 2) | 2u;
#else
    PDM_CORE1 = (1u << 2) | 1u;
#endif
    PDM_CTRL = PDM_HFRC | PDM_RESET_RELEASE;
    PDM_FIFO_FLUSH = 1;
    PDM_INT_CLEAR = 0x1f;
    PDM_CTRL = PDM_HFRC | PDM_RESET_RELEASE | PDM_CLOCK_ENABLE | PDM_ENABLE;

    pdm_report.error = 3;
    TIMER_CONFIG = 3; /* 32.768 kHz crystal, without compare channels. */
    uint32_t start = TIMER_COUNTER;
    for (unsigned index = 0; index < WINDOWS; ++index) {
        struct Window window = {0};
        uint32_t previous = start;
        timeout = STALLED_LIMIT;
        while (1) {
            uint32_t now = TIMER_COUNTER;
            if (now - start >= WINDOW_TICKS) break;
            if (now != previous) timeout = STALLED_LIMIT;
            else if (!--timeout) break;
            previous = now;
            if (!(PDM_FIFO_COUNT & 0x3fu)) continue;
            uint16_t value = (uint16_t)(PDM_FIFO_READ >> 8);
            int32_t sample = (int16_t)value;
            if (sample < window.minimum) window.minimum = sample;
            if (sample > window.maximum) window.maximum = sample;
            measure(&window.tones[0], sample, 30154); /* 1 kHz */
            measure(&window.tones[1], sample, 24984); /* 1.75 kHz */
            ++window.samples;
        }
        if (!timeout) break;
        volatile struct Window *result = &pdm_report.window[index];
        result->samples = window.samples;
        result->minimum = window.minimum;
        result->maximum = window.maximum;
        for (unsigned tone = 0; tone < 2; ++tone) {
            result->tones[tone].last = window.tones[tone].last;
            result->tones[tone].previous = window.tones[tone].previous;
        }
        ++pdm_report.windows;
        start += WINDOW_TICKS;
    }

    TIMER_CONFIG = pdm_report.timer_config;
    pdm_report.fifo_status = PDM_INT_STATUS;
    PDM_CTRL = 0;
    PAD_KEY = 0x73;
    PAD(50) = original_clock_pad;
    PAD(51) = original_data_pad;
#if defined(FACECLAW_PDM_SENSOR_RAIL) || defined(FACECLAW_PDM_MIC_POWER)
    PAD(POWER_PIN) = original_rail_pad;
    if (!original_rail_level) GPIO_CLEAR_4 = POWER_MASK;
#endif
    PAD_KEY = 0;
    PLL_MUX = original_mux;
    AUDIO_ENABLE = original_power;
    if (pdm_report.windows != WINDOWS) return;
    pdm_report.error = 0;
    __asm volatile("dsb" ::: "memory");
    pdm_report.marker = COMPLETE;
}
