#ifndef FACECLAW_AMBIENT_REFERENCE_CURVE_H
#define FACECLAW_AMBIENT_REFERENCE_CURVE_H

#include <stdint.h>

#ifndef AMBIENT_REFERENCE_LUX_BASE
#define AMBIENT_REFERENCE_LUX_BASE 78953u
#endif

/* OpenCFW's nominal display curve and fallback lux_base.
 * Compare in the numerator's units to avoid a 64-bit division on Apollo510. */
static inline uint8_t ambient_reference_percent(uint32_t centilux)
{
    static const struct { uint16_t threshold; uint8_t percent; } curve[] = {
        {10, 35}, {200, 50}, {400, 70}, {1000, 70}, {1300, 100},
    };
    const uint64_t scaled = (uint64_t)centilux * AMBIENT_REFERENCE_LUX_BASE;
    for (unsigned i = 0; i < sizeof(curve) / sizeof(curve[0]); ++i) {
        /* The reference truncates the scaled sensor value before comparison. */
        if (scaled < ((uint32_t)curve[i].threshold + 1u) * 1000000u)
            return curve[i].percent;
    }
    return 100;
}

/* Use the Daily journal's approximate lux scale. Each unit of journal
 * lux corresponds to 10,000,000 in the scaled sensor numerator. */
static inline uint8_t ambient_indoor_percent(uint32_t centilux)
{
    const uint64_t scaled = (uint64_t)centilux * AMBIENT_REFERENCE_LUX_BASE;
    if (scaled >= 100000000u) return 100;

    // The saturation check bounds the interpolation arithmetic to 32 bits.
    const uint32_t light = (uint32_t)scaled;
    if (light >= 75000000u) return 90u + (light - 75000000u) / 2500000u;
    if (light > 50000000u) return 70u + (light - 50000000u) / 1250000u;
    if (light >= 25000000u) return 70;
    if (light <= 13000000u) return light < 11000000u ? 35 : 50;
    return 50u + ((light - 13000000u) * 20u + 6000000u) / 12000000u;
}

static inline uint16_t ambient_reference_gain(uint8_t percent)
{
    return (percent * 1024u + 50u) / 100u;
}

#endif
