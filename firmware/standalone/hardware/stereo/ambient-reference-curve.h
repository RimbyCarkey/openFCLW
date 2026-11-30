#ifndef FACECLAW_AMBIENT_REFERENCE_CURVE_H
#define FACECLAW_AMBIENT_REFERENCE_CURVE_H

#include <stdint.h>

/* OpenCFW's documented default lux_base and nominal display curve.
 * Compare in the numerator's units to avoid a 64-bit division on Apollo510. */
static inline uint8_t ambient_reference_percent(uint32_t centilux)
{
    static const struct { uint16_t threshold; uint8_t percent; } curve[] = {
        {10, 35}, {200, 50}, {400, 70}, {1000, 70}, {1300, 100},
    };
    const uint64_t scaled = (uint64_t)centilux * 78953u;
    for (unsigned i = 0; i < sizeof(curve) / sizeof(curve[0]); ++i) {
        /* The reference truncates the scaled sensor value before comparison. */
        if (scaled < ((uint32_t)curve[i].threshold + 1u) * 1000000u)
            return curve[i].percent;
    }
    return 100;
}

static inline uint16_t ambient_reference_gain(uint8_t percent)
{
    return (percent * 1024u + 50u) / 100u;
}

#endif
