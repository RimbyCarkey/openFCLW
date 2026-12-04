#!/usr/bin/env python3
"""Verify right-temple ALS reports in a local Q25 H4 Lab capture."""
from binascii import crc_hqx
import json
from pathlib import Path
import runpy
import sys

audit = runpy.run_path(str(Path(__file__).with_name('display-candidate-audit.py')))


class AmbientTrace(audit['DisplayTrace']):
    def __init__(self, sides):
        super().__init__(sides)
        self.encrypted_links = set()
        self.samples = []

    def write(self, handle, tpl):
        pass  # This audit only consumes inbound telemetry.

    def event(self, raw):
        if (raw[1], len(raw)) in ((0x08, 7), (0x59, 8)) and not raw[3] and raw[6]:
            handle = int.from_bytes(raw[4:6], 'little')
            if handle in self.links:
                self.encrypted_links.add(self.links[handle])
        super().event(raw)

    def att(self, handle, att, toward_android):
        super().att(handle, att, toward_android)
        tpl = att[3:]
        if not toward_android or len(tpl) != 41 or att[0] != 0x1b or tpl[6:8] != b'\x09\x01':
            return
        body = tpl[8:-2]
        if body[:12] != b'\x08\x03\x10\x00\xca\x06\x18AL\x01\x02\x8b':
            return
        assert len(tpl) == tpl[3] + 8 and crc_hqx(body, 0xffff) == int.from_bytes(tpl[-2:], 'little')
        peer = self.links[handle]
        assert peer[0] == 'right' and peer in self.encrypted_links
        report = body[7:]
        decilux = int.from_bytes(report[6:10], 'little')
        centilux = int.from_bytes(report[10:14], 'little')
        assert decilux == (centilux + 5) // 10 and 35 <= report[16] <= 100 and 35 <= report[17] <= 100
        self.samples.append({'centilux': centilux, 'applied_percent': report[16], 'target_percent': report[17],
                             'temple_tick_ms': int.from_bytes(report[20:24], 'little'),
                             'phone_unix_ms': self.unix_ms})


if __name__ == '__main__':
    samples = audit['read_capture'](Path(sys.argv[1]), AmbientTrace).samples
    assert len(samples) >= 2
    temple_gaps = [b['temple_tick_ms'] - a['temple_tick_ms'] for a, b in zip(samples, samples[1:])]
    assert min(temple_gaps) >= 5000
    print(json.dumps({'right_temples': 1, 'samples': len(samples), 'temple_min_gap_ms': min(temple_gaps),
                      'centilux_range': [min(s['centilux'] for s in samples), max(s['centilux'] for s in samples)],
                      'applied_range': [min(s['applied_percent'] for s in samples),
                                        max(s['applied_percent'] for s in samples)]}, indent=2))
