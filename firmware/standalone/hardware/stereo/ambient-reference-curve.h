#ifndef FACECLAW_AMBIENT_REFERENCE_CURVE_H
#define FACECLAW_AMBIENT_REFERENCE_CURVE_H

#include <stdint.h>

enum { AMBIENT_REFERENCE_LUX_BASE = 78953 };

/* OpenCFW's documented default lux_base and nominal display curve.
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

/* The Daily journal's ALS values are already converted to reference units.
 * Its 2.0–2.4 lux bin had a median target of 66%, and the 2.5–2.9 bin
 * exceeded 70%. Bridge the 50% band to the existing 70% band smoothly. */
static inline uint8_t ambient_indoor_percent(uint32_t centilux)
{
    const uint8_t reference = ambient_reference_percent(centilux);
    if (reference != 50) return reference;

    // The preceding band check bounds the product below 201,000,000.
    const uint32_t scaled = centilux * (uint32_t)AMBIENT_REFERENCE_LUX_BASE;
    if (scaled <= 13000000u) return 50;
    if (scaled >= 25000000u) return 70;
    return 50u + ((scaled - 13000000u) * 20u + 6000000u) / 12000000u;
}

static inline uint16_t ambient_reference_gain(uint8_t percent)
{
    return (percent * 1024u + 50u) / 100u;
}

#endif
