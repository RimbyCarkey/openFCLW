/* Compare the nominal target against the pinned openCFW threshold table. */
#include <assert.h>
#include <stdio.h>
#include "../hardware/stereo/ambient-reference-curve.h"
#define PHYSICAL_AMBIENT_PANEL_LUMINANCE
#include "../panel.h"

static uint8_t reference_target(uint32_t centilux)
{
    const uint64_t scaled = (uint64_t)centilux * 78953 / 1000000;
    if (scaled <= 10) return 35;
    if (scaled <= 200) return 50;
    if (scaled <= 1000) return 70;
    return 100;
}

int main(void)
{
    for (uint32_t centilux = 0; centilux <= 20000; ++centilux)
        assert(ambient_reference_percent(centilux) == reference_target(centilux));
    assert(ambient_reference_percent(UINT32_MAX) == 100);
    assert(ambient_reference_percent(250) == 50);
    assert(ambient_indoor_percent(250) != ambient_reference_percent(250));
    assert(PANEL_LUMINANCE_LOW == 2400 && PANEL_REV45_LUMINANCE_CEILING == 7100);
    assert(PANEL_LUMINANCE_HIGH == 4800 && PANEL_REV45_CURRENT_CODE_CAP == 36);
    puts("Brightness: 20002 sensor values match the nominal openCFW target");
    return 0;
}
