#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "ambient-reference-curve.h"
#include "opencfw-panel-brightness.h"

/* The pinned upstream C is linked from a separate local checkout. Substitute
 * the calibration input and disable logging without replacing the conversion. */
static uint32_t calibrated_maximum;

uint32_t display_driver_brightness_max_lum_46c23c(void) { return calibrated_maximum; }
uint32_t audio_log_flags(void) { return 0; }
void audio_log_extended(uint8_t level, const char *module, const char *path,
                        const char *function, uint32_t line, const char *format, ...)
{
    (void)level; (void)module; (void)path; (void)function; (void)line; (void)format;
}
uint32_t compressed_log_output(uint32_t level, const char *name, const char *format, ...)
{
    (void)level; (void)name; (void)format;
    return 0;
}

uint32_t display_driver_case4_read(uint32_t brightness, uint32_t *current, uint32_t *luminance);
uint32_t als_function_16(uint32_t lux);

int main(void)
{
    for (uint32_t raw = 0; raw <= 20000; ++raw) {
        uint32_t scaled = ((uint64_t)raw * AMBIENT_REFERENCE_LUX_BASE) / 1000000u;
        assert(ambient_reference_percent(raw) == als_function_16(scaled));
    }
    unsigned comparisons = 0;
    for (calibrated_maximum = 333; calibrated_maximum <= 7100; ++calibrated_maximum) {
        for (unsigned level = 0; level <= UINT8_MAX; ++level) {
            uint32_t current, luminance;
            assert(display_driver_case4_read(level, &current, &luminance) == 0);
            const struct AmbientPanelOutput result = opencfw_panel_output(level, calibrated_maximum);
            assert(result.luminance == luminance && result.current == current);
            assert(result.luminance <= 7100 && result.current <= 36);
            ++comparisons;
        }
    }
    printf("20,001 sensor samples and %u panel outputs matched pinned openCFW C.\n", comparisons);
}
