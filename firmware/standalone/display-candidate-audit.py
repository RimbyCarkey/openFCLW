#!/usr/bin/env python3
"""Size a Hack atlas and audit the installed Home/grid wire workload without contacting devices."""
import argparse
from binascii import crc_hqx
from collections import defaultdict
from hashlib import sha256
import json
from pathlib import Path
import runpy
import sys
import zlib

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / 'hardware/stereo'))
from ack_wire_trace import AckWireTrace

FLAT = runpy.run_path(str(HERE / 'flat-display-audit.py'))
SNOOP = runpy.run_path(str(HERE / 'hardware/stereo/q25-ack-snoop.py'))
HEIGHT = FLAT['HEIGHT']


class DisplayTrace(AckWireTrace):
    def __init__(self, sides):
        super().__init__(sides, lambda *_args, **_fields: None)
        self.pending = {}
        self.inflaters = {}
        self.planes = {}
        self.presents = defaultdict(list)

    def write(self, handle, tpl):
        side, link = self.links[handle]
        flags = tpl[8]
        if crc_hqx(tpl[8:-2], 0xffff) != FLAT['word'](tpl, len(tpl) - 2):
            raise ValueError('Bad display fragment CRC')
        if flags & 128:
            self.pending[link] = (tpl[2], bytearray(), [])
        message, record, fragments = self.pending[link]
        if tpl[2] != (message + len(fragments)) % 256:
            raise ValueError('Bad display fragment sequence')
        record.extend(tpl[9:-2])
        fragments.append(len(tpl))
        if not flags & 64:
            return
        del self.pending[link]
        if len(record) != FLAT['word'](record, 1) + 5:
            raise ValueError('Bad display record length')
        if record[0] & 8:
            self.inflaters[link] = zlib.decompressobj()
        inflater = self.inflaters[link]
        body = inflater.decompress(record[5:], 2049)
        if (len(body) > 2048 or inflater.unconsumed_tail
                or crc_hqx(body, 0xffff) != FLAT['word'](record, 3)):
            raise ValueError('Bad decoded display record')
        self.record_body(side, link, message, body, fragments)

    def record_body(self, side, link, message, body, fragments):
        if body.startswith(b'\x1a\x01\x00'):
            if body[9] == 0:
                self.planes[link] = (bytearray(), 0, [])
            pixels, row, stats = self.planes[link]
            stats.append((len(fragments), sum(fragments), body))
            row = FLAT['expand_band'](body, pixels, row)
            self.planes[link] = (pixels, row, stats)
        elif body == b'\x1c':
            pixels, row, stats = self.planes.pop(link)
            if row != HEIGHT:
                raise ValueError('Incomplete frame at PRESENT')
            # Length-prefix the decoded bands so the cache requires no BLE or zlib stream state.
            cached = b''.join(len(band).to_bytes(2, 'little') + band for _, _, band in stats)
            replay_cached_bands(cached, pixels)
            stats.append((len(fragments), sum(fragments), body))
            self.presents[side].append({
                'message': message, 'pixel_hash': fnv1a(pixels),
                'pixel_sha256': sha256(pixels).hexdigest(),
                'records': len(stats), 'att_writes': sum(count for count, _, _ in stats),
                'att_value_bytes': sum(size for _, size, _ in stats),
                'present_value_bytes': stats[-1][1], 'independent_rle_cache_bytes': len(cached),
            })



def replay_cached_bands(cached, expected):
    offset, row = 0, 0
    pixels = bytearray()
    while offset + 2 <= len(cached):
        length = int.from_bytes(cached[offset:offset + 2], 'little')
        offset += 2
        end = offset + length
        if not length or end > len(cached):
            raise ValueError('Truncated cached RLE band')
        row = FLAT['expand_band'](cached[offset:end], pixels, row)
        offset = end
    if row != HEIGHT or offset != len(cached) or pixels != expected:
        raise ValueError('Independent band replay changed pixels')


def fnv1a(data):
    result = 0x811c9dc5
    for byte in data:
        result = ((result ^ byte) * 0x01000193) & 0xffffffff
    return f'{result:08x}'


def read_capture(trial, observer=DisplayTrace):
    manifest = json.loads((trial / 'manifest.json').read_text())
    trace = observer({bytes.fromhex(addr.replace(':', ''))[::-1]: side
                          for side, addr in manifest['addresses'].items()})
    header = SNOOP['RECORD_HEADER']
    with (trial / 'seated-installed.btsnoop').open('rb') as capture:
        magic = SNOOP['H4_HEADER']
        if capture.read(len(magic)) != magic:
            raise ValueError('Expected a Q25 H4 BTSnoop')
        while meta := capture.read(header.size):
            if len(meta) != header.size:
                raise ValueError('Truncated BTSnoop header')
            original, included, flags, _, timestamp = header.unpack(meta)
            packet = capture.read(included)
            if len(packet) != included:
                raise ValueError('Truncated BTSnoop packet')
            if original != included:
                continue
            trace.unix_ms = (timestamp - SNOOP['BTSNOOP_UNIX_EPOCH_US']) // 1000
            trace.observe(packet, bool(flags & 1))
    return trace


def wire_audit(trial):
    trace = read_capture(trial)
    work = [json.loads(line) for line in (trial / 'workload.jsonl').read_text().splitlines()]
    result = defaultdict(list)
    lens_frames = {side: iter(frames) for side, frames in trace.presents.items()}
    for event in work:
        if 'present' not in event:
            continue
        present = {}
        for side, mark in event['present'].items():
            match = next((frame for frame in lens_frames[side]
                          if frame['message'] == mark['message']
                          and frame['pixel_hash'] == event['checksums'][side]), None)
            if match is None:
                raise ValueError(f'Unmatched {event["event"]} PRESENT on {side}')
            present[side] = match
        result[event['event']].append(present)
    if len(result['stereo_update']) != 12 or len(result['resumed_frame']) != 1:
        raise ValueError('Expected the qualified installed workload')
    def hashes(frame):
        return {side: item['pixel_sha256'] for side, item in frame.items()}

    if hashes(result['initial_frame'][0]) != hashes(result['resumed_frame'][0]):
        raise ValueError('Home recovery was not pixel-exact')
    return result


def font_audit(path):
    from PIL import ImageFont

    results = []
    for size in (15, 20):
        font = ImageFont.truetype(str(path), size)
        alpha_bytes = offsets = max_w = max_h = 0
        for cp in range(32, 127):
            mask, (left, top) = font.getmask2(chr(cp), mode='L', anchor='ls')
            bounds = mask.getbbox()
            if bounds:
                x0, y0, x1, y1 = bounds
                w, h = x1 - x0, y1 - y0
                stride = mask.size[0]
                values = [(mask[y * stride + x] + 8) // 17
                          for y in range(y0, y1) for x in range(x0, x1)]
                padded = values + [0] if len(values) % 2 else values
                packed = bytes((a << 4) | b for a, b in zip(padded[::2], padded[1::2]))
                decoded = [n for byte in packed for n in (byte >> 4, byte & 15)]
                if decoded[:w*h] != values:
                    raise ValueError('Hack coverage packing changed pixels')
                alpha_bytes += len(packed)
                max_w, max_h = max(max_w, w), max(max_h, h)
                left += x0
                top += y0
            if not (-128 <= left <= 127 and -128 <= top <= 127 and alpha_bytes <= 65535):
                raise ValueError('Glyph metrics do not fit the proposed atlas')
            offsets += 6  # uint16 offset, width, height, left and top
        results.append({'size_px': size, 'ascii_glyphs': 95, 'max_glyph_width': max_w,
                        'max_glyph_height': max_h, 'mask_bytes': alpha_bytes,
                        'index_bytes': offsets, 'atlas_bytes_before_header': alpha_bytes + offsets,
                        'example_advance_px': font.getlength('0')})
    return {'source_ttf_bytes': path.stat().st_size, 'source_sha256': sha256(path.read_bytes()).hexdigest(),
            'format': '4-bit cropped coverage with six-byte glyph index, no runtime rasterizer',
            'estimates': results}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trial', type=Path)
    parser.add_argument('hack_ttf', type=Path)
    args = parser.parse_args()
    wire = wire_audit(args.trial)
    counts = {}
    for name, frames in wire.items():
        sizes = [sum(eye['att_value_bytes'] for eye in frame.values()) for frame in frames]
        writes = [sum(eye['att_writes'] for eye in frame.values()) for frame in frames]
        counts[name] = {'stereo_frames': len(frames), 'att_value_bytes': sizes, 'att_writes': writes}
    cache = {}
    for name, event, index in (('home', 'initial_frame', 0), ('grid_a', 'post_hold_grid', 0),
                               ('grid_b', 'stereo_update', 0)):
        cache[name] = {side: eye['independent_rle_cache_bytes'] for side, eye in wire[event][index].items()}
    print(json.dumps({
        'scope': 'Host-only audit of physical Q25 Home/grid transport and offline Hack raster sizes',
        'home_checksums_match': True,
        'decoded_band_cache_replayed_pixel_exactly': True,
        'independent_rle_cache_bytes': cache,
        'present_value_bytes_at_exact_home_wake': sum(
            eye['present_value_bytes'] for eye in wire['resumed_frame'][0].values()),
        'wire': counts, 'hack': font_audit(args.hack_ttf),
    }, indent=2))


if __name__ == '__main__':
    main()
