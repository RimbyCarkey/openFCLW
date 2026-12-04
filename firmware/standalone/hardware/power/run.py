"""Run and read back a power probe through the pinned RAM loader."""
import argparse
import ctypes
import json
import math
import os
from pathlib import Path
from statistics import median
import struct
import subprocess
import sys
import time
import zlib

from g2_case_pogo_flasher import read_post_reset_case_telemetry
from g2patch import link, recovery

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'stereo'))
from install import BOOT_SHA, REV45_SHA, trial_140_identity, verify_trial_140
from observed_case import prepare, sha

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('output', type=Path)
parser.add_argument('side', choices=['left', 'right'])
parser.add_argument('--image-sha256', required=True)
parser.add_argument('--probe', choices=['docked', 'case-uart', 'case-uart-reply', 'wake', 'system-wake', 'ambient', 'pdm', 'codec', 'codec-i2s', 'codec-i2s-dma', 'codec-i2s-lc3', 'lc3'], default='docked')
parser.add_argument('--rev45-image', type=Path, help='pinned installed application for the case UART probe')
parser.add_argument('--ambient-tag', type=int, default=0x5333, help='tag compiled into the ambient image')
parser.add_argument('--installed-image', type=Path, help='pinned Trial 140 image for the selected temple')
parser.add_argument('--i2s-long-dma', action='store_true', help='expect 128 consecutive DMA blocks')
parser.add_argument('--i2s-word-stream', action='store_true', help='expect one ordered FIFO word stream')
parser.add_argument('--tone-file', type=Path)
parser.add_argument('--tone-sink')
args = parser.parse_args()
if args.i2s_long_dma and args.probe not in ('codec-i2s-dma', 'codec-i2s-lc3'):
    parser.error('--i2s-long-dma requires a codec I2S DMA probe')
dma_blocks = 128 if args.i2s_long_dma else 4
if args.i2s_word_stream and args.probe != 'codec-i2s':
    parser.error('--i2s-word-stream requires --probe codec-i2s')
if bool(args.tone_file) != bool(args.tone_sink) or (args.tone_file and args.probe not in ('pdm', 'codec-i2s', 'codec-i2s-lc3')):
    parser.error('--tone-file and --tone-sink must be used together with the pdm or codec I2S tone probe')
if not 1 <= args.ambient_tag <= 0xffff:
    parser.error('--ambient-tag must be an integer from 1 to 65535')
audio_probe = args.probe in ('pdm', 'codec', 'codec-i2s', 'codec-i2s-dma', 'codec-i2s-lc3', 'lc3')
case_uart_reply = args.probe == 'case-uart-reply'
case_uart = args.probe == 'case-uart' or case_uart_reply
if bool(args.rev45_image) != case_uart:
    parser.error('--rev45-image is required for the case UART probe only')
if bool(args.installed_image) != audio_probe:
    parser.error('--installed-image is required for microphone and LC3 probes only')
if args.installed_image:
    installed_identity = trial_140_identity(args.side, args.installed_image)
elif case_uart:
    bootloader = Path('build/bootloader.bin').read_bytes()
    application = recovery.application(args.rev45_image.read_bytes())
    if sha(bootloader) != BOOT_SHA or sha(application) != REV45_SHA:
        raise SystemExit('Pinned Rev 45 application or recovery bootloader hash mismatch')
    installed_identity = (bootloader, application)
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
symbol = {'docked': 'charging_report', 'case-uart': 'case_uart_report', 'case-uart-reply': 'case_uart_report', 'ambient': 'ambient_report', 'pdm': 'pdm_report', 'codec': 'codec_report', 'codec-i2s': 'codec_report', 'codec-i2s-dma': 'codec_report', 'codec-i2s-lc3': 'codec_report', 'lc3': 'lc3_report'}.get(args.probe, 'wake_report')
report_address = next(int(line.split()[0], 16) for line in lines if line.endswith(' ' + symbol))
system_wake = args.probe == 'system-wake'
complete = {'docked': 0x43484732, 'case-uart': 0x504f4732, 'case-uart-reply': 0x504f4732, 'wake': 0x57534c32, 'system-wake': 0x53595734, 'ambient': 0x414c0000 | args.ambient_tag, 'pdm': 0x50444d32, 'codec': 0x47584332, 'codec-i2s': 0x47584332, 'codec-i2s-dma': 0x47584332, 'codec-i2s-lc3': 0x47584332, 'lc3': 0x4c433332}[args.probe]
report_size = {'docked': 64, 'case-uart': 424, 'case-uart-reply': 424, 'wake': 56, 'system-wake': 128, 'ambient': 44, 'pdm': 920, 'codec': 56, 'codec-i2s': 1992, 'codec-i2s-dma': 492 if args.i2s_long_dma else 472, 'codec-i2s-lc3': 728 if args.i2s_long_dma else 696, 'lc3': 236}[args.probe]
case = read_post_reset_case_telemetry(port, attempts=1)
if case['case_version'] != '1.2.57' or not (case['left_present'] and case['right_present']):
    raise SystemExit('Case 1.2.57 and both seated temples are required')

boot = link.CaseLink(port, audit / 'boot', args.side, stream_transactions=True)
with boot:
    helper = recovery.Recovery(recovery.Client(boot.exchange), programs)
    try:
        if helper.read(recovery.UPDATE_FLAG, 4) != b'\xff' * 4:
            raise RuntimeError('Stock OTA pending')
        if args.installed_image or case_uart:
            verify_trial_140(helper, *installed_identity)
            boot.report[f'{args.probe}_installed_application_verified'] = True
        if system_wake or audio_probe or case_uart:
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
if audio_probe:
    case = read_post_reset_case_telemetry(port, attempts=1)
    if case['case_version'] != '1.2.57' or not case[f'{args.side}_present']:
        raise SystemExit('Case version or temple contact changed during the audio probe')

readback = link.CaseLink(port, audit / 'readback', args.side, stream_transactions=True)
with readback:
    helper = recovery.Recovery(recovery.Client(readback.exchange), programs)
    try:
        if audio_probe:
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
        elif case_uart:
            data = struct.unpack_from('<64H', payload, 16)[:samples]
            ticks = struct.unpack_from('<64I', payload, 144)[:samples]
            polls = 0
            for index in range(len(data) - 6):
                frame = data[index:index + 7]
                if (frame[:4] == (0x13, 0, int(args.side == 'right'), 1) and max(frame) <= 255
                        and (frame[4] & 0x7f) <= 100 and frame[5] in (1, 2)
                        and frame[6] == ((0x7d + len(frame) + sum(frame[:-1])) & 0xff)
                        and ticks[index + 6] - ticks[index] <= 8):
                    polls += 1
            replies, mv, percent, complete_charge, tx_errors, current = struct.unpack_from('<5Ii', payload, 400)
            record.update(board=f'{context:08x}', fresh=payload != previous_report,
                          valid_status_polls=polls, rx=list(zip(ticks, data)),
                          replies=replies, battery_mv=mv, battery_percent=percent,
                          charge_complete=complete_charge, current_ma=current, tx_errors=tx_errors)
            readback.report['case_uart'] = record
            print(f'{args.side}: received {samples} bytes, {polls} valid case polls, {replies} replies.',
                  flush=True)
        elif ambient:
            original, active, restored, *raw = struct.unpack_from('<3I8H', payload, 16)
            raw = raw[:samples]
            record.update(identity=f'{context:08x}', original_config=f'{original:04x}', active_config=f'{active:04x}',
                          restored_config=f'{restored:04x}',
                          raw=raw, centilux=[(sample & 0xfff) << (sample >> 12) for sample in raw])
            readback.report['ambient_light'] = record
        elif args.probe == 'lc3':
            record.update(frame_ticks=struct.unpack_from('<5I', payload, 16), boot_report=boot_report)
            encoded = payload[36:]
            readback.report['lc3'] = record
        elif args.probe in ('codec', 'codec-i2s', 'codec-i2s-dma', 'codec-i2s-lc3'):
            device_status, uart_status = struct.unpack_from('<2I', payload, 16)
            reply = payload[24:24 + min(samples, 32)]
            body = reply[14:]
            valid = (len(reply) >= 18 and reply[:6] == b'BUXX\x02\x02'
                     and reply[7] in (0, 1) and len(body) == int.from_bytes(reply[8:10], 'little')
                     and zlib.crc32(reply[:10]) == int.from_bytes(reply[10:14], 'little'))
            if valid and reply[7]:
                valid = len(body) == 8 and zlib.crc32(body[:-4]) == int.from_bytes(body[-4:], 'little')
            record.update(boot_report=boot_report, fresh=payload != previous_report,
                          device_status=device_status, uart_status=uart_status,
                          reply=reply.hex(), version=list(reply[14:18]) if valid else None)
            if args.probe == 'codec-i2s':
                opened, started, stopped, closed, status, windows = struct.unpack_from('<6I', payload, 56)
                channels = [[], []]
                coefficients = [value / 16384 for value in struct.unpack_from('<2i', payload, 1976)]
                for index, (count, low, high, *states) in enumerate(struct.iter_unpack('<I6i', payload[80:1872])):
                    amplitudes = [
                        round(2 * math.sqrt(max(0, last * last + prev * prev - coeff * last * prev))
                              / max(count, 1), 2)
                        for coeff, last, prev in zip(coefficients, states[::2], states[1::2])
                    ]
                    if index // 2 < windows:
                        channels[index % 2].append(dict(samples=count, minimum=low, maximum=high,
                                                       tones=amplitudes))
                stopped_samples, ws_edges = struct.unpack_from('<2I', payload, 1968)
                tone_pickup = []
                for channel in channels:
                    if len(channel) < 2:
                        tone_pickup.append(False)
                        continue
                    values = [[window['tones'][tone] for window in channel[1:]] for tone in range(2)]
                    peaks = [max((amplitude, index) for index, amplitude in enumerate(band))
                             for band in values]
                    separated = 6 <= peaks[1][1] - peaks[0][1] <= 10
                    above_floor = all(peak > max(5, 5 * median(band))
                                      for (peak, _), band in zip(peaks, values))
                    tone_pickup.append(separated and above_floor)
                if args.i2s_word_stream:
                    record['unused_channel_samples'] = sum(w['samples'] for w in channels[1])
                    channels, tone_pickup = channels[:1], tone_pickup[:1]
                record.update(tone_pickup=tone_pickup, low_half_extrema=struct.unpack_from('<2i', payload, 1984),
                              stopped_samples=stopped_samples, ws_rising_edges=ws_edges,
                              dmic_open=bool(opened), i2s_start=bool(started), i2s_stop=bool(stopped),
                              dmic_close=bool(closed), i2s_status=status, channels=channels,
                              command_replies=[payload[i:i + 24].hex() for i in range(1872, 1968, 24)])
            if args.probe in ('codec-i2s-dma', 'codec-i2s-lc3'):
                opened, started, stopped, closed, status, completed = struct.unpack_from('<6I', payload, 56)
                dma = []
                for ticks, frames, dma_status, irq, words, *values in struct.iter_unpack('<5I12i', payload[80:352]):
                    dma.append(dict(elapsed_ticks=ticks, ws_rising_edges=frames, dma_status=dma_status,
                                    irq_status=irq, written_words=words, high_half_extrema=values[8:10],
                                    low_half_extrema=values[10:12]))
                record.update(dmic_open=bool(opened), i2s_start=bool(started), i2s_stop=bool(stopped),
                              dmic_close=bool(closed), i2s_status=status, dma=dma[:completed],
                              stopped_samples=struct.unpack_from('<I', payload, 448)[0])
            if args.i2s_long_dma:
                keys = ('words', 'short_blocks', 'last_completion_ticks', 'stall_ticks', 'stall_ws_edges')
                record['long_dma'] = dict(zip(keys, struct.unpack_from('<5I', payload, 472)))
                record['long_dma']['blocks'] = completed
                del record['dma']
            if args.probe == 'codec-i2s-lc3':
                lc3_offset = 492 if args.i2s_long_dma else 472
                frames, *frame_ticks = struct.unpack_from('<6I', payload, lc3_offset)
                record.update(encoded_frames=frames, frame_ticks=frame_ticks)
                encoded = payload[lc3_offset + 24:lc3_offset + 224]
                if args.i2s_long_dma:
                    keys = ('total_encoded_frames', 'max_encode_ticks', 'encode_errors')
                    record.update(zip(keys, struct.unpack_from('<3I', payload, lc3_offset + 224)))
            readback.report['codec'] = record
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
decode_lc3 = (args.probe == 'lc3' and samples == 5
              or args.probe == 'codec-i2s-lc3' and record['encoded_frames'] == 5)
if decode_lc3 and magic == complete and error == 0:
    library = ctypes.CDLL('liblc3.so.1')
    library.lc3_decoder_size.argtypes = [ctypes.c_int, ctypes.c_int]
    library.lc3_decoder_size.restype = ctypes.c_uint
    library.lc3_setup_decoder.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
    library.lc3_setup_decoder.restype = ctypes.c_void_p
    library.lc3_decode.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int,
                                  ctypes.c_int, ctypes.c_void_p, ctypes.c_int]
    library.lc3_decode.restype = ctypes.c_int
    state = ctypes.create_string_buffer(library.lc3_decoder_size(10000, 16000))
    decoder = library.lc3_setup_decoder(10000, 16000, 16000, state)
    pcm = (ctypes.c_int16 * 160)()
    decoded = []
    if decoder:
        for offset in range(0, len(encoded), 40):
            frame = ctypes.create_string_buffer(encoded[offset:offset + 40])
            if library.lc3_decode(decoder, frame, 40, 0, pcm, 1):
                break
            decoded.extend(pcm)
    settled = decoded[160:]
    energy = sum(value * value for value in settled)
    def energy_at(frequency):
        radians = 2 * math.pi * frequency / 16000
        cosine = sum(value * math.cos(radians * i) for i, value in enumerate(settled))
        sine = sum(value * math.sin(radians * i) for i, value in enumerate(settled))
        return 2 * (cosine**2 + sine**2) / max(1, len(settled) * energy)

    fraction, peak_hz = max((energy_at(frequency), frequency) for frequency in range(980, 1021))
    record.update(decoded_samples=len(decoded), encoded_sha256=sha(encoded),
                  tone_energy_fraction=round(fraction, 4), tone_peak_hz=peak_hz,
                  decoded_peak_pcm=max((abs(value) for value in settled), default=0))
    readback.save()
print(json.dumps(record), flush=True)
if docked:
    passed = (magic, context & 0xffff, samples, error) == (complete, 0x0501, 12, 0)
elif case_uart:
    passed = (magic == complete and error == 0 and record['fresh']
              and record['valid_status_polls'] > 0 and record['tx_errors'] == 0
              and (record['replies'] > 0 if case_uart_reply else record['replies'] == 0))
elif ambient:
    passed = (magic, context, samples, error) == (complete, 0x54493001, 8, 0)
elif args.probe == 'lc3':
    passed = ((magic, samples, error) == (complete, 5, 0) and record['decoded_samples'] == 800
              and record['tone_energy_fraction'] >= 0.95 and all(0 < ticks < 328 for ticks in record['frame_ticks']))
elif args.probe in ('codec', 'codec-i2s', 'codec-i2s-dma', 'codec-i2s-lc3'):
    passed = magic == complete and error == 0 and bool(record['version'])
    if args.probe in ('codec-i2s-dma', 'codec-i2s-lc3'):
        passed = (passed and record['fresh'] and record['i2s_start'] and record['i2s_stop']
                  and record['stopped_samples'] == 0)
        if args.i2s_long_dma:
            long_dma = record['long_dma']
            passed = passed and long_dma['blocks'] == dma_blocks and long_dma['words'] == 800 * dma_blocks
        else:
            passed = passed and len(record['dma']) == dma_blocks and all(block['written_words'] == 800 and block['irq_status'] & 0x10
                          for block in record['dma'])
    if args.probe == 'codec-i2s-lc3':
        passed = (passed and bool(args.tone_file) and playback_ok and record['encoded_frames'] == 5
                  and record.get('decoded_samples') == 800 and record['tone_energy_fraction'] >= 0.8
                  and record['decoded_peak_pcm'] > 500 and all(0 < ticks < 328 for ticks in record['frame_ticks']))
        if args.i2s_long_dma:
            passed = (passed and record['total_encoded_frames'] == 5 * dma_blocks
                      and record['encode_errors'] == 0 and 0 < record['max_encode_ticks'] < 328)
    if args.probe == 'codec-i2s':
        passed = passed and playback_ok and all(record[key] for key in
                                                ('dmic_open', 'i2s_start', 'i2s_stop')) and record['stopped_samples'] == 0 and record['fresh']
        passed = passed and all(len(channel) == 32 and all(w['samples'] for w in channel)
                                for channel in record['channels'])
        if args.i2s_word_stream:
            passed = passed and record['unused_channel_samples'] == 0
        if args.tone_file:
            passed = passed and all(record['tone_pickup'])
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
