#ifndef FACECLAW_TOUCH_INPUT_H
#define FACECLAW_TOUCH_INPUT_H

#include <stdbool.h>
#include <stdint.h>

enum TouchSubtype {
    TOUCH_TAP = 0,
    TOUCH_DOUBLE_TAP = 1,
    TOUCH_HOLD = 3,
    TOUCH_SCROLL_TOP = 4,
    TOUCH_SCROLL_BOTTOM = 5,
    TOUCH_PRESS = 13,
    TOUCH_RELEASE = 14,
    TOUCH_TAP_HOLD = 17,
};

struct TouchInput {
    uint8_t proximity;
    uint8_t count;
    uint8_t subtype[7];
};

uint8_t touch_foreground_event(uint8_t subtype);

#ifdef PHYSICAL_AWAKE_TOUCH
uint32_t touch_trace_clock_ms(void);
void touch_trace_mark_present(void);
void touch_trace_poll_gpio(void);
#endif

bool touch_start(void);
#ifdef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
bool touch_resume_bus(void);
#endif
void touch_irq(void);
bool touch_read_pending(struct TouchInput *input);
bool touch_decode(const uint8_t frame[16], struct TouchInput *input);

#endif
