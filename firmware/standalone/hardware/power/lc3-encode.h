#ifndef FACECLAW_BENCH_LC3_ENCODE_H
#define FACECLAW_BENCH_LC3_ENCODE_H

#include <stdint.h>

enum { LC3_BENCH_FRAME_SAMPLES = 160, LC3_BENCH_FRAME_BYTES = 40, LC3_BENCH_FRAMES = 5 };

struct Lc3BenchResult {
    uint32_t frame_ticks[LC3_BENCH_FRAMES];
    uint8_t encoded[LC3_BENCH_FRAMES][LC3_BENCH_FRAME_BYTES];
};
unsigned lc3_bench_encode(const int16_t *samples, unsigned stride, volatile struct Lc3BenchResult *result);

#endif
