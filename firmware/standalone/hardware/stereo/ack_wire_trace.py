"""Emit standalone display and link metadata from the physical H4 bridge."""
from binascii import crc_hqx
import struct


def word(packet, offset):
    return int.from_bytes(packet[offset:offset + 2], 'little')


class AckWireTrace:
    """Observe H4 without changing traffic or emitting application payloads."""

    def __init__(self, sides, emit):
        self.sides = sides  # Bluetooth addresses in HCI byte order
        self.emit = emit
        self.links = {}
        self.fragments = {}
        self.writes = {}
        self.sequence = 0

    def observe(self, raw, toward_android):
        if raw[:1] == b'\x04' and toward_android and len(raw) >= 3 and len(raw) == raw[2] + 3:
            self.event(raw)
        elif not toward_android and len(raw) == 7 and raw[:4] == b'\x01\x06\x04\x03':
            self.link_event(word(raw, 4), 'ack_trace_disconnect_requested', reason=raw[6])
        elif raw[:1] == b'\x02' and len(raw) >= 5 and len(raw) == word(raw, 3) + 5:
            self.acl(raw, toward_android)

    def link_event(self, handle, event, **fields):
        if handle in self.links:
            side, link = self.links[handle]
            self.emit(event, side=side, link=link, **fields)

    def event(self, raw):
        if len(raw) >= 7 and raw[1] == 5 and raw[3] == 0:
            handle = word(raw, 4)
            self.link_event(handle, 'ack_trace_disconnect', reason=raw[6])
            self.links.pop(handle, None)
            self.writes.pop(handle, None)
            for direction in (False, True):
                self.fragments.pop((handle, direction), None)
        elif (raw[1], len(raw)) in ((0x08, 7), (0x59, 8)):
            self.link_event(word(raw, 4), 'ack_trace_encryption', status=raw[3], enabled=raw[6] != 0)
        elif raw[1] == 0x13 and len(raw) >= 4 and len(raw) == 4 + 4 * raw[3]:
            for offset in range(4, len(raw), 4):
                self.link_event(word(raw, offset), 'ack_trace_acl_completed', count=word(raw, offset + 2))
        elif raw[1] == 0x0e and len(raw) == 11 and word(raw, 4) == 0x2030:
            self.link_event(word(raw, 7), 'ack_trace_phy_read', status=raw[6],
                            tx_phy=raw[9], rx_phy=raw[10])
        elif raw[1] == 0x3e and len(raw) >= 7:
            self.le_event(raw, word(raw, 5))

    def le_event(self, raw, handle):
        subevent, status = raw[3:5]
        interval_offset = {1: 15, 0x0a: 27, 0x29: 27}.get(subevent)
        if interval_offset and not status and len(raw) >= interval_offset + 6:
            side = self.sides.get(raw[9:15])
            if side is not None:
                self.sequence += 1
                self.links[handle] = (side, self.sequence)
                interval, latency, timeout = struct.unpack_from('<HHH', raw, interval_offset)
                self.link_event(handle, 'ack_trace_connected', interval_units=interval,
                                peripheral_latency=latency, supervision_units=timeout)
        elif subevent == 3 and len(raw) == 13:
            interval, latency, timeout = struct.unpack_from('<HHH', raw, 7)
            self.link_event(handle, 'ack_trace_interval', status=status, interval_units=interval,
                            peripheral_latency=latency, supervision_units=timeout)
        elif subevent == 0x0c and len(raw) == 9:
            self.link_event(handle, 'ack_trace_phy', status=status, tx_phy=raw[7], rx_phy=raw[8])

    def acl(self, raw, toward_android):
        flags = word(raw, 1)
        handle = flags & 0x0fff
        if handle not in self.links:
            return
        key = (handle, toward_android)
        if flags & 0x3000 == 0x1000:
            pending = self.fragments.pop(key, None)
            if pending is None:
                return
            length, payload = pending
            payload += raw[5:]
        else:
            self.fragments.pop(key, None)
            if len(raw) < 9:
                return
            channel = word(raw, 7)
            if channel == 6 and len(raw) == 11 and word(raw, 5) == 2 and raw[9] == 5:
                self.link_event(handle, 'ack_trace_pairing_failed', reason=raw[10], toward_android=toward_android)
            if channel == 5:
                if len(raw) == 21 and word(raw, 5) == 12 and raw[9] == 0x12 and word(raw, 11) == 8:
                    low, high, latency, timeout = struct.unpack_from('<HHHH', raw, 13)
                    self.link_event(handle, 'ack_trace_link_parameter_request', toward_android=toward_android,
                                    identifier=raw[10], min_interval_units=low, max_interval_units=high,
                                    peripheral_latency=latency, supervision_units=timeout)
                if len(raw) == 15 and word(raw, 5) == 6 and raw[9] == 0x13 and word(raw, 11) == 2:
                    self.link_event(handle, 'ack_trace_link_parameter_response', toward_android=toward_android,
                                    identifier=raw[10], result=word(raw, 13))
            if channel != 4:
                return
            length, payload = word(raw, 5), raw[9:]
        if len(payload) < length <= 517:
            self.fragments[key] = (length, payload)
        elif len(payload) == length:
            self.att(handle, payload, toward_android)

    def att(self, handle, att, toward_android):
        if len(att) == 3 and att[0] == (3 if toward_android else 2):
            self.link_event(handle, 'ack_trace_mtu_exchange', toward_android=toward_android, mtu=word(att, 1))
        if not 14 <= len(att) <= 266:
            return
        op, tpl = att[0], att[3:]
        if len(tpl) != tpl[3] + 8 or tpl[4:8] != b'\x01\x01\xf0\x00':
            return
        if (toward_android and op == 0x1b and tpl[:2] == b'\xaa\x12' and tpl[8] == 1
                and len(tpl) in (19, 26, 33, 40) and crc_hqx(tpl[8:-2], 0xffff) == word(tpl, len(tpl) - 2)):
            self.link_event(handle, 'ack_trace_notification', message=tpl[9], ordinal=word(tpl, 10),
                            lens=tpl[12], size=word(tpl, 13), checksum=word(tpl, 15))
            for offset in range(17, len(tpl) - 2, 7):
                self.link_event(handle, 'ack_trace_history', message=tpl[offset], ordinal=word(tpl, offset + 1),
                                lens=tpl[12], size=word(tpl, offset + 3), checksum=word(tpl, offset + 5))
        elif not toward_android and op == 0x52 and tpl[:2] == b'\xaa\x21':
            self.write(handle, tpl)

    def write(self, handle, tpl):
        sequence, flags = tpl[2], tpl[8]
        if flags & 0x80:
            self.writes[handle] = (sequence, sequence, 0, 0)
            self.link_event(handle, 'ack_trace_write_start', message=sequence, lens=flags & 3)
        if handle not in self.writes:
            return
        message, expected, packets, value_bytes = self.writes[handle]
        if sequence != expected:
            self.writes.pop(handle)
            self.link_event(handle, 'ack_trace_write_gap', message=message, expected=expected, actual=sequence)
            return
        if flags & 0x40:
            self.writes.pop(handle)
            self.link_event(handle, 'ack_trace_write_end', message=message, packets=packets + 1,
                            value_bytes=value_bytes + len(tpl))
        else:
            self.writes[handle] = (message, (sequence + 1) & 255, packets + 1, value_bytes + len(tpl))
