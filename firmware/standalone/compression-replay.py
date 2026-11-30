#!/usr/bin/env python3
"""Estimate standalone BLE write cost from captured Android/Renode eye frames."""
import argparse
from hashlib import sha256
from itertools import groupby
import json
from pathlib import Path
import struct
import zlib

WIDTH, HEIGHT = 576, 288
SCENES = ('wake', 'menu', 'dismissed')


def encode_box(pixels, x, y, width, height):
    values = (value for row in range(y, y + height)
              for value in pixels[row * WIDTH + x:row * WIDTH + x + width])
    rle = bytearray()
    for shade, run in groupby(values):
        count = sum(1 for _ in run)
        if count <= 15:
            rle.append((count << 4) | shade)
        elif count <= 255:
            rle.extend((shade, count))
        else:
            rle.extend(struct.pack('<BBH', shade, 0, count))
    return struct.pack('<BHH7B', 26, 1, 7 + len(rle), 1, 0, 0,
                       x // 4, y // 2, width // 4, height // 2) + rle


def records(pixels, previous, strategy):
    reconstructed = bytearray(pixels if strategy == 'full' else previous)
    y = 0
    while y < HEIGHT:
        rows = min(32, HEIGHT - y)
        while True:
            x, end = 0, WIDTH
            if strategy == 'dirty':
                start = y * WIDTH
                limit = (y + rows) * WIDTH
                columns = [i % WIDTH for i in range(start, limit) if pixels[i] != previous[i]]
                if not columns:
                    break
                x, end = min(columns) // 4 * 4, (max(columns) + 4) // 4 * 4
            record = encode_box(pixels, x, y, end - x, rows)
            if len(record) <= 1980:
                for row in range(y, y + rows):
                    start = row * WIDTH + x
                    stop = row * WIDTH + end
                    reconstructed[start:stop] = pixels[start:stop]
                yield record
                break
            if rows == 2:
                raise ValueError('A two-row band exceeds the standalone record limit')
            rows = max(2, (rows // 4) * 2)
        y += rows
    if reconstructed != pixels:
        raise ValueError('Partial records would not reconstruct the requested frame')
    yield bytes([28])


def measure(frames, level, use_dirty):
    encoder = zlib.compressobj(level)
    decoder = zlib.decompressobj()
    previous = bytes(WIDTH * HEIGHT)
    results = {}
    for scene, frame in frames.items():
        encoded = []
        strategy = 'dirty' if use_dirty and scene != SCENES[0] else 'full'
        for record in records(frame, previous, strategy):
            compressed = encoder.compress(record) + encoder.flush(zlib.Z_SYNC_FLUSH)
            if len(compressed) > 2048 or decoder.decompress(compressed) != record:
                raise ValueError('Compressed record failed standalone size or round-trip check')
            encoded.append(len(compressed))
        previous = frame
        results[scene] = {
            'records': len(encoded),
            'compressed_bytes': sum(encoded),
            'writes_att_64': sum((size + 5 + 49) // 50 for size in encoded),
        }
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run', type=Path, help='Neural Band emulator run with saved eye frames')
    args = parser.parse_args()
    manifest = json.loads((args.run / 'android-session.json').read_text())
    hashes = {}
    results = {}
    for eye in ('left', 'right'):
        frames = {}
        for scene in SCENES:
            source = manifest['frames'][scene][eye]
            raw = (args.run / 'radio' / Path(source['file']).name).read_bytes()
            if len(raw) != WIDTH * HEIGHT or any(value % 17 for value in raw):
                raise ValueError('Expected a 576 x 288 eye frame with expanded 4-bit samples')
            hashes.setdefault(eye, {})[scene] = sha256(raw).hexdigest()
            frames[scene] = bytes(value // 17 for value in raw)
        results[eye] = {
            'full_deflate_1': measure(frames, 1, False),
            'full_deflate_default': measure(frames, -1, False),
            'full_deflate_9': measure(frames, 9, False),
            'dirty_bbox_deflate_default': measure(frames, -1, True),
        }
    print(json.dumps({'zlib': zlib.ZLIB_RUNTIME_VERSION, 'capture_sha256': hashes,
                      'modeled_writes_exclude_ack_and_link_overhead': True,
                      'dirty_bbox_requires_retained_partial_draw_support': True,
                      'eyes': results}, indent=2))


if __name__ == '__main__':
    main()
