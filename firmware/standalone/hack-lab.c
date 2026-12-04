#include "rev45-scene.h"

struct HackGlyph {
    uint16_t offset;
    uint8_t width, height;
    int8_t left, top;
};

#include "hack-lab-atlas.inc"

enum { HACK_LABEL = 0, HACK_SYMBOL = 1, HACK_ITEM_BYTES = 6, HACK_MAX_ITEMS = 24 };

static unsigned word(const uint8_t *value)
{
    return value[0] | (unsigned)value[1] << 8;
}

static bool draw_label(struct SceneSurface surface, unsigned id, int x, int baseline)
{
    if (id >= sizeof(hack_labels) / sizeof(hack_labels[0])) return false;
    for (const char *text = hack_labels[id]; *text; ++text, x += HACK_ADVANCE) {
        const struct HackGlyph *glyph = &hack_glyphs[(uint8_t)*text - 32u];
        int left = x + glyph->left, top = baseline + glyph->top;
        if (left < 0 || top < 0 || left + glyph->width > surface.width ||
                top + glyph->height > surface.height) return false;
        if (!surface.pixels) continue;
        for (unsigned row = 0; row < glyph->height; ++row) {
            uint8_t *out = surface.pixels + (top + row) * surface.stride + left;
            for (unsigned col = 0; col < glyph->width; ++col) {
                unsigned at = row * glyph->width + col;
                unsigned packed = hack_coverage[glyph->offset + at / 2];
                out[col] = ((at % 2 ? packed : packed >> 4) & 15u) * 17u;
            }
        }
    }
    return true;
}

static bool draw_symbol(struct SceneSurface surface, unsigned id, unsigned x, unsigned y)
{
    if (id >= sizeof(hack_symbols) / sizeof(hack_symbols[0]) ||
            x + 12 > surface.width || y + 12 > surface.height) return false;
    if (!surface.pixels) return true;
    for (unsigned row = 0; row < 12; ++row) {
        uint8_t *out = surface.pixels + (y + row) * surface.stride + x;
        for (unsigned col = 0; col < 12; ++col)
            if (hack_symbols[id][row] & (1u << (11 - col))) out[col] = 255;
    }
    return true;
}

bool scene_draw_hack_lab(const uint8_t *body, size_t size, struct SceneSurface surface)
{
    if (size < 2 || body[1] > HACK_MAX_ITEMS || size != 2u + HACK_ITEM_BYTES * body[1]) return false;
    for (size_t at = 2; at < size; at += HACK_ITEM_BYTES) {
        const uint8_t *item = body + at;
        unsigned x = word(item + 2), y = word(item + 4);
        if (item[0] == HACK_LABEL) {
            if (!draw_label(surface, item[1], x, y)) return false;
        } else if (item[0] == HACK_SYMBOL) {
            if (!draw_symbol(surface, item[1], x, y)) return false;
        } else {
            return false;
        }
    }
    return true;
}
