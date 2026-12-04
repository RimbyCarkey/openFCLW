/* Host-only probe for the pinned NationalChip GRUS simulator ABI. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kws_conv_commands.h"

int parse_conv2d_cmd(const void *, void *);
int parse_ds_conv2d_cmd(const void *, void *);
int dec_conv2d(const void *, void *);
int dec_depthwise_conv2d(const void *, void *);
int parse_mc_matmul_cmd(const void *, void *);
int parse_mc_conv2d_cmd(const void *, void *);

int calc_mc_conv2d(void *, const void *);

static void run_depthwise(const uint32_t *micro)
{
    static uint16_t scratch[131072], weights[131072];
    uint64_t state[128] = {0};
    /* The pinned simulator stores relative-address slot bases at byte 40. */
    state[5] = (uintptr_t)scratch;
    state[5 + 1] = (uintptr_t)scratch;
    state[5 + 6] = (uintptr_t)weights;
    assert((micro[0] >> 28) == 1);
    assert((micro[1] >> 28) == 6);
    assert((micro[2] >> 28) == 1);
    const size_t destination = (micro[2] & 0x0fffffff) / 2;
    const float taps = (float)(micro[10] * micro[11]);
    /* The low bytes match. A reader using only those bytes sees no change. */
    for (unsigned gain = 1; gain <= 2; ++gain) {
        for (size_t i = 0; i < sizeof(scratch) / sizeof(*scratch); ++i) {
            scratch[i] = 0x3c00;
            weights[i] = gain == 1 ? 0x3c00 : 0x4000;
        }
        assert(calc_mc_conv2d(state, micro) == 0);
        _Float16 expected = (_Float16)(taps * gain);
        uint16_t bits;
        memcpy(&bits, &expected, sizeof(bits));
        assert(scratch[destination] == bits);
    }
}

static void inspect(uint8_t *command, int depthwise, unsigned index, const char *label)
{
    struct { uint8_t padding[32]; uint8_t *body; } context = {.body = command + 4};
    uint32_t parsed[32] = {0}, micro[32] = {0};
    assert((depthwise ? parse_ds_conv2d_cmd : parse_conv2d_cmd)(&context, parsed) == 0);
    /* Same tile-count fields as the vendor command dispatcher. */
    const size_t tiles = depthwise
        ? parsed[4] * parsed[5] * parsed[27] * parsed[20] * parsed[19]
        : parsed[7] * parsed[8] * parsed[13] * parsed[25] * parsed[26] * parsed[17] * parsed[18];
    assert(tiles > 0 && tiles < 100000);
    uint8_t *expanded = malloc((tiles + 1) * 48);
    assert(expanded);
    memset(expanded, 0xee, (tiles + 1) * 48);
    assert((depthwise ? dec_depthwise_conv2d : dec_conv2d)(parsed, expanded) == 0);
    assert(expanded[tiles * 48] == 0xee);
    unsigned decode = 0, bitmap = 0, accum = 0;
    for (size_t tile = 0; tile < tiles; ++tile) {
        assert(expanded[tile * 48] != 0xee);
        context.body = expanded + tile * 48 + 4;
        assert((depthwise ? parse_mc_conv2d_cmd : parse_mc_matmul_cmd)(&context, micro) == 0);
        if (!depthwise) {
            decode += micro[15] != 0;
            bitmap += micro[16] != 0;
        } else {
            accum += micro[12] != 0;
            run_depthwise(micro);
        }
    }
    if (depthwise) {
        assert(accum == 0);
        printf("Depthwise %u: %zu tiles, two exact FP16 weight controls per tile\n", index, tiles);
    } else {
        printf("Convolution %u (%s): %zu tiles, %u byte-weight selections, %u bitmap loads\n",
               index, label, tiles, decode, bitmap);
        assert(!strcmp(label, "stock") ? decode == tiles && bitmap > 0 : decode == 0 && bitmap == 0);
    }
    free(expanded);
}

int main(void)
{
    for (unsigned i = 0; i < G2_KWS_CONV_COMMAND_COUNT; ++i) {
        unsigned index;
        uint8_t command[G2_KWS_CONV_COMMAND_BYTES];
        assert(g2_kws_emit_conv(i, command, sizeof(command), &index) == 0);
        inspect(command, 0, index, "stock");
        command[59] ^= 0x80;
        inspect(command, 0, index, "bit cleared");
    }
    for (unsigned i = 0; i < G2_KWS_DEPTHWISE_COMMAND_COUNT; ++i) {
        unsigned index;
        uint8_t command[G2_KWS_DEPTHWISE_COMMAND_BYTES];
        assert(g2_kws_emit_depthwise(i, command, sizeof(command), &index) == 0);
        inspect(command, 1, index, "stock");
    }
}
