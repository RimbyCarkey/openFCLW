"""Run and read back a power probe through the pinned RAM loader."""
import argparse
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import time
import zlib

from g2_case_pogo_flasher import read_post_reset_case_telemetry
from g2patch import link, recovery

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'stereo'))
from install import BOOT_SHA
from observed_case import REPO, prepare, sha

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('output', type=Path)
parser.add_argument('side', choices=['left', 'right'])
parser.add_argument('--image-sha256', required=True)
parser.add_argument('--probe', choices=['docked', 'wake', 'system-wake', 'ambient', 'pdm'], default='docked')
parser.add_argument('--ambient-tag', type=int, default=0x5333, help='tag compiled into the ambient image')
parser.add_argument('--installed-image', type=Path, help='pinned Trial 140 image for the selected temple')
parser.add_argument('--tone-file', type=Path)
parser.add_argument('--tone-sink')
args = parser.parse_args()
if bool(args.tone_file) != bool(args.tone_sink) or (args.tone_file and args.probe != 'pdm'):
    parser.error('--tone-file and --tone-sink must be used together with the pdm probe')
if not 1 <= args.ambient_tag <= 0xffff:
    parser.error('--ambient-tag must be an integer from 1 to 65535')
if bool(args.installed_image) != (args.probe == 'pdm'):
    parser.error('--installed-image is required for the pdm probe')
if args.installed_image:
    receipt = json.loads((REPO / 'evidence/hardware-linux-q25-installed-bond-replacement-140.json').read_text())
    installed = args.installed_image.read_bytes()
    installed_prefix = installed[:receipt['immutable_bytes_written_per_side']]
    if sha(installed) != receipt['candidate_images_sha256'][args.side]:
        raise SystemExit('Installed image file does not match the selected Trial 140 temple')
    bootloader = Path('build/bootloader.bin').read_bytes()
    if sha(bootloader) != BOOT_SHA:
        raise SystemExit('Recovery bootloader image SHA-256 mismatch')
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
symbol = {'docked': 'charging_report', 'ambient': 'ambient_report', 'pdm': 'pdm_report'}.get(args.probe, 'wake_report')
report_address = next(int(line.split()[0], 16) for line in lines if line.endswith(' ' + symbol))
system_wake = args.probe == 'system-wake'
complete = {'docked': 0x43484732, 'wake': 0x57534c32, 'system-wake': 0x53595734, 'ambient': 0x414c0000 | args.ambient_tag, 'pdm': 0x50444d32}[args.probe]
report_size = {'docked': 64, 'wake': 56, 'system-wake': 128, 'ambient': 44, 'pdm': 920}[args.probe]
case = read_post_reset_case_telemetry(port, attempts=1)
if case['case_version'] != '1.2.57' or not (case['left_present'] and case['right_present']):
    raise SystemExit('Case 1.2.57 and both seated temples are required')

boot = link.CaseLink(port, audit / 'boot', args.side, stream_transactions=True)
with boot:
    helper = recovery.Recovery(recovery.Client(boot.exchange), programs)
    try:
        if helper.read(recovery.UPDATE_FLAG, 4) != b'\xff' * 4:
            raise RuntimeError('Stock OTA pending')
        if args.installed_image:
            if helper.checksum(0x410000, len(bootloader)) != zlib.crc32(bootloader):
                raise RuntimeError('Temple recovery bootloader checksum mismatch')
            if helper.checksum(recovery.APP_BASE, len(installed_prefix)) != zlib.crc32(installed_prefix):
                raise RuntimeError('Temple application checksum does not match the selected Trial 140 image')
            boot.report['pdm_installed_application_verified'] = True
        if system_wake or args.probe == 'pdm':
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
playback_ok = not args.tone_file
if args.tone_file:
    try:
        playback = subprocess.run(['pw-play', '--target', args.tone_sink, args.tone_file],
                                  check=False, timeout=10)
        playback_ok = playback.returncode == 0
        print(f'Tone playback exit status: {playback.returncode}', flush=True)
    except (OSError, subprocess.TimeoutExpired) as error:
        print(f'Tone playback failed: {error}', file=sys.stderr, flush=True)
time.sleep(12)
if args.probe == 'pdm':
    case = read_post_reset_case_telemetry(port, attempts=1)
    if case['case_version'] != '1.2.57' or not case[f'{args.side}_present']:
        raise SystemExit('Case version or temple contact changed during PDM capture')

readback = link.CaseLink(port, audit / 'readback', args.side, stream_transactions=True)
with readback:
    helper = recovery.Recovery(recovery.Client(readback.exchange), programs)
    try:
        if args.probe == 'pdm':
            boot_report_address = next(int(line.split()[0], 16) for line in lines
                                       if line.endswith(' report'))
            boot_report = struct.unpack('<4I', helper.read(boot_report_address, 16))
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
        elif args.probe == 'pdm':
            coefficients = (30154 / 16384, 24984 / 16384)
            windows = []
            for count, low, high, *states in struct.iter_unpack('<I6i', payload[24:]):
                amplitudes = [
                    round(2 * math.sqrt(max(0, last * last + prev * prev - coeff * last * prev))
                          / max(count, 1), 2)
                    for coeff, last, prev in zip(coefficients, states[::2], states[1::2])
                ]
                windows.append(dict(samples=count, minimum=low, maximum=high, tones=amplitudes))
            fifo_status, board = struct.unpack_from('<2I', payload, 16)
            record.update(boot_report=boot_report, fresh=payload != previous_report, fifo_status=fifo_status,
                          board=f'{board:08x}', timer_config=f'{context:08x}',
                          windows=windows[:samples])
            readback.report['pdm'] = record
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
elif args.probe == 'pdm':
    passed = ((magic, samples, error) == (complete, 32, 0)
              and record['fresh'] and playback_ok and not (record['fifo_status'] & 6)
              and all(3850 <= window['samples'] <= 3960 for window in record['windows']))
elif system_wake:
    passed = record['fresh'] and (magic, samples, error) == (complete, 2, 0) and all(
        wake['exception'] == 48 and wake['irq_status'] & 1 and 2044 <= wake['elapsed_ticks'] < 2144
        and wake['system_power'] & 0xc0000000 == 0xc0000000 and wake['retention_mask'] == 31
        for wake in wakes)
else:
    passed = (magic, samples, error) == (complete, 2, 0) and all(
        wake['exception'] == 48 and wake['irq_status'] & 1 and 508 <= wake['elapsed_ticks'] < 528
        for wake in wakes)
if not readback.report.get('route_restored') or readback.report.get('case_version') != '1.2.57':
    raise SystemExit('Case route restoration was not verified')
if not passed:
    raise SystemExit(f'{args.side}: {args.probe} probe did not meet its checks and released default boot')
if args.probe == 'pdm':
    print(f'{args.side}: PDM FIFO timing passed and default boot was released. Review the tone windows for pickup.')
else:
    print(f'{args.side}: {args.probe} probe passed and released default boot.', flush=True)
