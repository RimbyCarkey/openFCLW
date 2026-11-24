#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool display_write_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows);

static unsigned word(const uint8_t *data)
{
    return data[0] | ((unsigned)data[1] << 8);
}

/* One stock Faceclaw DRAW sequence with a compact full-width bounding box.
 * The lab app composes the layers and stereo offsets before sending bands. */
bool scene_draw_band(const uint8_t *payload, size_t length, volatile unsigned *next_row)
{
    if (length < 13 || payload[0] != 26 || word(payload + 1) != 1
        || word(payload + 3) != length - 5 || payload[5] != 1 || payload[6] != 0
        || payload[7] != 0 || payload[8] != 0 || payload[10] != 144) {
        return false;
    }
    unsigned y = payload[9] * 2u;
    unsigned rows = payload[11] * 2u;
    if (!rows || y + rows > 288 || (y != 0 && y != *next_row)
        || !display_write_band(payload + 12, length - 12, y, rows)) {
        return false;
    }
    *next_row = y + rows;
    return true;
}
