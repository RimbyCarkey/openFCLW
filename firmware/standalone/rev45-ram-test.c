/* One-shot right-temple CPU check. The display adapter writes only to RAM. */
#include "rev45-scene.h"

#define WIDTH 8u
#define HEIGHT 4u
static uint8_t first[WIDTH * HEIGHT], second[WIDTH * HEIGHT];
static uint8_t *front, *back;
static unsigned gain, submissions;

struct Rev45Report {
    uint32_t marker, passed, half_mask, final_mask, sleep_mask, gain;
};

volatile struct Rev45Report rev45_report;

struct SceneSurface display_scene_surface(bool right)
{
    return (struct SceneSurface){back, WIDTH, HEIGHT, WIDTH, right};
}

void display_scene_seed(bool from_front)
{
    for (unsigned i = 0; i < WIDTH * HEIGHT; ++i) back[i] = from_front ? front[i] : 0;
}

bool display_scene_gain(uint16_t value)
{
    gain = value;
    return true;
}

bool display_present_scene_gain(uint32_t id, uint16_t value)
{
    if (id != ++submissions) return false;
    uint8_t *previous = front;
    front = back;
    back = previous;
    return display_scene_gain(value);
}

bool display_write_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows)
{
    (void)rle;
    (void)length;
    (void)y;
    (void)rows;
    return false;
}

static unsigned lit_mask(void)
{
    unsigned mask = 0;
    for (unsigned x = 0; x < WIDTH; ++x) mask |= (unsigned)(front[x] != 0) << x;
    return mask;
}

#define RECORD(data, now) scene_session_record(data, sizeof(data), now, &id, true)

void rev45_ram_test(void)
{
    static const uint8_t diagonal[] = {26, 1, 0, 8, 0, 10, 2, 3, 2, 0, 5, 3, 15};
    static const uint8_t invalid[] = {26, 2, 0, 3, 0, 9, 0, 15, 2, 0, 10, 12};
    static const uint8_t animation[] = {
        21, 1, 0, 5, 0, 30, 0, 0, 0, 0, 0, 30, 0,
        2, 2, 0,
        3, 0, 9, 0, 0,
        20, 0, 10, 8, 0, 0,
        255, 8, 51, 2, 0, 0, 0, 65, 34, 49, /* width = int(FADE * 8.0f) */
        1, 0, 0, 7, 0, 15,
    };
    static const uint8_t replacement[] = {21, 1, 0, 6, 0, 8, 0, 0, 0, 0, 0, 8, 0,
                                          2, 1, 0, 3, 0, 9, 0, 3};
    static const uint8_t root[] = {27, 5, 0}, new_root[] = {27, 6, 0}, present[] = {28};
    static const uint8_t wake[] = {30, 1, 100, 1, 80, 0}, sleep[] = {30, 1, 100, 0, 80, 0};
    uint32_t id = 0, passed = 0;

    rev45_report.marker = 0x524d3435u;
    front = first;
    back = second;
    scene_session_reset();
    if (RECORD(diagonal, 0) == SCENE_ACCEPTED && RECORD(invalid, 0) == SCENE_REJECTED &&
        RECORD(present, 0) == SCENE_PRESENTED && front[0] == 255 && front[9] == 255 &&
        front[18] == 255 && front[27] == 255 && lit_mask() == 1) passed |= 1u;
    rev45_report.passed = passed;
    if (RECORD(animation, 0) == SCENE_ACCEPTED && RECORD(root, 0) == SCENE_ACCEPTED &&
        RECORD(wake, 0) == SCENE_ACCEPTED && scene_session_poll(40, &id, true) &&
        RECORD(present, 40) == SCENE_PRESENTED && lit_mask() == 0 && gain == 0) passed |= 2u;
    rev45_report.passed = passed;
    if (scene_session_poll(80, &id, true)) {
        rev45_report.half_mask = lit_mask();
        if (lit_mask() == 15 && gain == 512) passed |= 4u;
    }
    if (scene_session_poll(120, &id, true)) {
        rev45_report.final_mask = lit_mask();
        if (lit_mask() == 255 && gain == 1024) passed |= 8u;
    }
    rev45_report.passed = passed;
    if (RECORD(sleep, 120) == SCENE_ACCEPTED && scene_session_poll(160, &id, true)) {
        rev45_report.sleep_mask = lit_mask();
        if (lit_mask() == 15 && gain > 512 && gain < 1024) passed |= 16u;
    }
    if (RECORD(replacement, 160) == SCENE_ACCEPTED && RECORD(new_root, 160) == SCENE_ACCEPTED &&
        RECORD(present, 160) == SCENE_ACCEPTED && lit_mask() == 15 &&
        scene_session_poll(200, &id, true) && gain == 0 && lit_mask() == 15 &&
        RECORD(wake, 200) == SCENE_ACCEPTED && RECORD(present, 200) == SCENE_PRESENTED &&
        scene_session_poll(280, &id, true) && front[0] == 51 && front[31] == 51 &&
        gain == 1024) passed |= 32u;
    rev45_report.passed = passed;
    rev45_report.gain = gain;
    __asm volatile("dsb" ::: "memory");
    rev45_report.marker = 0x46433435u;
}
