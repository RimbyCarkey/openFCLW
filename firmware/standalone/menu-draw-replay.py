#!/usr/bin/env python3
"""Replay exact menu transitions with the standalone Rev45 drawing primitives."""
import argparse
from collections import defaultdict
import ctypes as C
import importlib.util
from hashlib import sha256
from itertools import groupby
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
SPEC = importlib.util.spec_from_file_location('compression_replay', HERE / 'compression-replay.py')
compression = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(compression)
WIDTH, HEIGHT = compression.WIDTH, compression.HEIGHT
FILL_CALL_BYTES = 13
MAX_FILL_CALLS = (1980 - 3) // FILL_CALL_BYTES


class Surface(C.Structure):
    _fields_ = [('pixels', C.POINTER(C.c_uint8)), ('width', C.c_uint16),
                ('height', C.c_uint16), ('stride', C.c_uint16), ('right', C.c_bool)]


class Frame(C.Structure):
    _fields_ = [('elapsed', C.c_uint32), ('fade', C.c_uint16), ('moving', C.c_bool),
                ('reads_fade', C.c_bool), ('pending', C.c_bool)]


def fill_calls(previous, target):
    # A same-color run can include already-correct pixels. Joining equal spans
    # vertically yields a single clipped fill without changing any extra pixels.
    spans = defaultdict(list)
    for y in range(HEIGHT):
        x = 0
        row = y * WIDTH
        for shade, run in groupby(target[row:row + WIDTH]):
            width = sum(1 for _ in run)
            if previous[row + x:row + x + width] != target[row + x:row + x + width]:
                spans[x, width, shade].append(y)
            x += width
    calls = []
    for (x, width, shade), rows in spans.items():
        for _, run in groupby(enumerate(rows), key=lambda item: item[1] - item[0]):
            values = [y for _, y in run]
            calls.append(struct.pack('<HBBhhHHB', 11, 9, 4, x, values[0], width, len(values), shade))
    return calls


def draw_records(calls):
    for first in range(0, len(calls), MAX_FILL_CALLS):
        chunk = calls[first:first + MAX_FILL_CALLS]
        yield struct.pack('<BH', 26, len(chunk)) + b''.join(chunk)


def measure(records, encoder, decoder):
    sizes = []
    for record in records:
        encoded = encoder.compress(record) + encoder.flush(zlib.Z_SYNC_FLUSH)
        if len(record) > 2048 or len(encoded) > 2048 or decoder.decompress(encoded) != record:
            raise ValueError('Record failed the standalone wire limit or zlib round trip')
        sizes.append(len(encoded))
    return dict(records=len(sizes), compressed_bytes=sum(sizes),
                writes_att_64=sum((size + 54) // 50 for size in sizes))


def compare_eye(draw, captures, right):
    histories = {name: (zlib.compressobj(), zlib.decompressobj()) for name in ('flat', 'commands')}
    home, menu, dismissed = captures
    for encoder, decoder in histories.values():
        measure(compression.records(home, bytes(len(home)), 'full'), encoder, decoder)
    plane = (C.c_uint8 * len(home)).from_buffer_copy(bytes(pixel * 17 for pixel in home))
    surface = Surface(plane, WIDTH, HEIGHT, WIDTH, right)
    results = {}
    previous = home
    for name, target in [('first_open', menu), ('dismiss', dismissed), ('reopen', menu)]:
        calls = fill_calls(previous, target)
        updates = list(draw_records(calls))
        for record in updates:
            if not draw(record[1:], len(record) - 1, surface, C.byref(Frame(fade=1024))):
                raise ValueError(f'Firmware renderer rejected a {name} DRAW record')
        if bytes(plane) != bytes(pixel * 17 for pixel in target):
            raise ValueError(f'Firmware renderer failed the exact pixel comparison for {name}')
        results[name] = {
            'fill_calls': len(calls),
            'flat': measure(compression.records(target, previous, 'full'), *histories['flat']),
            'commands': measure([*updates, bytes([28])], *histories['commands']),
        }
        previous = target
    return results


def estimate_dimmed_menu(home, menu):
    encoder, decoder = zlib.compressobj(), zlib.decompressobj()
    measure(compression.records(home, bytes(len(home)), 'full'), encoder, decoder)
    dimmed = bytes((pixel + 2) // 4 for pixel in home)
    # Charge two bytes for a hypothetical backdrop command. The current
    # standalone renderer implements neither this command nor partial bboxes.
    return measure([b"\x00\x04", *compression.records(menu, dimmed, 'dirty')], encoder, decoder)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path, help='Neural Band emulator run with saved eye frames')
    args = parser.parse_args()
    manifest = json.loads((args.run / 'android-session.json').read_text())['frames']
    with tempfile.TemporaryDirectory(prefix='faceclaw-menu-draw-') as scratch:
        module = Path(scratch) / 'scene.so'
        subprocess.run(['cc', '-std=c11', '-ffp-contract=off', '-O2', '-shared', '-fPIC',
                        str(HERE / 'rev45-scene.c'), '-o', str(module)], check=True)
        renderer = C.CDLL(str(module))
        draw = renderer.scene_draw
        draw.argtypes = [C.c_char_p, C.c_size_t, Surface, C.POINTER(Frame)]
        draw.restype = C.c_bool
        eyes, hashes = {}, {}
        for eye in ('left', 'right'):
            captures = []
            for key in ('wake', 'menu', 'dismissed'):
                source = manifest[key][eye]
                raw = (args.run / 'radio' / Path(source['file']).name).read_bytes()
                digest = sha256(raw).hexdigest()
                if digest != source['sha256']:
                    raise ValueError('Archived eye frame does not match the capture receipt')
                hashes.setdefault(eye, {})[key] = digest
                if len(raw) != WIDTH * HEIGHT or any(value % 17 for value in raw):
                    raise ValueError('Expected 576 x 288 expanded 4-bit eye frames')
                captures.append(bytes(value // 17 for value in raw))
            eyes[eye] = compare_eye(draw, captures, eye == 'right')
            eyes[eye]['modeled_dim_then_partial_bbox'] = estimate_dimmed_menu(*captures[:2])
        print(json.dumps({'scope': 'host replay through the standalone C scene renderer',
                          'renderer_matches_captures_pixel_for_pixel': True,
                          'wire_cost_is_modeled': True, 'capture_sha256': hashes, 'eyes': eyes}, indent=2))


if __name__ == '__main__':
    main()
