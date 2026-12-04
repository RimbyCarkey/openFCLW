#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "panel.h"
#include "rev45-scene.h"

/* Model the panel boundary. The production scene and band parsers run unchanged. */
static unsigned staged_shade, parked_shade, visible_shade, panel_commits;
static uint32_t frame_id, tick;

struct SceneSurface display_scene_surface(bool right)
{
    return (struct SceneSurface){NULL, FULL_PANEL_WIDTH, FULL_PANEL_HEIGHT, FULL_PANEL_WIDTH, right};
}

void display_scene_seed(bool from_front) { (void)from_front; }
bool display_scene_gain(uint16_t gain) { return gain <= 1024; }
bool display_present_scene_gain(uint32_t id, uint16_t gain) { return id && display_scene_gain(gain); }

bool display_write_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows)
{
    (void)rle; (void)length; (void)y; (void)rows;
    return false;
}

bool display_write_full_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows)
{
    if (length != 4 || y + rows > FULL_PANEL_HEIGHT) return false;
    staged_shade = rle[0];
    return true;
}

bool display_present_full_scene_gain(uint16_t gain)
{
    if (!display_scene_gain(gain)) return false;
    parked_shade = visible_shade = staged_shade;
    ++panel_commits;
    return true;
}

bool display_cached_full_panel(bool blank, uint16_t gain)
{
    if (!display_scene_gain(gain)) return false;
    visible_shade = blank ? 0 : parked_shade;
    ++panel_commits;
    return true;
}

static enum SceneResult record(const uint8_t *body, size_t len)
{
    return scene_session_record(body, len, ++tick, &frame_id, false);
}

static void stage_frame(uint8_t shade)
{
    uint8_t band[] = {26, 1, 0, 11, 0, 1, 0, 0, 0, 0, FULL_PANEL_WIDTH / 4, 1,
                      shade, 0, 0, 5};
    for (unsigned y = 0; y < FULL_PANEL_HEIGHT; y += 2) {
        band[9] = y / 2;
        assert(record(band, sizeof(band)) == SCENE_ACCEPTED);
    }
}

int main(void)
{
    const uint8_t blank[10] = {38, 0, 4};
    const uint8_t resume[10] = {38, 3, 4};
    const uint8_t stale[10] = {38, 3, 9};
    const uint8_t present[] = {28};

    scene_session_reset();
    assert(record(resume, sizeof(resume)) == SCENE_CACHE_MISS);
    stage_frame(7);
    assert(record(present, sizeof(present)) == SCENE_PRESENTED);
    assert(visible_shade == 7 && panel_commits == 1);
    assert(record(blank, sizeof(blank)) == SCENE_ACCEPTED);
    assert(record(present, sizeof(present)) == SCENE_PRESENTED);
    assert(visible_shade == 0 && panel_commits == 2);
    assert(record(stale, sizeof(stale)) == SCENE_CACHE_MISS);
    assert(record(resume, sizeof(resume)) == SCENE_ACCEPTED);
    assert(visible_shade == 0 && panel_commits == 2);
    assert(record(present, sizeof(present)) == SCENE_PRESENTED);
    assert(visible_shade == 7 && panel_commits == 3);
    assert(record(present, sizeof(present)) == SCENE_ACCEPTED);
    assert(panel_commits == 3);

    assert(record(blank, sizeof(blank)) == SCENE_ACCEPTED);
    assert(record(present, sizeof(present)) == SCENE_PRESENTED);
    assert(record(stale, sizeof(stale)) == SCENE_CACHE_MISS);
    stage_frame(3);
    assert(record(present, sizeof(present)) == SCENE_PRESENTED);
    assert(visible_shade == 3 && panel_commits == 5);
    scene_session_reset();
    assert(record(resume, sizeof(resume)) == SCENE_CACHE_MISS);
    puts("Daily retained wake: valid/stale tokens, staging, duplicate PRESENT and fallback passed");
}
