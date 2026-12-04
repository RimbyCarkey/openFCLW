#ifndef FACECLAW_PANEL_H
#define FACECLAW_PANEL_H

#include <stdbool.h>
#include <stdint.h>

enum PanelVariant { PANEL_UNKNOWN, PANEL_JBD4010, PANEL_HONGSHI };
void panel_configure(uint32_t board_mode);
bool panel_start(void);
bool panel_present(const uint8_t *l8);
bool panel_present_gain(const uint8_t *l8, uint16_t gain);
#ifdef FACECLAW_FULL_PANEL
enum { FULL_PANEL_WIDTH = 640, FULL_PANEL_HEIGHT = 480 };
bool panel_present_packed(const uint8_t *packed, uint16_t gain);
#ifdef PHYSICAL_AMBIENT_SYNC
bool panel_stage_packed(const uint8_t *packed, uint16_t gain);
#endif
#endif
#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
enum {
    PANEL_REV45_LUMINANCE_CEILING = 7100,
    PANEL_REV45_CURRENT_CODE_CAP = 36,
    PANEL_LUMINANCE_LOW = 2400,
    PANEL_LUMINANCE_HIGH = 4800,
    PANEL_AMBIENT_CURRENT_CODE = 0,
};
_Static_assert(PANEL_LUMINANCE_LOW <= PANEL_LUMINANCE_HIGH
               && PANEL_LUMINANCE_HIGH <= PANEL_REV45_LUMINANCE_CEILING,
               "Ambient luminance must stay within the Rev 45 ceiling");
_Static_assert(PANEL_AMBIENT_CURRENT_CODE <= PANEL_REV45_CURRENT_CODE_CAP,
               "Ambient current must stay within the Rev 45 current cap");
#ifdef PHYSICAL_OPENCFW_PANEL_MAX_LUMINANCE
bool panel_commit_brightness(uint16_t luminance, uint8_t current);
#else
bool panel_commit_luminance(uint16_t value);
#endif
uint16_t panel_read_luminance(void);
#endif
#ifdef PHYSICAL_AMBIENT_SYNC
bool panel_stage_gain(const uint8_t *l8, uint16_t gain);
bool panel_commit_staged(void);
void panel_discard_staged(void);
#endif

#ifdef PHYSICAL_PANEL_XTAL_DELAYS
bool panel_crystal_delay(unsigned ms);
#else
void panel_delay(unsigned ms);
#endif

static inline bool panel_wait(unsigned ms)
{
#ifdef PHYSICAL_PANEL_XTAL_DELAYS
    return panel_crystal_delay(ms);
#else
    panel_delay(ms);
    return true;
#endif
}

#ifdef PHYSICAL_PANEL_TIMING
enum PanelTimingPhase { PANEL_POWER, PANEL_BLACK_COMMIT, PANEL_OFFSET_SWEEP, PANEL_FRAME_COMMIT,
                        PANEL_TIMING_TOTAL, PANEL_TIMING_COUNT };
uint32_t panel_timing_now(void);
void panel_timing_record(enum PanelTimingPhase phase, uint32_t started);
#endif

#endif
