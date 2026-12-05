import argparse
from itertools import groupby
import json
import os
from pathlib import Path
import struct
import zlib

from g2_case_pogo_flasher import read_post_reset_case_telemetry
from g2patch import link, recovery

from fixture import manifest, read_bond_store_report, read_case_uart_report
from install import BOOT_SHA, REV45_SHA, BOND_START, BOND_SIZE, APPLICATION_PREFIX_SIZE, trial_140_identity, verify_trial_140
from observed_case import REPO, prepare, sha

parser = argparse.ArgumentParser(description='Run a selected stereo RAM boot or readback')
parser.add_argument('output', type=Path)
installed = parser.add_mutually_exclusive_group()
installed.add_argument('--installed-image', type=Path, help='Pinned Trial 140 image for the selected temple')
installed.add_argument('--installed-cache-baseline', type=Path,
                       help='Verified installed M23 pair directory for a scene-cache RAM trial')
installed.add_argument('--installed-development-baseline', type=Path,
                       help='Explicit installed development pair manifest for a bond-seeded RAM trial')
installed.add_argument('--rev45-image', type=Path, help='Pinned full Rev 45 application')
args = parser.parse_args()
out = args.output.resolve()
port = os.environ['FACECLAW_CASE_PORT']
case = read_post_reset_case_telemetry(port, attempts=1)
if case['case_version'] != '1.2.57' or not (case['left_present'] and case['right_present']):
    raise RuntimeError('Case version or seating preflight failed')
bridge = prepare(Path(os.environ['FACECLAW_WEBFLASHER']).resolve(), out)
link.load_case_image = lambda: bridge
programs = {name: recovery.load_program(name) for name in ('ramload', 'dump', 'checksum')}
for name, expected in {'ramload': 'a32357edeb5cd94de21bc8f7755655feeb8e779426af2b4da0455cfd04f083b2', 'dump': '7577fe8aba5540204ec59b237d2b1a297f23e3613038be36c26d6eac18b68e61', 'checksum': '4bbd4bfbd4f403b9da4967da4a88b23d61f99f00e523cd527262ce10347fc4ac'}.items():
    if sha(programs[name]) != expected:
        raise RuntimeError(f'Unexpected {name} RAM program')
side = out.name
trial = manifest(out.parent)
validate_installed = trial.get('audio_mtu_verified_boot', False)
if validate_installed != bool(args.installed_image or args.rev45_image):
    parser.error('The verified audio RAM trial requires --installed-image or --rev45-image')
if args.installed_development_baseline:
    baseline = manifest(args.installed_development_baseline)
    candidate = (args.installed_development_baseline / side / 'faceclaw.bin').read_bytes()
    bootloader = Path('build/bootloader.bin').read_bytes()
    if (not trial.get('seed_ram_bonds') or trial.get('application_base') is not None
            or baseline.get('application_base') != recovery.APP_BASE
            or baseline.get('bond_mram') != {'start': BOND_START, 'length': BOND_SIZE}
            or not baseline.get('power_cycle_bonds_persist')
            or baseline.get('addresses') != trial.get('addresses')
            or baseline.get('serial') != trial.get('serial')
            or len(candidate) != APPLICATION_PREFIX_SIZE or any(candidate[-BOND_SIZE:])
            or sha(candidate) != baseline['images'][side] or sha(bootloader) != BOOT_SHA):
        raise RuntimeError('Unexpected installed development application, identity, journal, or bootloader')
    installed_identity = (bootloader, candidate[:-BOND_SIZE])
if args.installed_cache_baseline:
    if not trial.get('seed_ram_bonds') or trial.get('application_base') is not None:
        parser.error('The installed cache baseline requires a bond-seeded RAM image')
    receipt = json.loads((REPO / 'evidence/m23-installed-case-responder-dec03.json').read_text())
    candidate = (args.installed_cache_baseline / side / 'faceclaw.bin').read_bytes()
    bootloader = Path('build/bootloader.bin').read_bytes()
    expected = receipt['install']['temples'][side]['application_sha256']
    if sha(candidate) != expected or sha(bootloader) != BOOT_SHA:
        raise RuntimeError('Unexpected installed M23 application or bootloader')
    journal_size = receipt['install']['bond_journal_bytes_within_prefix']
    installed_identity = (bootloader, candidate[:-journal_size])
if args.rev45_image and trial.get('seed_ram_bonds'):
    parser.error('A Rev 45 boot requires fresh RAM bonds')
if args.installed_image:
    installed_identity = trial_140_identity(side, args.installed_image)
elif args.rev45_image:
    rev45 = recovery.application(args.rev45_image.read_bytes())
    bootloader = Path('build/bootloader.bin').read_bytes()
    if sha(rev45) != REV45_SHA or sha(bootloader) != BOOT_SHA:
        raise RuntimeError('Pinned Rev 45 application or recovery bootloader hash mismatch')
    installed_identity = (bootloader, rev45)
digest = trial['images'][side]
symbols = json.loads((out / 'symbols.json').read_text())
image = (out / 'faceclaw.bin').read_bytes()
if sha(image) != digest:
    raise RuntimeError('Image differs from the local build manifest')
padded = image + bytes(-len(image) % 16)
address, report_address = 0x1000, symbols["report"]
recovery.check_boot_vectors(address, image)
phase = (out.parent / 'phase').read_text().strip()
if phase not in ('boot', 'readback'):
    raise RuntimeError('Unknown test phase')
session = link.CaseLink(port, out / phase, side, stream_transactions=True)
with session:
    helper = recovery.Recovery(recovery.Client(session.exchange), programs)
    try:
        if helper.read(recovery.UPDATE_FLAG, 4) != b"\xff" * 4:
            raise RuntimeError('A stock OTA is pending')
        if args.installed_cache_baseline or args.installed_development_baseline:
            bootloader, immutable = installed_identity
            if (helper.checksum(0x410000, len(bootloader)) != zlib.crc32(bootloader)
                    or helper.checksum(recovery.APP_BASE, len(immutable)) != zlib.crc32(immutable)):
                raise RuntimeError('Installed M23 firmware mismatch')
            session.report['installed_identity_verified'] = True
        if phase == 'boot':
            if validate_installed:
                verify_trial_140(helper, *installed_identity)
                session.report['installed_identity_verified'] = True
            session.report["before_startup"] = helper.read(report_address, 16).hex()
            helper.check_api('ramload')
            helper.load_ram(address, padded)
            crc = zlib.crc32(padded)
            if helper.checksum(address, len(padded)) != crc:
                raise RuntimeError('ITCM checksum mismatch')
            session.report.update(image_sha256=digest, image_crc32=f'{crc:08x}', image_verified=True)
            helper.select_boot(address, session.report)
        else:
            fields = {'report': 4, 'transport_report': 7, 'physical_links': 1,
                      'physical_disconnects': 1, 'ble_startup_step': 1,
                      'physical_connection_event': 4, 'physical_bonds': 1, 'physical_reencrypted': 1,
                      'present_diagnostics': 8, 'last_present_rows': 1, 'forced_disconnect_attempts': 1, 'physical_acks': 1, 'physical_present_acks': 1, 'physical_visible_checksum': 1, 'physical_acl_event': 3,
                      'cordio_crypto_observation': 5, 'panel_report': 8, 'panel_wire_status': 4}
            if 'physical_ambient_display_report' in symbols and 'physical_links' not in symbols:
                fields = {name: fields[name] for name in
                          ('report', 'transport_report', 'panel_report', 'panel_wire_status')}
            if 'physical_board_adc_report' in symbols:
                fields['physical_board_adc_report'] = 4
            if 'physical_audio_mtu_report' in symbols:
                fields['physical_audio_mtu_report'] = 2
            if 'physical_audio_replay_report' in symbols:
                fields['physical_audio_replay_report'] = 3
            if 'physical_live_mic_report' in symbols:
                fields['physical_live_mic_report'] = 13
                fields['physical_live_mic_sent'] = 1
            if 'physical_live_mic_close_report' in symbols:
                fields['physical_live_mic_close_report'] = 5
            if 'physical_live_mic_open_trace' in symbols:
                fields['physical_live_mic_open_trace'] = 24
            if 'physical_audio_credit_skips' in symbols:
                fields['physical_audio_credit_skips'] = 1
            if 'hack_lab_report' in symbols:
                fields['hack_lab_report'] = 6
            if 'panel_initial_luminance' in symbols:
                fields['panel_initial_luminance'] = 1
            if 'physical_ambient_luminance_readbacks' in symbols:
                fields['physical_ambient_luminance_readbacks'] = 12
            if 'panel_drive_probe' in symbols:
                fields['panel_drive_probe'] = 6
            if 'panel_startup_black_report' in symbols:
                fields['panel_startup_black_report'] = 2
            if 'panel_timing_ticks' in symbols:
                fields['panel_timing_ticks'] = 5
            if 'physical_battery_report' in symbols:
                fields['physical_battery_report'] = 7
            if 'physical_connected_wake_fallback_report' in symbols:
                fields['physical_connected_wake_fallback_report'] = 6
            if 'physical_wake_word_report' in symbols:
                fields['physical_wake_word_report'] = 8
            if 'physical_touch_report' in symbols:
                fields.update(physical_touch_report=3, touch_frames_read=1,
                              touch_invalid_frames=1, touch_last_result=1)
            if 'physical_touch_local_picture' in symbols:
                fields['physical_touch_local_picture'] = 1
            if 'physical_local_wake_report' in symbols:
                fields['physical_local_wake_report'] = 5
            if 'physical_local_panel_power_report' in symbols:
                fields['physical_local_panel_power_report'] = 4
            if 'physical_touch_sleep_report' in symbols:
                fields['physical_touch_sleep_report'] = 15
            if 'physical_peer_sleep_report' in symbols:
                fields['physical_peer_sleep_report'] = 9
            if 'physical_system_sleep_report' in symbols:
                fields['physical_system_sleep_report'] = 7
            if 'physical_peer_touch_overflows' in symbols:
                fields['physical_peer_touch_overflows'] = 1
            results = {key: list(struct.unpack(f'<{count}I', helper.read(symbols[key], count * 4)))
                       for key, count in fields.items()}
            if trial.get('stack_watermark'):
                bottom, top = symbols['bss_end'], symbols['stack_top']
                if not (0x20078000 <= bottom < top == 0x2007cc00 and bottom % 4 == 0):
                    raise RuntimeError('Invalid RAM trial stack bounds')
                marker = struct.pack('<I', 0xa55aa55a)
                stack = b''.join(helper.read(address, min(240, top - address))
                                 for address in range(bottom, top, 240))
                intact = next((offset for offset in range(0, len(stack), 4)
                               if stack[offset:offset + 4] != marker), len(stack))
                valid = results['report'][0] == 0x46434c57 and 0 < intact < len(stack)
                results['stack_watermark'] = {
                    'valid': valid,
                    'stack_capacity_bytes': len(stack),
                    'untouched_prefix_bytes': intact if valid else None,
                    'stack_touched_lower_bound_bytes': len(stack) - intact if valid else None,
                    'static_ram_bytes': symbols['static_ram_bytes'],
                }
            if 'physical_audio_tx_trace' in symbols:
                trace = symbols['physical_audio_tx_trace']
                names = ('count', 'omitted', 'outstanding', 'max_outstanding', 'unmatched_credits',
                         'submitted', 'completed')
                header = dict(zip(names, struct.unpack('<7I', helper.read(trace, 28))))
                count = header['count']
                if count > 176:
                    raise RuntimeError('Invalid audio TX trace count')
                entries = symbols['physical_audio_tx_entries']
                events = b''.join(helper.read(entries + start * 8, min(30, count - start) * 8)
                                  for start in range(0, count, 30))
                header['events'] = [
                    dict(tick=tick, outstanding=pending, elapsed_ticks=elapsed, value=value,
                         kind=kind_and_retries >> 5, zero_writes=kind_and_retries & 31)
                    for tick, pending, elapsed, value, kind_and_retries in struct.iter_unpack('<IBBBB', events)
                ]
                if any(not 1 <= entry['kind'] <= 6 for entry in header['events']):
                    raise RuntimeError('Audio TX trace entries were not retained')
                results['audio_tx_trace'] = header
            if 'physical_connected_sleep_report' in symbols:
                keys = ('attempts', 'core_returns', 'system_returns', 'timer_returns',
                        'radio_ready_returns', 'elapsed_ticks', 'longest_ticks', 'last_power',
                        'fault', 'at_head_up', 'at_present')
                if manifest(out.parent).get('connected_sleep_report_version') == 2:
                    keys += ('otp_guard_hits', 'first_guard_attempt', 'first_guard_flags',
                             'first_guard_enable', 'first_guard_power', 'first_guard_otp_status',
                             'otp_gated_core_returns', 'otp_retained_core_returns')
                raw = helper.read(symbols['physical_connected_sleep_report'], len(keys) * 4)
                results['connected_sleep'] = dict(zip(keys, struct.unpack(f'<{len(keys)}I', raw)))
            if 'physical_imu_report' in symbols:
                address = symbols['physical_imu_report']
                keys = ('marker','stage','identity','iom_status','reads','errors','count',
                        'original_power','original_config','restored')
                if manifest(out.parent).get('head_up_axis'):
                    keys += ('head_up', 'head_down')
                header_bytes = len(keys) * 4
                imu = dict(zip(keys, struct.unpack(f'<{len(keys)}I', helper.read(address, header_bytes))))
                count = min(imu['count'], 96)
                raw = b''.join(helper.read(address + header_bytes + start * 8, min(24, count - start) * 8)
                               for start in range(0, count, 24))
                slots = list(struct.iter_unpack('<Hhhh', raw))
                imu['samples'] = [list(slots[i % 96]) for i in range(imu['count'] - count, imu['count'])]
                results['imu'] = imu
            if 'physical_ambient_display_report' in symbols:
                address = symbols['physical_ambient_display_report']
                names = ('marker', 'fault', 'identity', 'samples', 'min_centilux', 'max_centilux',
                         'peer_packets', 'commits', 'original_config', 'restored_config')
                ambient = dict(zip(names, struct.unpack('<10I', helper.read(address, 40))))
                count = min(ambient['commits'], 12)
                ambient['events'] = [dict(zip(('crystal_tick', 'level', 'signature', 'relay_ticks'), row))
                                     for row in struct.iter_unpack('<4I', helper.read(address + 40, count * 16))]
                results['ambient_display'] = ambient
            if 'physical_ambient_sync_report' in symbols:
                address = symbols['physical_ambient_sync_report']
                count, = struct.unpack('<I', helper.read(address, 4))
                names = ('sequence', 'level', 'deadline', 'issued', 'completed',
                         'offset_low', 'offset_high', 'offset_used')
                events = []
                for index in range(min(count, 12)):
                    row = struct.unpack('<5I3i', helper.read(address + 4 + index * 32, 32))
                    events.append(dict(zip(names, row)))
                results['ambient_sync'] = {'count': count, 'events': events}
            if 'physical_peer_sleep_events' in symbols:
                address = symbols['physical_peer_sleep_events']
                count, = struct.unpack('<I', helper.read(address, 4))
                capacity = 48
                retained = min(count, capacity)
                data = b''.join(helper.read(address + 4 + start * 8, min(24, retained - start) * 8)
                                for start in range(0, retained, 24))
                slots = list(struct.iter_unpack('<II', data))
                stages = ('rx_edge', 'gesture', 'request', 'ack', 'dark')
                events = [{'crystal_ticks': slots[index % capacity][0],
                           'stage': stages[slots[index % capacity][1] >> 16],
                           'request_id': slots[index % capacity][1] & 255,
                           'after_gpio2': bool(slots[index % capacity][1] & 256)}
                          for index in range(count - retained, count)]
                results['peer_sleep_events'] = {'count': count, 'events': events}
            if 'physical_peer_uart_trace' in symbols:
                address = symbols['physical_peer_uart_trace']
                stages = ('tx_byte', 'tx_timeout', 'rx_byte', 'rx_error', 'rx_sync_reject', 'rx_kind_reject',
                          'rx_crc_reject', 'rx_frame', 'rx_discard', 'foreground_route', 'ble_notify_result')
                names = ('flags', 'integer_divisor', 'fractional_divisor', 'line_control', 'control', 'dma_control')
                count, *header = struct.unpack('<18I', helper.read(address, 72))
                capacity = 64
                retained = min(count, capacity)
                data = b''.join(helper.read(address + 72 + start * 8, min(24, retained - start) * 8)
                                for start in range(0, retained, 24))
                slots = list(struct.iter_unpack('<II', data))
                events = [{'at_ms': slots[index % capacity][0], 'stage': stages[slots[index % capacity][1] >> 24],
                           'value': slots[index % capacity][1] & 0xffffff}
                          for index in range(count - retained, count)]
                results['peer_uart_trace'] = {'count': count, 'initial_uart': dict(zip(names, header[:6])),
                                              'totals': dict(zip(stages, header[6:])), 'events': events}
            if 'physical_peer_uart_pads' in symbols:
                trace_address = symbols['physical_peer_uart_pads']
                count, = struct.unpack('<I', helper.read(trace_address, 4))
                if count not in (0, 22):
                    raise RuntimeError('Unexpected UART0 pad snapshot size')
                raw = helper.read(trace_address + 4, count * 8) if count else b''
                results['peer_uart_pads'] = [{'pin': pin, 'config': config, 'function': config & 0xf,
                                              'input_enabled': bool(config & 0x10)}
                                             for pin, config in struct.iter_unpack('<II', raw)]
            if 'physical_touch_trace' in symbols:
                trace_address = symbols['physical_touch_trace']
                capacity = 16
                irq_count, read_count, present_ms = struct.unpack('<3I', helper.read(trace_address, 12))
                irq_ms = list(struct.unpack('<16I', helper.read(trace_address + 12, 64)))[:min(irq_count, capacity)]
                stages = ('not_recorded', 'pointer_timeout', 'pointer_complete', 'read_timeout',
                          'read_complete', 'decode_rejected', 'decoded', 'rx_fifo_timeout')
                names = ('started_ms', 'pointer_done_ms', 'read_done_ms', 'decoded_ms',
                         'result', 'frame_prefix', 'subtype_mask')
                reads = []
                for index in range(min(read_count, capacity)):
                    raw = helper.read(trace_address + 76 + index * 28, 28)
                    row = dict(zip(names, struct.unpack('<7I', raw)))
                    row['result'] = stages[row['result']] if row['result'] < len(stages) else 'unknown'
                    reads.append(row)
                results['touch_trace'] = {'irq_count': irq_count, 'read_count': read_count,
                                          'first_present_ms': present_ms, 'irq_ms': irq_ms, 'reads': reads}
            if 'physical_touch_gpio_trace' in symbols:
                trace_address = symbols['physical_touch_gpio_trace']
                count, = struct.unpack('<I', helper.read(trace_address, 4))
                stages = ('poll_change', 'configured', 'before_rearm', 'after_rearm',
                          'before_low_reread', 'after_low_reread')
                samples = []
                if count:
                    raw = helper.read(trace_address + 4, min(count, 32) * 12)
                    for at_ms, stage, state in struct.iter_unpack('<3I', raw):
                        samples.append({'at_ms': at_ms, 'stage': stages[stage], 'pin_high': bool(state & 1),
                                        'mask_enabled': bool(state & 2), 'gpio_status': bool(state & 4),
                                        'nvic_pending': bool(state & 8)})
                results['touch_gpio_trace'] = {'count': count, 'samples': samples}
            if 'physical_touch_iom_trace' in symbols:
                trace_address = symbols['physical_touch_iom_trace']
                count, = struct.unpack('<I', helper.read(trace_address, 4))
                stages = ('before_pointer_push', 'after_pointer_push', 'pointer_command',
                          'after_pointer_wait', 'read_command', 'before_word_pop',
                          'receive_wait_timeout', 'after_read_wait', 'after_transfer')
                samples = []
                for start in range(0, min(count, 32), 8):
                    raw = helper.read(trace_address + 4 + start * 28, min(8, min(count, 32) - start) * 28)
                    for at_ms, stage, cmd, cmd_status, fifo, ints, status in struct.iter_unpack('<7I', raw):
                        samples.append({'at_ms': at_ms, 'stage': stages[stage], 'command': cmd,
                                        'command_status': cmd_status, 'fifo': fifo,
                                        'tx_bytes': fifo & 0xff, 'rx_bytes': (fifo >> 16) & 0xff,
                                        'interrupt_status': ints, 'status': status})
                results['touch_iom_trace'] = {'count': count, 'samples': samples}
            if 'physical_touch_bus_trace' in symbols:
                trace_address = symbols['physical_touch_bus_trace']
                count, scl_pad, sda_pad = struct.unpack('<3I', helper.read(trace_address, 12))
                stages = ('before_pointer_command', 'after_pointer_command', 'poll_change', 'after_pointer_wait')
                samples = []
                for start in range(0, min(count, 48), 8):
                    raw = helper.read(trace_address + 12 + start * 24, min(8, min(count, 48) - start) * 24)
                    for stage, poll, lines, cmd_status, ints, status in struct.iter_unpack('<6I', raw):
                        samples.append({'stage': stages[stage], 'poll': poll, 'scl_high': bool(lines & (1 << 15)),
                                        'sda_high': bool(lines & (1 << 16)), 'command_status': cmd_status,
                                        'interrupt_status': ints, 'status': status})
                results['touch_bus_trace'] = {'count': count, 'scl_pad': scl_pad, 'sda_pad': sda_pad,
                                              'samples': samples}
            if 'physical_touch_bus_bits' in symbols:
                trace_address = symbols['physical_touch_bus_bits']
                count, device_address, clock_config = struct.unpack('<3I', helper.read(trace_address, 12))
                count = min(count, 704)
                raw = b''.join(helper.read(trace_address + 12 + start * 2, min(112, count - start) * 2)
                               for start in range(0, count, 112))
                runs = []
                start = 0
                for (sample,), group in groupby(struct.iter_unpack('<H', raw)):
                    length = sum(1 for _ in group)
                    runs.append({'first_sample': start, 'length': length, 'scl_high': bool(sample & 1),
                                 'sda_high': bool(sample & 2), 'interrupt_status': sample >> 2})
                    start += length
                results['touch_bus_bits'] = {'count': count, 'device_address': device_address, 'clock_config': clock_config,
                                             'runs': runs}
            if 'physical_undock_trace' in symbols:
                trace = struct.unpack('<18I', helper.read(symbols['physical_undock_trace'], 72))
                results['undock_trace'] = {'valid': trace[0] == 0x554e4431}
                if results['undock_trace']['valid']:
                    names = ('tick', 'flags', 'vbus', 'vbus_events', 'phone_handle', 'hci_packets',
                             'last_hci_event', 'last_hci_disconnect')
                    results['undock_trace'].update(samples=trace[1], last=dict(zip(names, trace[2:10])),
                                                    first_removal=dict(zip(names, trace[10:])))
            if 'physical_hci_read_trace' in symbols:
                names = ('magic', 'header_reads', 'bad_status', 'empty_header', 'buffer_overflow',
                         'ready_low_after_header', 'fifo_timeout', 'invalid_h4', 'packets',
                         'last_header_tick', 'last_packet_tick', 'last_anomaly_tick', 'last_event',
                         'disconnect_events', 'disconnect_tick', 'disconnect_fields',
                         'advertising_update_completions', 'last_advertising_update_tick')
                words = struct.unpack('<18I', helper.read(symbols['physical_hci_read_trace'], 72))
                results['hci_read_trace'] = dict(zip(names, words))
                results['hci_read_trace']['valid'] = words[0] == 0x48434931
            if 'case_uart_report' in symbols:
                results['case_uart'] = read_case_uart_report(helper, symbols['case_uart_report'])
            timer_fields = ('cordio_tick', 'lease_tick', 'scene_clock_ms')
            if all(field in symbols for field in timer_fields):
                results['timer_progress'] = {
                    field: struct.unpack('<I', helper.read(symbols[field], 4))[0]
                    for field in timer_fields
                }
            if 'physical_loop_trace' in symbols:
                stages = ('not_started', 'top', 'watchdog', 'vbus_read', 'live_log',
                          'ambient', 'idle', 'hci_read', 'hci_dispatch')
                capacity = 8
                header = ('origin', 'active', 'last_stage', 'last_edge', 'last_at', 'vbus_count')
                size = len(header) + 2 * len(stages) + 3 * capacity
                words = struct.unpack(f'<{size}I', helper.read(symbols['physical_loop_trace'], 4 * size))
                trace = dict(zip(header, words))
                start = len(header)
                trace['stages'] = {stage: {'entered': words[start + 2 * i], 'left': words[start + 2 * i + 1]}
                                   for i, stage in enumerate(stages)}
                start += 2 * len(stages)
                trace['last_stage'] = stages[trace['last_stage']]
                count = trace['vbus_count']
                trace['vbus'] = [
                    dict(zip(('at', 'status_and_events', 'h4_packets'),
                             words[start + 3 * (i % capacity):start + 3 * (i % capacity) + 3]))
                    for i in range(max(0, count - capacity), count)
                ]
                results['loop_trace'] = trace
            if 'physical_idle_trace' in symbols:
                stages = ('not_started', 'ready_check', 'ready_trace', 'touch_peer', 'wake_fallback',
                          'pairing', 'crypto', 'session', 'lease', 'blank', 'scene')
                header = ('last_stage', 'last_edge', 'last_at', 'ready_sample_high', 'h4_buffered',
                          'idle_iteration', 'marked_iteration')
                size = len(header) + 2 * len(stages)
                words = struct.unpack(f'<{size}I', helper.read(symbols['physical_idle_trace'], 4 * size))
                trace = dict(zip(header, words))
                trace['last_stage'] = stages[trace['last_stage']]
                start = len(header)
                trace['stages'] = {stage: {'entered': words[start + 2 * i], 'left': words[start + 2 * i + 1]}
                                   for i, stage in enumerate(stages)}
                results['idle_trace'] = trace
            if 'physical_controller_probe' in symbols:
                keys = ('started_at', 'last_poll_at', 'last_poll_ready', 'attempt_at',
                        'ready_before_send', 'send_return', 'sent_at', 'reply_at', 'reply_status')
                raw = helper.read(symbols['physical_controller_probe'], len(keys) * 4)
                results['controller_probe'] = dict(zip(keys, struct.unpack(f'<{len(keys)}I', raw)))
            if trial.get('ready_trace'):
                stages = ('idle', 'gpio_irq', 'spi_begin', 'spi_header', 'spi_payload',
                          'spi_timeout', 'h4_packet', 'spi_bad_header')
                ready_trace = {}
                for role, capacity in (('irq', 24), ('host', 64)):
                    address = symbols[f'physical_ready_{role}_trace']
                    count, crystal, host_tick = struct.unpack('<III', helper.read(address, 12))
                    retained = min(count, capacity)
                    raw = b''.join(
                        helper.read(address + 12 + start * 4, min(48, retained - start) * 4)
                        for start in range(0, retained, 48))
                    entries = list(struct.iter_unpack('<HBB', raw))
                    oldest = (count - retained) % capacity
                    ready_trace[role] = {'count': count, 'last_crystal_tick': crystal,
                                         'last_host_tick': host_tick, 'samples': [
                        {'crystal_tick_div128_low16': tick, 'value': value,
                         'stage': stages[state >> 5],
                         'ready_high': bool(state & 1), 'gpio_latched': bool(state & 2),
                         'gpio_enabled': bool(state & 4), 'nvic_pending': bool(state & 8),
                         'nvic_enabled': bool(state & 16)}
                        for tick, value, state in entries[oldest:] + entries[:oldest]
                    ]}
                results['ready_trace'] = ready_trace
            if 'ram_bond_repair_requests' in symbols:
                results['ram_bond_repair_requests'], = struct.unpack(
                    '<I', helper.read(symbols['ram_bond_repair_requests'], 4))
            if 'bond_store_report' in symbols:
                results['bond_store'] = read_bond_store_report(helper, symbols['bond_store_report'])
            session.report.update(physical_session=results)
            session.save()
            print(f'{side} diagnostics: {json.dumps(results)}', flush=True)
    finally:
        session.continue_boot()
if not session.report.get('route_restored') or (phase == 'boot' and session.report.get('boot_selection') != 'acknowledged'):
    raise RuntimeError('Case route restoration or RAM boot acknowledgement is missing')
session.report['success'] = True
session.save()
print(f'{side}: {phase} confirmed, case restored.', flush=True)
