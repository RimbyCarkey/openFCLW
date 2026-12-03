"""Read trial ACKs, link events, and selected telemetry from Android H4 BTSnoop."""
import argparse
from binascii import crc_hqx
import json
from pathlib import Path
import struct
import sys

from ack_wire_trace import AckWireTrace
from fixture import manifest


H4_HEADER = b'btsnoop\x00\x00\x00\x00\x01\x00\x00\x03\xea'
BTSNOOP_UNIX_EPOCH_US = 0x00dcddb30f2f8000
RECORD_HEADER = struct.Struct('>IIIIQ')


def varint(data, offset):
    value = 0
    for shift in range(0, 70, 7):
        if offset >= len(data):
            break
        byte = data[offset]
        offset += 1
        value |= (byte & 0x7f) << shift
        if byte < 0x80:
            return value, offset
    raise ValueError('Invalid protobuf varint')


def protobuf_fields(data):
    offset = 0
    while offset < len(data):
        tag, offset = varint(data, offset)
        field, wire_type = divmod(tag, 8)
        if not field:
            raise ValueError('Invalid protobuf field number')
        if wire_type == 0:
            value, offset = varint(data, offset)
            yield field, value
        elif wire_type == 2:
            size, offset = varint(data, offset)
            value = data[offset:offset + size]
            if len(value) != size:
                raise ValueError('Truncated protobuf field')
            offset += size
            yield field, value
        elif wire_type in (1, 5):
            offset += 8 if wire_type == 1 else 4
            if offset > len(data):
                raise ValueError('Truncated fixed-width protobuf field')
        else:
            raise ValueError('Unsupported protobuf wire type')


class TelemetryTrace(AckWireTrace):
    """Decode opted-in battery reports and counters for complete LC3 notifications."""

    def __init__(self, sides, emit, *, audio_timing, battery, audio_handle=0x004a):
        super().__init__(sides, emit)
        self.audio_timing = audio_timing
        self.battery = battery
        self.audio_handle = audio_handle.to_bytes(2, 'little')

    def att(self, handle, att, toward_android):
        super().att(handle, att, toward_android)
        if not toward_android:
            if self.audio_timing and att[:1] in (b'\x12', b'\x52'):
                self.mic_control(handle, att[3:])
            return
        if self.audio_timing and len(att) == 208 and att[:1] == b'\x1b' and att[1:3] == self.audio_handle:
            self.link_event(handle, 'audio_notification', counter=att[-1])
        if self.battery and att and att[0] in (0x1b, 0x1d):
            self.battery_report(handle, att[3:])

    def mic_control(self, handle, tpl):
        if (len(tpl) not in (19, 20) or tpl[:2] != b'\xaa\x21' or tpl[3] + 8 != len(tpl)
                or tpl[4:8] != b'\x01\x01\xe0\x20'):
            return
        body = tpl[8:-2]
        if crc_hqx(body, 0xffff) != int.from_bytes(tpl[-2:], 'little'):
            return
        try:
            fields = dict(protobuf_fields(body))
            control = fields.get(18)
            if fields.get(1) != 15 or not isinstance(control, bytes):
                return
            enabled = dict(protobuf_fields(control)).get(1)
        except ValueError:
            return
        if enabled in (0, 1):
            self.link_event(handle, 'audio_control_requested', enabled=bool(enabled), message=tpl[2])

    def battery_report(self, handle, tpl):
        if (len(tpl) < 10 or tpl[:2] != b'\xaa\x12' or tpl[6] != 9
                or len(tpl) != tpl[3] + 8):
            return
        payload = tpl[8:-2]
        if crc_hqx(payload, 0xffff) != int.from_bytes(tpl[-2:], 'little'):
            return
        try:
            response = dict(protobuf_fields(payload)).get(4)
            if not isinstance(response, bytes):
                return
            settings = dict(protobuf_fields(response))
        except ValueError:
            return
        percent = settings.get(12)
        if isinstance(percent, int) and 0 <= percent <= 100:
            charging = settings.get(13)
            if charging not in (0, 1):
                charging = None
            self.link_event(handle, 'settings_battery', percent=percent, charging=charging)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trial', type=Path, help='Trial build directory containing manifest.json')
    parser.add_argument('--audio-timing', action='store_true')
    parser.add_argument('--audio-handle', type=lambda value: int(value, 0), default=0x004a,
                        help='ATT notification handle for --audio-timing (default: standalone 0x004a)')
    parser.add_argument('--battery', action='store_true',
                        help='Decode validated stock settings battery fields without emitting raw payloads')
    args = parser.parse_args()
    if not 1 <= args.audio_handle <= 0xffff:
        parser.error('--audio-handle must be a valid nonzero ATT handle')
    trial = manifest(args.trial)
    sides = {bytes.fromhex(address.replace(':', ''))[::-1]: side
             for side, address in trial['addresses'].items()}
    stream = sys.stdin.buffer
    if stream.read(len(H4_HEADER)) != H4_HEADER:
        parser.error('Expected Android H4 BTSnoop on stdin')

    def emit(event, **fields):
        print(json.dumps({'unix_ms': (timestamp - BTSNOOP_UNIX_EPOCH_US) // 1000,
                          'event': event, **fields}), flush=True)

    observer = (TelemetryTrace(sides, emit, audio_timing=args.audio_timing, battery=args.battery,
                               audio_handle=args.audio_handle)
                if args.audio_timing or args.battery else AckWireTrace(sides, emit))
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
