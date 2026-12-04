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
    def __init__(self, directory, side, *, cached=True):
        output = directory / f'{side}-{cached}.so'
        source = directory / 'display.c'
        defines = ['-DFACECLAW_SCENE_CACHE'] if cached else []
        subprocess.run([
            'cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-ffp-contract=off',
            '-shared', '-fPIC', *defines, '-I', str(HERE), str(source),
            *(str(HERE / basename) for basename in ('flat-scene.c', 'rev45-scene.c', 'scene-session.c')),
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


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='faceclaw-scene-cache-') as scratch:
        run(Path(scratch))
    print('Two slots, exact bilateral replay, one-sided miss and reset verified through firmware C.')
