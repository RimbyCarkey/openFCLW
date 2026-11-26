#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "panel.h"

bool display_start(void);
bool display_submit(bool visible, uint32_t id);
bool display_present_scene(uint32_t id);
bool scene_draw_band(const uint8_t *payload, size_t length, volatile unsigned *next_row);

volatile uint32_t panel_test_frames;
volatile uint32_t panel_test_error;
volatile uint32_t panel_test_mode __attribute__((section(".panel"), aligned(4)));

#if defined(FACECLAW_PANEL_PIO_TEST)
volatile uint32_t panel_wire_status[4];
volatile uint32_t panel_payload_signature;

/* The transport model captures bytes and has no panel reset or scan timing. */
void panel_delay(unsigned ms)
{
    (void)ms;
}
#endif

static bool stage_pattern(unsigned phase)
{
    volatile unsigned next_row = 0;
    for (unsigned y = 0; y < 288; y += 2) {
        uint8_t band[78];
        const uint8_t header[] = {26, 1, 0, sizeof(band) - 5, 0, 1, 0, 0, 0, y / 2, 144, 1};
        for (unsigned i = 0; i < sizeof(header); ++i) band[i] = header[i];
        unsigned offset = sizeof(header);
        unsigned base = y / 2 + phase * 5;
        for (unsigned row = 0; row < 2; ++row) {
            for (unsigned segment = 0; segment < 16; ++segment) {
                band[offset++] = (base + segment) & 15;
                band[offset++] = segment == 0 ? 35 : 36;
            }
            band[offset++] = 0x10u | ((base + 16) & 15);
        }
        if (!scene_draw_band(band, sizeof(band), &next_row)) return false;
    }
    return true;
}

void display_panel_test(void)
{
    panel_configure(panel_test_mode);
    if (!display_start()) {
        panel_test_error = 1;
        return;
    }

    for (unsigned frame = 0; frame < 3; ++frame) {
        bool completed;
        if (frame == 1) {
            completed = display_submit(false, frame + 1);
        } else {
            if (!stage_pattern(frame)) {
                panel_test_error = 2;
                return;
            }
            completed = display_present_scene(frame + 1);
        }
        if (!completed) {
            panel_test_error = 3;
            return;
        }
        panel_test_frames = frame + 1;
    }
}
