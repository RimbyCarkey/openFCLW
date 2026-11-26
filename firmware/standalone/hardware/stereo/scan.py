import asyncio
import json
from pathlib import Path
import struct
import sys
import time

from bleak import BleakScanner

from fixture import manifest

out = Path(sys.argv[1])
trial = manifest(out)
roles = {}
for side, address in trial['addresses'].items():
    suffix = address.replace(':', '')[-6:]
    roles[address] = (side, f"Even G2_0_{side[0].upper()}_{suffix}", bytes.fromhex(address.replace(':', ''))[::-1])
serial = trial['serial'].encode('ascii')
seen = {}
overlapping = False
live_trial = trial.get('live_log')
last_sample = {}


def log_sample(adv):
    data = adv.manufacturer_data.get(0x5245, b'')
    if trial.get('panel_timing') and len(data) == 27 and data[:5] == b'FCPNL' and data[5] == live_trial:
        side = {ord('L'): 'left', ord('R'): 'right'}.get(data[6])
        if side and last_sample.get(side) != data:
            last_sample[side] = data
            fields = ('power', 'black_commit', 'offset_sweep', 'frame_commit', 'total')
            ticks = dict(zip(fields, struct.unpack('<5I', data[7:])))
            sample = dict(side=side, ticks=ticks, received_unix_ns=time.time_ns())
            with (out / 'panel-timing.jsonl').open('a') as log:
                log.write(json.dumps(sample) + '\n')
            print(f'{side}: first cold panel timing captured.', flush=True)
        return
    if len(data) not in (15, 20, 27) or data[:5] != b'FCLOG' or data[5] != live_trial:
        return
    side = {ord('L'): 'left', ord('R'): 'right'}.get(data[6])
    if not side or last_sample.get(side) == data:
        return
    last_sample[side] = data
    tick, error, links, disconnects, presents, cutoff = struct.unpack('<HBBBHB', data[7:15])
    sample = dict(side=side, tick=tick, error=error, links=links, disconnects=disconnects,
                  presents=presents, cutoff=bool(cutoff), received_unix_ns=time.time_ns())
    if len(data) >= 20:
        sample['pmic_valid'] = data[15] == 1
        if sample['pmic_valid']:
            sample['pmic'] = dict(zip(('vbus', 'charge_state', 'charge_error', 'charge_error_sensor'), data[16:20]))
    if len(data) == 27:
        events, flags, handle, packet_count, last_event = struct.unpack('<BBHHB', data[20:])
        sample['undock'] = dict(pmic_valid=bool(flags & 1), vbus_events=events,
                                vbus_present=bool(flags & 32), removal_event_seen=bool(flags & 16),
                                vbus_fall_seen=bool(flags & 64), radio_ready=bool(flags & 2),
                                h4_buffered=bool(flags & 4), transport_ready=bool(flags & 8),
                                phone_handle=handle, hci_packets_low16=packet_count, last_hci_event=last_event)
    with (out / 'temple-live.jsonl').open('a') as log:
        log.write(json.dumps(sample) + '\n')
    if cutoff:
        print(f'{side}: firmware cutoff at tick {tick}.', flush=True)


def collect(device, adv):
    global overlapping
    if live_trial is not None:
        log_sample(adv)
    match = [(side, address, name) for address, (side, name, wire) in roles.items()
             if adv.local_name == name and adv.manufacturer_data.get(0x5245) == serial + wire + b'\x01']
    if len(match) != 1:
        return
    side, address, name = match[0]
    if sys.platform.startswith('linux') and device.address.upper() != address:
        return
    now = time.monotonic()
    seen[side] = dict(name=name, address=address, host_identifier=device.address, timestamp=now, rssi_dbm=adv.rssi)
    if len(seen) != 2 or abs(seen['left']['timestamp'] - seen['right']['timestamp']) > 3:
        return
    (out / 'overlap.json').write_text(json.dumps(seen, indent=2) + '\n')
    if not overlapping:
        overlapping = True
        print('Both standalone advertisements heard within three seconds.', flush=True)


async def scan():
    options = {'bluez': {'filters': {'DuplicateData': True}}} if sys.platform.startswith('linux') else {}
    async with BleakScanner(detection_callback=collect, **options):
        (out / 'scanner.ready').touch()
        deadline = time.monotonic() + 260
        while not (out / 'scanner.done').is_file() and (live_trial is not None or time.monotonic() < deadline):
            await asyncio.sleep(0.5)
    (out / 'last-advertisements.json').write_text(json.dumps(seen, indent=2) + '\n')


asyncio.run(scan())
