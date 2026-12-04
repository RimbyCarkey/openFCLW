#include <assert.h>
#include <string.h>

#define FACECLAW_FULL_PANEL
#include "../panel.h"

#define WIDTH 576u
#define HEIGHT 288u
static uint8_t storage[WIDTH * HEIGHT];
static uint8_t *back = storage;

#include "../display-band.inc"
#include "../flat-scene.c"

static size_t make_band(uint8_t *body, unsigned y, unsigned rows, unsigned width,
                        const uint8_t *rle, size_t length)
{
    const uint8_t header[] = {26, 1, 0, (uint8_t)(length + 7), 0, 1, 0, 0, 0,
                              (uint8_t)(y / 2), (uint8_t)(width / 4), (uint8_t)(rows / 2)};
    memcpy(body, header, sizeof(header));
    memcpy(body + sizeof(header), rle, length);
    return sizeof(header) + length;
}

int main(void)
{
    // Distinct corner nibbles prove that the physical outer columns and bottom
    // scanline survive packing and that runs can cross byte and row boundaries.
    const uint8_t rle[] = {0x11, 0x0a, 0, 0xfe, 4, 0x17};
    uint8_t body[24];
    unsigned next = 0;
    memset(storage, 0x55, sizeof(storage));
    for (unsigned y = 0; y < FULL_PANEL_HEIGHT; y += 2) {
        size_t length = make_band(body, y, 2, FULL_PANEL_WIDTH, rle, sizeof(rle));
        assert(!scene_draw_band(body, length, &next));
        assert(next == y);
        assert(scene_draw_full_band(body, length, &next));
        size_t start = y * FULL_PANEL_WIDTH / 2;
        assert(storage[start] == 0x1a && storage[start + 1] == 0xaa);
        assert(storage[start + FULL_PANEL_WIDTH - 1] == 0xa7);
    }
    assert(next == FULL_PANEL_HEIGHT);
    assert(storage[FULL_PANEL_WIDTH * FULL_PANEL_HEIGHT / 2] == 0x55);

    size_t length = make_band(body, 478, 4, FULL_PANEL_WIDTH, rle, sizeof(rle));
    assert(!scene_draw_full_band(body, length, &next));
    assert(next == FULL_PANEL_HEIGHT);
    length = make_band(body, 0, 2, FULL_PANEL_WIDTH, rle, sizeof(rle) - 1);
    assert(!scene_draw_full_band(body, length, &next));
    assert(next == FULL_PANEL_HEIGHT && storage[0] == 0x1a);

    const uint8_t legacy[] = {0x0b, 0, 0x80, 4};
    length = make_band(body, 0, 2, WIDTH, legacy, sizeof(legacy));
    assert(!scene_draw_full_band(body, length, &next));
    assert(scene_draw_band(body, length, &next));
    assert(next == 2 && storage[0] == 0xbb && storage[WIDTH * 2 - 1] == 0xbb);
}
