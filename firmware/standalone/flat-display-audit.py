#!/usr/bin/env python3
"""Reconstruct the app's two-eye frames from the HCI trace and compare every pixel."""
import argparse
from binascii import crc_hqx
import hashlib
import json
from pathlib import Path
import re
import zlib

WIDTH, HEIGHT = 576, 288


def word(data, start):
    return int.from_bytes(data[start:start + 2], "little")


def expand_band(body, frame, row):
    if (len(body) < 13 or body[:3] != b"\x1a\x01\x00" or word(body, 3) != len(body) - 5
            or body[5:9] != b"\x01\x00\x00\x00" or body[10] != WIDTH // 4
            or body[9] * 2 != row or body[11] == 0):
        raise ValueError("Unexpected Faceclaw draw sequence")
    rows = body[11] * 2
    pixels = bytearray()
    wire = iter(body[12:])
    while (entry := next(wire, None)) is not None:
        count = entry >> 4 or next(wire)
        if not count:
            count = next(wire) | (next(wire) << 8)
        if not count or len(pixels) + count > rows * WIDTH:
            raise ValueError("Run does not fit its band")
        pixels.extend(bytes([(entry & 15) * 17]) * count)
    if len(pixels) != rows * WIDTH or row + rows > HEIGHT:
        raise ValueError("Incomplete or out-of-bounds band")
    frame.extend(pixels)
    return row + rows


def reconstruct(log, side, lens):
    acl = bytearray()
    frame = bytearray()
    record = bytearray()
    inflater = None
    row = 0
    renders = []
    expected_sequence = None
    handle = None
    for value in re.findall(rf"^FACECLAW_HCI_RX {side} ([a-f0-9]+)", log, re.M):
        packet = bytes.fromhex(value)
        if packet.startswith(b"\x04\x3e\x13\x01\x00"):
            handle = word(packet, 5)
        if packet[:3] == b"\x04\x05\x04" and word(packet, 4) == handle:
            handle = None
            acl.clear()
            record.clear()
            frame.clear()
            inflater = None
            expected_sequence = None
            row = 0
        if packet[0] != 2 or (word(packet, 1) & 0xfff) != handle:
            continue
        boundary = packet[2] & 0x30
        if boundary == 0x20:
            acl = bytearray(packet[5:])
        elif boundary == 0x10:
            acl.extend(packet[5:])
        else:
            continue
        if len(acl) < 4 or len(acl) < word(acl, 0) + 4:
            continue
        tpl = bytes(acl[7:])
        header = bytes(acl[2:7])
        acl.clear()
        if header != b"\x04\x00\x52\x42\x00" or len(tpl) < 12 or tpl[6] != 0xf0:
            continue
        flags = tpl[8]
        if flags & 0x3f != lens or crc_hqx(tpl[8:-2], 0xffff) != word(tpl, len(tpl) - 2):
            raise ValueError(f"{side}: invalid TPL fragment")
        if flags & 0x80:
            record.clear()
            expected_sequence = tpl[2]
        if expected_sequence != tpl[2]:
            raise ValueError(f"{side}: out-of-sequence TPL fragment")
        expected_sequence = (expected_sequence + 1) % 256
        record.extend(tpl[9:-2])
        if not flags & 0x40:
            continue
        if record[0] & 8:
            inflater = zlib.decompressobj()
        if not inflater or len(record) != word(record, 1) + 5 or record[0] & ~8 != 4 | lens:
            raise ValueError(f"{side}: invalid compressed header")
        body = inflater.decompress(record[5:], max_length=2049)
        if len(body) > 2048 or inflater.unconsumed_tail or crc_hqx(body, 0xffff) != word(record, 3):
            raise ValueError(f"{side}: compressed-record CRC or length mismatch")
        if body == b"\x1c":
            if row != HEIGHT:
                raise ValueError(f"{side}: PRESENT before complete image")
            renders.append(bytes(frame))
            frame.clear()
            row = 0
        else:
            if len(body) >= 12 and body[9] == 0:
                frame.clear()
                row = 0
            row = expand_band(body, frame, row)
    return renders


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("radio", type=Path)
    args = parser.parse_args()
    log = (args.radio / "transport.log").read_text()
    report = {}
    for side, lens in (("left", 1), ("right", 2)):
        frames = reconstruct(log, side, lens)
        names = sorted(args.radio.glob(f"{side}-frame-*.raw"), key=lambda p: int(p.stem.rsplit("-", 1)[1]))
        if not frames or len(frames) != len(names):
            raise SystemExit(f"{side}: expected matching decoded frames and captures, got {len(frames)} and {len(names)}")
        for expected, path in zip(frames, names):
            if path.read_bytes() != expected:
                raise SystemExit(f"{side}: exact pixel comparison failed for {path.name}")
        report[side] = [hashlib.sha256(frame).hexdigest() for frame in frames]
    print(json.dumps(report, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
