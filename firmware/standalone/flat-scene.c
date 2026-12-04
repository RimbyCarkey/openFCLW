#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef FACECLAW_FULL_PANEL
#include "panel.h"
#endif

bool display_write_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows);

static unsigned word(const uint8_t *data)
{
    return data[0] | ((unsigned)data[1] << 8);
}

/* One stock Faceclaw DRAW sequence with a compact full-width bounding box.
 * The lab app composes the layers and stereo offsets before sending bands. */
static bool draw_band(const uint8_t *payload, size_t length, volatile unsigned *next_row,
                      unsigned width, unsigned height,
                      bool (*write_band)(const uint8_t *, size_t, unsigned, unsigned))
{
    if (length < 13 || payload[0] != 26 || word(payload + 1) != 1
        || word(payload + 3) != length - 5 || payload[5] != 1 || payload[6] != 0
        || payload[7] != 0 || payload[8] != 0 || payload[10] != width / 4u) {
        return false;
    }
    unsigned y = payload[9] * 2u;
    unsigned rows = payload[11] * 2u;
    if (!rows || y + rows > height || (y != 0 && y != *next_row)
        || !write_band(payload + 12, length - 12, y, rows)) {
        return false;
    }
    *next_row = y + rows;
    return true;
}

bool scene_draw_band(const uint8_t *payload, size_t length, volatile unsigned *next_row)
{
    return draw_band(payload, length, next_row, 576, 288, display_write_band);
}

#ifdef FACECLAW_FULL_PANEL
bool display_write_full_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows);

bool scene_draw_full_band(const uint8_t *payload, size_t length, volatile unsigned *next_row)
{
    return draw_band(payload, length, next_row, FULL_PANEL_WIDTH, FULL_PANEL_HEIGHT,
                     display_write_full_band);
}
#endif
