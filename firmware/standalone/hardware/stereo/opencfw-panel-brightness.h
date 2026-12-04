#ifndef FACECLAW_OPENCFW_PANEL_BRIGHTNESS_H
#define FACECLAW_OPENCFW_PANEL_BRIGHTNESS_H

#include <stdint.h>

struct AmbientPanelOutput {
    uint16_t luminance;
    uint8_t current;
};

/* openCFW v2.2.6.10, JBD4010 brightness conversion. The caller supplies
 * the calibrated maximum, which upstream derives per eye from settings. */
static inline struct AmbientPanelOutput opencfw_panel_output(uint8_t level, uint16_t maximum)
{
    if (level > 100) level = 100;
    if (level < 2) level = 2;
    if (level <= 30) {
        const uint32_t span = maximum - 333u;
        return (struct AmbientPanelOutput){333u + (span * (level - 2u) + 14u) / 28u, 0};
    }
    return (struct AmbientPanelOutput){maximum, (36u * level - 1045u) / 70u};
}

#endif
