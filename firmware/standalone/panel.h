#ifndef FACECLAW_PANEL_H
#define FACECLAW_PANEL_H

#include <stdbool.h>
#include <stdint.h>

enum PanelVariant { PANEL_UNKNOWN, PANEL_JBD4010, PANEL_HONGSHI };
void panel_configure(uint32_t board_mode);
bool panel_start(void);
bool panel_present(const uint8_t *l8);
bool panel_present_gain(const uint8_t *l8, uint16_t gain);

#ifdef PHYSICAL_PANEL_TIMING
enum PanelTimingPhase { PANEL_POWER, PANEL_BLACK_COMMIT, PANEL_OFFSET_SWEEP, PANEL_FRAME_COMMIT,
                        PANEL_TIMING_TOTAL, PANEL_TIMING_COUNT };
uint32_t panel_timing_now(void);
void panel_timing_record(enum PanelTimingPhase phase, uint32_t started);
#endif

#endif
