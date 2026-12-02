/* Encode a bounded synthetic tone on the Apollo510 using the stock frame size. */
#include <lc3.h>
#include "lc3-encode.h"

#define REG(address) (*(volatile uint32_t *)(address))
#define TIMER_COUNTER REG(0x40008804u)
#define TIMER_CONFIG REG(0x40008800u)
#define COPROCESSOR_ACCESS REG(0xe000ed88u)

static lc3_encoder_mem_16k_t encoder_memory __attribute__((section(".staging")));

unsigned lc3_bench_encode(const int16_t *samples, unsigned stride, volatile struct Lc3BenchResult *result)
{
    const uint32_t original_access = COPROCESSOR_ACCESS;
    COPROCESSOR_ACCESS = original_access | (0xfu << 20);
    __asm volatile("dsb\n\tisb" ::: "memory");
#ifdef FACECLAW_CODEC_LC3_CONTINUOUS
    static lc3_encoder_t encoder;
    if (!encoder) encoder = lc3_setup_encoder(10000, 16000, 16000, &encoder_memory);
#else
    lc3_encoder_t encoder = lc3_setup_encoder(10000, 16000, 16000, &encoder_memory);
#endif
    unsigned frames = 0;
    while (encoder && frames < LC3_BENCH_FRAMES) {
        uint8_t encoded[LC3_BENCH_FRAME_BYTES];
        uint32_t start = TIMER_COUNTER;
        if (lc3_encode(encoder, LC3_PCM_FORMAT_S16, samples, 1, LC3_BENCH_FRAME_BYTES, encoded))
            break;
        result->frame_ticks[frames] = TIMER_COUNTER - start;
        for (unsigned i = 0; i < LC3_BENCH_FRAME_BYTES; ++i) result->encoded[frames][i] = encoded[i];
        samples += stride;
        ++frames;
    }
    COPROCESSOR_ACCESS = original_access;
    __asm volatile("dsb\n\tisb" ::: "memory");
    return frames;
}

#ifndef FACECLAW_CODEC_I2S_LC3
volatile struct {
    uint32_t marker, timer_config, frames, error;
    struct Lc3BenchResult result;
} lc3_report;
_Static_assert(sizeof(lc3_report) == 236, "Unexpected LC3 report size");

static int16_t pcm[LC3_BENCH_FRAME_SAMPLES] __attribute__((section(".staging")));

void rev45_ram_test(void)
{
    static const int16_t period[] = {
        0, 2296, 4243, 5543, 6000, 5543, 4243, 2296,
        0, -2296, -4243, -5543, -6000, -5543, -4243, -2296,
    };
    __asm volatile("cpsid i" ::: "memory");
    lc3_report.marker = 0x4c433331u;
    lc3_report.timer_config = TIMER_CONFIG;
    lc3_report.error = 1;
    if ((lc3_report.timer_config & 0xfu) != 3) return;
    for (unsigned i = 0; i < LC3_BENCH_FRAME_SAMPLES; ++i) pcm[i] = period[i % 16];
    lc3_report.frames = lc3_bench_encode(pcm, 0, &lc3_report.result);
    lc3_report.error = lc3_report.frames == LC3_BENCH_FRAMES ? 0 : 2;
    __asm volatile("dsb" ::: "memory");
    lc3_report.marker = 0x4c433332u;
}
#endif
