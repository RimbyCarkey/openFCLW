/* Host model for the production capture loop. Register timing is synthetic. */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

static volatile uint32_t *model_register(uintptr_t address);
static void model_barrier(void);
#define GX8002_REG(address) (*model_register(address))
#define GX8002_DSB() model_barrier()
#define GX8002_SYNC() model_barrier()
#include "../hardware/stereo/gx8002-live.c"

static volatile uint32_t i2s_regs[0x30c / 4], timer, unused;
static volatile uint32_t clean_line, invalidate_line;
static unsigned active, completions, encoded_frames, expected_group;
static bool complete_during_encode;
static uint32_t saved[DMA_WORDS];

static volatile uint32_t *model_register(uintptr_t address)
{
    if (address >= 0x40208000u && address <= 0x40208308u)
        return &i2s_regs[(address - 0x40208000u) / 4];
    if (address == 0x40008804u) return &timer;
    if (address == 0xe000ef70u) return &clean_line;
    if (address == 0xe000ef5cu) return &invalidate_line;
    return &unused;
}

static void model_barrier(void)
{
    if (I2S(0x308)) {
        I2S(0x304) &= ~I2S(0x308);
        I2S(0x308) = 0;
    }
}

static void start_next(void)
{
    assert(I2S(0x21c) == 1 && I2S(0x220) == DMA_WORDS);
    active = I2S(0x224) == (uint32_t)(uintptr_t)dma[0] ? 0 : 1;
    assert(I2S(0x224) == (uint32_t)(uintptr_t)dma[active]);
    I2S(0x21c) = 0;
}

static int16_t expected_sample(unsigned group, unsigned index)
{
    return (int16_t)((int)(group * 1000 + index) - 2500);
}

static void model_complete(void)
{
    assert(active < 2);
    ++completions;
    for (unsigned i = 0; i < DMA_WORDS; ++i) {
        const int16_t expected = expected_sample(completions, i);
        dma[active][i] = ((uint32_t)(uint16_t)(expected + 2) << 16) | (uint16_t)(expected - 2);
    }
    I2S(0x304) |= DMA_COMPLETE;
    active = 2;
    if (I2S(0x21c)) start_next();
}

lc3_encoder_t lc3_setup_encoder(int dt, int sr, int sr_pcm, void *mem)
{
    assert(dt == 10000 && sr == 16000 && sr_pcm == 16000);
    return mem;
}

int lc3_encode(lc3_encoder_t enc, enum lc3_pcm_format fmt, const void *samples,
               int stride, int bytes, void *output)
{
    assert(enc && fmt == LC3_PCM_FORMAT_S16 && stride == 1 && bytes == FRAME_BYTES);
    const unsigned frame = encoded_frames % (DMA_WORDS / FRAME_WORDS);
    if (complete_during_encode && frame == 0) {
        assert(active == 1 && I2S(0x21c) == 0);
        for (unsigned i = 0; i < DMA_WORDS; ++i) saved[i] = dma[0][i];
        model_complete();
        assert(active == 2 && I2S(0x21c) == 0);
        for (unsigned i = 0; i < DMA_WORDS; ++i) assert(saved[i] == dma[0][i]);
    }
    const int16_t *values = samples;
    for (unsigned i = 0; i < FRAME_WORDS; ++i)
        assert(values[i] == expected_sample(expected_group, frame * FRAME_WORDS + i));
    memset(output, (int)expected_group, (size_t)bytes);
    ++encoded_frames;
    return 0;
}

static void setup(uint8_t *output)
{
    memset((void *)i2s_regs, 0, sizeof(i2s_regs));
    memset(&mic, 0, sizeof(mic));
    memset((void *)physical_live_mic_report, 0, sizeof(physical_live_mic_report));
    completions = encoded_frames = timer = 0;
    complete_during_encode = false;
    assert(start_dma(0));
    start_next();
    assert(active == 0);
    assert(!capture(++timer, output));
    assert(I2S(0x21c) == 1 && I2S(0x224) == (uint32_t)(uintptr_t)dma[1]);
}

int main(void)
{
    uint8_t output[MIC_LC3_BYTES];
    setup(output);
    model_complete();
    expected_group = 1;
    complete_during_encode = true;
    assert(capture(++timer, output));
    assert(I2S(0x304) & DMA_COMPLETE);
    assert(invalidate_line == (uint32_t)(uintptr_t)&dma[0][DMA_WORDS - 8]);
    assert(clean_line == (uint32_t)(uintptr_t)&dma[0][DMA_WORDS - 8]);
    assert(I2S(0x21c) && I2S(0x224) == (uint32_t)(uintptr_t)dma[0]);
    complete_during_encode = false;
    expected_group = 2;
    start_next();
    assert(capture(++timer, output));
    assert(completions == 2 && encoded_frames == 10 && physical_live_mic_report[3] == 2);
    assert(invalidate_line == (uint32_t)(uintptr_t)&dma[1][DMA_WORDS - 8]);
    assert(physical_live_mic_report[4] == 0 && physical_live_mic_report[5] == 0);
    puts("DMA overlap: two completions, two blocks, 1600 exact PCM samples");

    setup(output);
    model_complete();
    model_complete();
    expected_group = 1;
    assert(capture(++timer, output));
    start_next();
    assert(!capture(++timer, output));
    assert(completions == 2 && encoded_frames == 5 && physical_live_mic_report[3] == 1);
    assert(dma[1][0] != DMA_SENTINEL);
    puts("DMA coalescing model: one pending bit services one of two completed blocks");
    return 0;
}
