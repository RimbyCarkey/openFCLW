"""Compute the independent packed-plane signatures for the Q25 test rectangles."""
import sys


def fnv1a32(data):
    acc = 2166136261
    for value in data:
        acc = ((acc ^ value) * 16777619) & 0xffffffff
    return acc


def signatures(index, side):
    shift = -2 if side == 'right' else 2
    x = 64 + (index % 32) * 12
    y = 120 + (index // 32) * 4
    frame = bytearray(576 * 288)
    plane = bytearray(640 * 480 // 2 + 2)
    for x0, y0, width, height, shade in [(x, y, 64, 72, 14), (208, 290, 224, 40, 6)]:
        level = (shade * 272 + 512) // 1024
        for row in range(y0, y0 + height):
            start = (row - 96) * 576 + x0 - 32 + shift
            frame[start:start + width] = bytes([shade * 17]) * width
            start = row * 320 + (x0 + shift) // 2
            plane[start:start + width // 2] = bytes([level * 17]) * (width // 2)
    return fnv1a32(frame), fnv1a32(plane)


if __name__ == '__main__':
    for side in ('left', 'right'):
        logical, packed = signatures(int(sys.argv[1]), side)
        print(f'{side}: phone {logical:08x}, physical {packed:08x}')
