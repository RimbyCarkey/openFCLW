/* Both display targets decode into the current back buffer. */
static bool expand_band(const uint8_t *rle, size_t length, uint8_t *destination, size_t pixels, bool packed)
{
    size_t written = 0;
    for (size_t offset = 0; offset < length;) {
        uint8_t entry = rle[offset++];
        unsigned count = entry >> 4;
        if (!count) {
            if (offset == length) return false;
            count = rle[offset++];
            if (!count) {
                if (length - offset < 2) return false;
                count = rle[offset] | ((unsigned)rle[offset + 1] << 8);
                offset += 2;
            }
        }
        if (!count || count > pixels - written) return false;
        if (destination) {
            for (unsigned i = 0; i < count; ++i) {
                size_t pixel = written + i;
                if (!packed) destination[pixel] = (entry & 15u) * 17u;
                else if (pixel & 1u) destination[pixel / 2u] |= entry & 15u;
                else destination[pixel / 2u] = (entry & 15u) << 4;
            }
        }
        written += count;
    }
    return written == pixels;
}

bool display_write_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows)
{
    size_t pixels = rows * WIDTH;
    return expand_band(rle, length, 0, pixels, false)
        && expand_band(rle, length, back + y * WIDTH, pixels, false);
}

#ifdef FACECLAW_FULL_PANEL
bool display_write_full_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows)
{
    size_t pixels = rows * FULL_PANEL_WIDTH;
    return expand_band(rle, length, 0, pixels, true)
        && expand_band(rle, length, back + y * (FULL_PANEL_WIDTH / 2u), pixels, true);
}
#endif
