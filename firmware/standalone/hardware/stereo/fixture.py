"""Shared physical trial identity and host paths."""
import json
import os
from pathlib import Path
import struct

LAB_APP = 'com.faceclaw.app.cfwlab'
REGULAR_APP = 'com.faceclaw.app'


def identity(index):
    if index < 5 or index > 130:
        raise ValueError('Pair index must be between 5 and 130')
    base = 2 * (index - 5) + 3
    return {
        'serial': f'FCG2RAMLINK{index:03d}',
        'addresses': {
            'left': f'C2:46:43:33:4B:{base:02X}',
            'right': f'C2:46:43:33:4B:{base + 1:02X}',
        },
    }


def manifest(output):
    return json.loads((Path(output) / 'manifest.json').read_text())


def adb():
    return ['adb', '-s', os.environ['FACECLAW_Q25_SERIAL']]


def workload_command():
    return [*adb(), 'shell', '-T',
            f"run-as {LAB_APP} sh -c 'cat > files/standalone-display-lab'"]


def read_bond_store_report(recovery, address):
    committed, failed, unchanged = struct.unpack('<3I', recovery.read(address, 12))
    return dict(committed=committed, failed=failed, unchanged=unchanged)


def read_case_uart_report(recovery, address):
    header = ('marker', 'board', 'rx_count', 'error')
    tail = ('replies', 'battery_mv', 'battery_percent', 'charge_complete',
            'tx_errors', 'current_ma')
    report = dict(zip(header, struct.unpack('<4I', recovery.read(address, 16))))
    report.update(zip(tail, struct.unpack('<5Ii', recovery.read(address + 400, 24))))
    return report
