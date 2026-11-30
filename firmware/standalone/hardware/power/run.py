"""Run and read back a power probe through the pinned RAM loader."""
import argparse
import json
import os
from pathlib import Path
import struct
import sys
import time
import zlib

from g2_case_pogo_flasher import read_post_reset_case_telemetry
from g2patch import link, recovery

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'stereo'))
from observed_case import prepare, sha

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('output', type=Path)
parser.add_argument('side', choices=['left', 'right'])
parser.add_argument('--image-sha256', required=True)
parser.add_argument('--probe', choices=['docked', 'wake', 'system-wake', 'ambient'], default='docked')
parser.add_argument('--ambient-tag', type=int, default=0x5333, help='tag compiled into the ambient image')
args = parser.parse_args()
if not 1 <= args.ambient_tag <= 0xffff:
    parser.error('--ambient-tag must be an integer from 1 to 65535')
out = args.output.resolve()
audit = out / args.side
audit.mkdir()

port = os.environ['FACECLAW_CASE_PORT']
bridge = prepare(Path(os.environ['FACECLAW_WEBFLASHER']).resolve(), audit)
link.load_case_image = lambda: bridge
expected_programs = {
    'ramload': 'a32357edeb5cd94de21bc8f7755655feeb8e779426af2b4da0455cfd04f083b2',
    'dump': '7577fe8aba5540204ec59b237d2b1a297f23e3613038be36c26d6eac18b68e61',
    'checksum': '4bbd4bfbd4f403b9da4967da4a88b23d61f99f00e523cd527262ce10347fc4ac',
}
programs = {name: recovery.load_program(name) for name in expected_programs}
if any(sha(value) != expected_programs[name] for name, value in programs.items()):
    raise SystemExit('RAM program SHA-256 mismatch')
image = (out / 'faceclaw.bin').read_bytes()
if sha(image) != args.image_sha256:
    raise SystemExit('Power probe SHA-256 mismatch')
address = 0x1000
recovery.check_boot_vectors(address, image)
padded = image + bytes(-len(image) % 16)
crc = zlib.crc32(padded)
lines = (out / 'symbols.txt').read_text().splitlines()
docked = args.probe == 'docked'
ambient = args.probe == 'ambient'
symbol = {'docked': 'charging_report', 'ambient': 'ambient_report'}.get(args.probe, 'wake_report')
report_address = next(int(line.split()[0], 16) for line in lines if line.endswith(' ' + symbol))
system_wake = args.probe == 'system-wake'
complete = {'docked': 0x43484732, 'wake': 0x57534c32, 'system-wake': 0x53595734, 'ambient': 0x414c0000 | args.ambient_tag}[args.probe]
report_size = {'docked': 64, 'wake': 56, 'system-wake': 128, 'ambient': 44}[args.probe]
case = read_post_reset_case_telemetry(port, attempts=1)
if case['case_version'] != '1.2.57' or not (case['left_present'] and case['right_present']):
    raise SystemExit('Case 1.2.57 and both seated temples are required')

boot = link.CaseLink(port, audit / 'boot', args.side, stream_transactions=True)
with boot:
    helper = recovery.Recovery(recovery.Client(boot.exchange), programs)
    try:
        if helper.read(recovery.UPDATE_FLAG, 4) != b'\xff' * 4:
            raise RuntimeError('Stock OTA pending')
        if system_wake:
            previous_report = helper.read(report_address, report_size)
        elif struct.unpack('<I', helper.read(report_address, 4))[0] == complete:
            raise RuntimeError('A completed report is already present')
        helper.check_api('ramload')
        helper.load_ram(address, padded)
        if helper.checksum(address, len(padded)) != crc:
            raise RuntimeError('Power RAM probe checksum mismatch')
        boot.report.update(image_sha256=args.image_sha256, image_crc32=f'{crc:08x}', image_verified=True)
        helper.select_boot(address, boot.report)
    finally:
        boot.continue_boot()
if not boot.report.get('route_restored') or boot.report.get('boot_selection') != 'acknowledged':
    raise RuntimeError('RAM selection or case restoration was not verified')
print(f'{args.side}: {args.probe} RAM probe started.', flush=True)
time.sleep(12)

readback = link.CaseLink(port, audit / 'readback', args.side, stream_transactions=True)
with readback:
    helper = recovery.Recovery(recovery.Client(readback.exchange), programs)
    try:
        payload = helper.read(report_address, report_size)
        magic, context, samples, error = struct.unpack_from('<4I', payload)
        record = dict(marker=f'{magic:08x}', sample_count=samples, error=f'{error:08x}')
        if docked:
            record.update(board=f'{context:08x}',
                          samples=[list(row) for row in struct.iter_unpack('4B', payload[16:])][:samples])
            readback.report['docked_charge'] = record
        elif ambient:
            original, active, restored, *raw = struct.unpack_from('<3I8H', payload, 16)
            raw = raw[:samples]
            record.update(identity=f'{context:08x}', original_config=f'{original:04x}', active_config=f'{active:04x}',
                          restored_config=f'{restored:04x}',
                          raw=raw, centilux=[(sample & 0xfff) << (sample >> 12) for sample in raw])
            readback.report['ambient_light'] = record
        elif system_wake:
            wakes = [dict(elapsed_ticks=(returned - entered) & 0xffffffff, irq_tick=tick,
                          irq_status=status, exception=exception, system_power=power,
                          retention_mask=retention)
                     for entered, returned, tick, status, exception, power, retention
                     in struct.iter_unpack('<7I', payload[16:72])]
            fields = ('device_enable', 'device_status', 'audio_status', 'devices_after_gating',
                      'devices_after_restore', 'original_tcm', 'original_sram', 'original_scr',
                      'original_core_low_power', 'requested_core_low_power', 'core_low_power_before_wfi',
                      'cpu_power_control', 'mcu_performance', 'system_pll_control')
            record.update(original_timer_config=context, wakes=wakes, fresh=payload != previous_report,
                          power=dict(zip(fields, struct.unpack_from('<14I', payload, 72))))
            readback.report['timer_system_deep_sleep'] = record
        else:
            wakes = [dict(entered=entered, returned=returned,
                          elapsed_ticks=(returned - entered) & 0xffffffff,
                          irq_tick=tick, irq_status=status, exception=exception)
                     for entered, returned, tick, status, exception in struct.iter_unpack('<5I', payload[16:])]
            record.update(original_timer_config=f'{context:08x}', wakes=wakes)
            readback.report['timer_normal_sleep'] = record
    finally:
        readback.continue_boot()
print(json.dumps(record), flush=True)
if docked:
    passed = (magic, context & 0xffff, samples, error) == (complete, 0x0501, 12, 0)
elif ambient:
    passed = (magic, context, samples, error) == (complete, 0x54493001, 8, 0)
elif system_wake:
    passed = record['fresh'] and (magic, samples, error) == (complete, 2, 0) and all(
        wake['exception'] == 48 and wake['irq_status'] & 1 and 2044 <= wake['elapsed_ticks'] < 2144
        and wake['system_power'] & 0xc0000000 == 0xc0000000 and wake['retention_mask'] == 31
        for wake in wakes)
else:
    passed = (magic, samples, error) == (complete, 2, 0) and all(
        wake['exception'] == 48 and wake['irq_status'] & 1 and 508 <= wake['elapsed_ticks'] < 528
        for wake in wakes)
if not passed:
    raise SystemExit('Power probe did not meet its acceptance checks')
if not readback.report.get('route_restored') or readback.report.get('case_version') != '1.2.57':
    raise SystemExit('Case route restoration was not verified')
print(f'{args.side}: {args.probe} probe passed and released default boot.', flush=True)
