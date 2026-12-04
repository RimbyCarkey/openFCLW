#!/usr/bin/env python3
"""Exercise the firmware cache and real band decoder with independent host-mode lenses."""
import ctypes as C
from pathlib import Path
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
WIDTH, HEIGHT = 576, 288

DISPLAY = r"""
#include "rev45-scene.h"
#include <string.h>
volatile uint32_t physical_visible_checksum;
#define WIDTH 576
#define HEIGHT 288
static uint8_t buffers[2][WIDTH * HEIGHT];
static uint8_t *front = buffers[0], *back = buffers[1];
struct SceneSurface display_scene_surface(bool right) {
    return (struct SceneSurface){back, WIDTH, HEIGHT, WIDTH, right};
}
void display_scene_seed(bool from_front) {
    if (from_front) memcpy(back, front, WIDTH * HEIGHT);
    else memset(back, 0, WIDTH * HEIGHT);
}
bool display_scene_gain(uint16_t gain) { return gain <= 1024; }
bool display_present_scene_gain(uint32_t id, uint16_t gain) {
    if (!id || gain > 1024) return false;
    uint8_t *old = front;
    front = back;
    back = old;
    return true;
}
const uint8_t *read_visible(void) { return front; }
#include "display-band.inc"
"""


class Lens:
    def __init__(self, directory, side, *, cached=True, hack_assets=None):
        output = directory / f'{side}-{cached}-{hack_assets is not None}.so'
        source = directory / 'display.c'
        defines = ['-DFACECLAW_SCENE_CACHE'] if cached else []
        sources = ['flat-scene.c', 'rev45-scene.c', 'scene-session.c']
        if hack_assets is not None:
            defines += ['-DFACECLAW_HACK_LAB', '-I', str(hack_assets)]
            sources += ['hack-lab.c']
        subprocess.run([
            'cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-ffp-contract=off',
            '-shared', '-fPIC', *defines, '-I', str(HERE), str(source),
            *(str(HERE / basename) for basename in sources),
            '-o', str(output),
        ], check=True)
        self.firmware = C.CDLL(str(output))
        self.firmware.scene_session_record.argtypes = [
            C.c_char_p, C.c_size_t, C.c_uint32, C.POINTER(C.c_uint32), C.c_bool,
        ]
        self.firmware.read_visible.restype = C.c_void_p
        self.frame = C.c_uint32()
        self.tick = 0
        self.right = side == 'right'

    def record(self, body):
        self.tick += 10
        return self.firmware.scene_session_record(body, len(body), self.tick, C.byref(self.frame), self.right)

    def visible(self):
        return C.string_at(self.firmware.read_visible(), WIDTH * HEIGHT)


def bands(shade, run_limit=65535):
    for y in range(0, HEIGHT, 32):
        rows = min(32, HEIGHT - y)
        full, tail = divmod(WIDTH * rows, run_limit)
        fill = struct.pack('<BBH', shade, 0, run_limit) * full
        if tail:
            fill += struct.pack('<BBH', shade, 0, tail)
        yield struct.pack('<BHHBBBBBBB', 26, 1, 7 + len(fill), 1, 0, 0, 0, y // 2, WIDTH // 4, rows // 2) + fill


def flat(lens, shade):
    for band in bands(shade):
        assert lens.record(band) == 1
    assert lens.record(b'\x1c') == 2


def control(op, slot, key):
    return bytes((op, slot)) + key.to_bytes(8, 'little')


def run(directory):
    (directory / 'display.c').write_text(DISPLAY)
    left, right = (Lens(directory, side) for side in ('left', 'right'))
    baseline = Lens(directory, 'left', cached=False)
    assert baseline.record(control(31, 0, 1)) == 0
    flat(baseline, 7)
    for lens, home, grid in ((left, 7, 3), (right, 8, 4)):
        assert lens.record(control(31, 0, 1)) == 1
        flat(lens, home)
        assert lens.record(control(31, 1, 2)) == 1
        flat(lens, grid)
    for lens, home, grid in ((left, 7, 3), (right, 8, 4)):
        assert lens.record(control(32, 0, 9)) == 4
        assert lens.record(control(32, 0, 1)) == 1
        assert lens.visible() == bytes([grid * 17]) * (WIDTH * HEIGHT)
        assert lens.record(b'\x1c') == 2
        assert lens.visible() == bytes([home * 17]) * (WIDTH * HEIGHT)
        assert lens.record(control(32, 1, 2)) == 1
        assert lens.record(b'\x1c') == 2
        assert lens.visible() == bytes([grid * 17]) * (WIDTH * HEIGHT)
        flat(lens, 0)
    assert right.record(b'\x21\x00') == 1
    assert left.record(control(32, 0, 1)) == 1
    assert right.record(control(32, 0, 1)) == 4
    assert left.visible() == right.visible() == bytes(WIDTH * HEIGHT)
    flat(left, 7)
    flat(right, 8)
    assert left.visible() == baseline.visible()
    assert right.visible() == bytes([136]) * (WIDTH * HEIGHT)
    assert left.record(control(31, 0, 3)) == 1
    for band in bands(9, run_limit=48):
        assert left.record(band) == 1
    assert left.record(b'\x1c') == 2
    assert left.visible() == bytes([153]) * (WIDTH * HEIGHT)
    assert left.record(control(32, 0, 3)) == 4
    assert left.record(control(32, 1, 2)) == 1
    assert left.record(b'\x1c') == 2
    for lens in (left, right):
        lens.firmware.scene_session_reset()
        assert lens.record(control(32, 0, 1)) == 4
        assert lens.record(control(32, 1, 2)) == 4


def hack_reference(assets, page):
    l8 = (assets / f'hack-{page}.l8').read_bytes()
    assert len(l8) == 640 * 480
    return b''.join(l8[y*640 + 32:y*640 + 32 + WIDTH] for y in range(96, 96 + HEIGHT))


def run_hack(directory, assets):
    for side in ('left', 'right'):
        lens = Lens(directory, side, hack_assets=assets)
        for page in range(2):
            body = (assets / f'hack-{page}.cmd').read_bytes()
            previous = lens.visible()
            result = lens.record(body)
            assert result == 1, (side, page, result)
            assert lens.visible() == previous
            assert lens.record(b'\x1c') == 2 and lens.visible() == hack_reference(assets, page)
            invalid = bytearray(body)
            invalid[3] = 255
            assert lens.record(bytes(invalid)) == 0
            invalid = bytearray(body)
            invalid[4:6] = b'\xff\xff'
            assert lens.record(bytes(invalid)) == 0 and lens.visible() == hack_reference(assets, page)


def run_hybrid(directory, assets):
    for side in ('left', 'right'):
        lens = Lens(directory, f'hybrid-{side}', hack_assets=assets)
        store = control(36, 1, 42)
        select = control(32, 1, 42)
        command = bytes((35, 2)) + struct.pack('<BBHHB', 0, 7, 64, 110, 10)
        command += struct.pack('<BBHHB', 1, 7, 50, 98, 15)
        assert lens.record(command) == 0
        assert lens.record(store) == 1
        for band in bands(4):
            assert lens.record(band) == 1
        invalid = command[:-1] + bytes((16,))
        assert lens.record(invalid) == 0
        assert lens.record(command) == 1
        assert lens.record(b'\x1c') == 2
        pixels = lens.visible()
        colors = set(pixels)
        assert 68 in colors and 170 in colors and 255 in colors and len(colors) > 3
        assert pixels[:90 * WIDTH] == bytes((68,)) * (90 * WIDTH)
        flat(lens, 7)
        assert lens.record(select) == 1
        assert lens.record(b'\x1c') == 2 and lens.visible() == pixels
        assert lens.record(b'\x21\x01') == 1
        assert lens.record(select) == 4


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--hack-assets', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='faceclaw-scene-cache-') as scratch:
        run(Path(scratch))
        if args.hack_assets:
            run_hack(Path(scratch), args.hack_assets)
            run_hybrid(Path(scratch), args.hack_assets)
            print('Both Hack pages match all reference pixels on both lenses; invalid items leave the front unchanged.')
            print('A live-band base plus local labels stores and recalls exact raster pixels.')
    print('Two slots, exact bilateral replay, one-sided miss and reset verified through firmware C.')
