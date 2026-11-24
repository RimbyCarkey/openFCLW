#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool display_start(void);
bool display_present_scene(uint32_t id);
bool scene_draw_band(const uint8_t *payload, size_t length, volatile unsigned *next_row);

#define MMIO(address) (*(volatile uint32_t *)(address))
#define SYSTICK_CONTROL MMIO(0xe000e010u)
#define SYSTICK_RELOAD MMIO(0xe000e014u)
#define SYSTICK_CURRENT MMIO(0xe000e018u)
#define BAND_ROWS 96u
#define BAND_PIXELS (576u * BAND_ROWS)

volatile uint32_t ring_test_frames;
volatile uint32_t ring_test_stage_and_present_us;
volatile uint32_t ring_test_present_us;
volatile uint32_t ring_test_error;

void display_ring_test(const volatile uint32_t *timer_interrupts)
{
    if (!display_start()) {
        ring_test_error = 1;
        return;
    }

    for (uint32_t index = 0; index < RING_TEST_FRAMES; ++index) {
        while (*timer_interrupts <= index) __asm volatile("wfi");

        SYSTICK_RELOAD = RING_TEST_INTERVAL_US - 1u;
        SYSTICK_CURRENT = 0;
        SYSTICK_CONTROL = 7;

        volatile unsigned next_row = 0;
        for (unsigned band = 0; band < 3; ++band) {
            /* Three RLE bands encode the frame index as a unique set of L8 values. */
            const uint8_t draw[] = {
                26, 1, 0, 11, 0, 1, 0, 0, 0, band * BAND_ROWS / 2, 144, BAND_ROWS / 2,
                (index >> (4 * band)) & 15, 0, BAND_PIXELS & 255, BAND_PIXELS >> 8,
            };
            if (!scene_draw_band(draw, sizeof(draw), &next_row)) {
                ring_test_error = 2;
                return;
            }
        }

        uint32_t before_present = SYSTICK_CURRENT;
        if (!display_present_scene(index + 1)) {
            ring_test_error = 3;
            return;
        }
        uint32_t after_present = SYSTICK_CURRENT;
        if (*timer_interrupts != index + 1 || before_present < after_present) {
            ring_test_error = 4;
            return;
        }
        ring_test_stage_and_present_us = RING_TEST_INTERVAL_US - after_present;
        ring_test_present_us = before_present - after_present;
        ring_test_frames = index + 1;
    }
}
