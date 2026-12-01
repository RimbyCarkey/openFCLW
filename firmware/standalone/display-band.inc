/* Both display targets decode into the current back buffer. */
static bool expand_band(const uint8_t *rle, size_t length, uint8_t *destination, size_t pixels)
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
            for (unsigned i = 0; i < count; ++i) destination[written + i] = (entry & 15u) * 17u;
        }
        written += count;
    }
    return written == pixels;
}

bool display_write_band(const uint8_t *rle, size_t length, unsigned y, unsigned rows)
{
    size_t pixels = rows * WIDTH;
    return expand_band(rle, length, 0, pixels)
        && expand_band(rle, length, back + y * WIDTH, pixels);
}
