#!/usr/bin/env python3
"""Generate a monochrome Hack 15 px atlas and independently composed Lab fixtures."""
import argparse
import hashlib
from pathlib import Path
import struct

from PIL import ImageFont

FONT_SHA = '15f55cc0c85a2988d2b4b3a8cdb5d77fdfbaf319e1bb5309d725db9818fb7125'
LABELS = ('Home', 'All Apps', 'System', 'Brightness', 'Battery', 'Connected', 'Back',
          'Return to Home', 'Focus app switcher', 'Voice input', 'Handwriting', 'Debug', 'Close window')
# Twelve rows of twelve bits. A zero bit leaves the background unchanged.
SYMBOLS = (
    (0, 0, 0x080, 0x100, 0x200, 0x7fe, 0x7fe, 0x200, 0x100, 0x080, 0, 0),
    (0, 0, 0x100, 0x080, 0x040, 0x020, 0x020, 0x040, 0x080, 0x100, 0, 0),
    (0, 0, 0, 0x002, 0x006, 0x40c, 0x618, 0x330, 0x1e0, 0x0c0, 0, 0),
    (0, 0, 0xff0, 0x810, 0xbdc, 0xbdc, 0xbdc, 0xbdc, 0x810, 0xff0, 0, 0),
    (0, 0x008, 0x018, 0x038, 0x070, 0x0fe, 0x01c, 0x038, 0x030, 0x020, 0, 0),
    (0, 0x060, 0x264, 0x0f0, 0x198, 0x666, 0x666, 0x198, 0x0f0, 0x264, 0x060, 0),
    (0, 0, 0x070, 0x0d8, 0x18c, 0x386, 0x61c, 0x318, 0x1b0, 0x0e0, 0, 0),
    (0, 0, 0x200, 0x100, 0x080, 0x040, 0x080, 0x100, 0x200, 0, 0, 0),
)
# kind, asset id, x, baseline (labels) or top (symbols).
COMMON = ((1, 0, 26, 35), (0, 2, 52, 76), (1, 5, 26, 64),
          (0, 3, 52, 110), (1, 4, 26, 128), (1, 3, 41, 128), (0, 4, 58, 140),
          (0, 5, 52, 174), (1, 6, 26, 162), (1, 2, 130, 162),
          (0, 6, 52, 228), (1, 1, 26, 216))
SCENES = (((0, 0, 52, 45), *COMMON), ((0, 1, 52, 45), *COMMON))


def raster(font, char):
    mask, (left, top) = font.getmask2(char, 'L', anchor='ls')
    bounds = mask.getbbox()
    if not bounds:
        return 0, 0, 0, 0, []
    x0, y0, x1, y1 = bounds
    stride = mask.size[0]
    values = [(mask[y * stride + x] + 8) // 17 for y in range(y0, y1) for x in range(x0, x1)]
    return x1 - x0, y1 - y0, left + x0, top + y0, values


def emit_atlas(glyphs, advance, path):
    data = bytearray()
    table = []
    for w, h, left, top, values in glyphs.values():
        table.append(f'    {{{len(data)}, {w}, {h}, {left}, {top}}},')
        padded = values + [0] if len(values) % 2 else values
        data.extend(a << 4 | b for a, b in zip(padded[::2], padded[1::2]))
    with path.open('w') as out:
        out.write(f'enum {{ HACK_ADVANCE = {advance} }};\n')
        out.write('static const struct HackGlyph hack_glyphs[] = {\n' + '\n'.join(table) + '\n};\n')
        out.write('static const uint8_t hack_coverage[] = {\n')
        for i in range(0, len(data), 16):
            out.write('    ' + ', '.join(f'0x{value:02x}' for value in data[i:i+16]) + ',\n')
        out.write('};\nstatic const char *const hack_labels[] = {\n')
        out.write('    ' + ', '.join(f'"{label}"' for label in LABELS) + ',\n};\n')
        out.write('static const uint16_t hack_symbols[][12] = {\n')
        for rows in SYMBOLS:
            out.write('    {' + ', '.join(f'0x{row:03x}' for row in rows) + '},\n')
        out.write('};\n')


def fixture(scene, glyphs, advance):
    # The reference is laid out and composited independently of the C renderer.
    frame = bytearray(640 * 480)
    for kind, asset, x, y in scene:
        if kind == 1:
            rows = SYMBOLS[asset]
            for row, bits in enumerate(rows):
                for col in range(12):
                    if bits & (1 << (11 - col)):
                        frame[(96 + y + row) * 640 + 32 + x + col] = 255
            continue
        for char in LABELS[asset]:
            w, h, left, top, values = glyphs[char]
            for row in range(h):
                start = (96 + y + top + row) * 640 + 32 + x + left
                frame[start:start + w] = bytes(value * 17 for value in values[row*w:(row+1)*w])
            x += advance
    return frame


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('font', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    if hashlib.sha256(args.font.read_bytes()).hexdigest() != FONT_SHA:
        parser.error('Expected the pinned Faceclaw Hack-Regular.ttf')
    font = ImageFont.truetype(str(args.font), 15)
    advance = round(font.getlength('0'))
    glyphs = {chr(ch): raster(font, chr(ch)) for ch in range(32, 127)}
    args.out.mkdir(parents=True, exist_ok=True)
    emit_atlas(glyphs, advance, args.out / 'hack-lab-atlas.inc')
    for index, scene in enumerate(SCENES):
        record = bytes((34, len(scene))) + b''.join(struct.pack('<BBHH', *draw) for draw in scene)
        (args.out / f'hack-{index}.cmd').write_bytes(record)
        (args.out / f'hack-{index}.l8').write_bytes(fixture(scene, glyphs, advance))


if __name__ == '__main__':
    main()
