"""Read Android H4 BTSnoop from stdin and emit only trial ACK and link metadata."""
import argparse
import json
from pathlib import Path
import struct
import sys

from ack_wire_trace import AckWireTrace
from fixture import manifest


H4_HEADER = b'btsnoop\x00\x00\x00\x00\x01\x00\x00\x03\xea'
BTSNOOP_UNIX_EPOCH_US = 0x00dcddb30f2f8000
RECORD_HEADER = struct.Struct('>IIIIQ')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trial', type=Path, help='Trial build directory containing manifest.json')
    args = parser.parse_args()
    trial = manifest(args.trial)
    sides = {bytes.fromhex(address.replace(':', ''))[::-1]: side
             for side, address in trial['addresses'].items()}
    stream = sys.stdin.buffer
    if stream.read(len(H4_HEADER)) != H4_HEADER:
        parser.error('Expected Android H4 BTSnoop on stdin')

    def emit(event, **fields):
        print(json.dumps({'unix_ms': (timestamp - BTSNOOP_UNIX_EPOCH_US) // 1000,
                          'event': event, **fields}), flush=True)

    observer = AckWireTrace(sides, emit)
    while header := stream.read(RECORD_HEADER.size):
        if len(header) < RECORD_HEADER.size:
            print('Incomplete final BTSnoop record header', file=sys.stderr)
            break
        original, included, flags, _, timestamp = RECORD_HEADER.unpack(header)
        if not 0 < included <= original <= 65540:
            parser.error('Invalid BTSnoop packet length')
        packet = stream.read(included)
        if len(packet) < included:
            print('Incomplete final BTSnoop packet', file=sys.stderr)
            break
        if original == included:
            observer.observe(packet, bool(flags & 1))


if __name__ == '__main__':
    main()
