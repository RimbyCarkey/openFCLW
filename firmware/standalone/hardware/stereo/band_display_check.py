"""Check a Band display wake, then send and verify a known stereo frame."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import time

from fixture import adb, workload_command
from verify_pattern import fnv1a32, signatures

SIDES = {'left', 'right'}
PATTERN = 21
BLACK = f'{fnv1a32(bytes(576 * 288)):08x}'


def expected(action):
    return {side: f'{signatures(action, side)[0]:08x}' for side in sorted(SIDES)}


def wait_frame(root, offset, hashes, action=None, event=None, timeout=20):
    path = root / 'band-display.log'
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if (root / 'phase').read_text().strip() != 'boot':
            raise RuntimeError('RAM trial ended during the display check')
        if not path.is_file():
            time.sleep(0.25)
            continue
        log = path.read_text(errors='replace')[offset:]
        if event:
            marker = log.find(event)
            log = log[marker:] if marker >= 0 else ''
        for match in re.finditer(r'standalone scheduled frame=(\d+) action=(-?\d+)\b', log):
            frame, scheduled_action = map(int, match.groups())
            if action is not None and scheduled_action != action:
                continue
            entries = log[match.start():]
            pixels = dict(re.findall(rf'standalone expected (left|right) ([0-9a-f]{{8}}) frame={frame}\b', entries))
            ages = dict(re.findall(rf'standalone rendered (left|right) frame={frame} at_ms=\d+ age_ms=(\d+)', entries))
            if pixels == hashes and set(ages) == SIDES:
                return {'frame': frame, 'action': scheduled_action, 'expected_pixels_fnv1a32': pixels,
                        'acknowledgment_age_ms': {side: int(age) for side, age in ages.items()}}
        time.sleep(0.25)
    raise RuntimeError('Timed out waiting for the matching bilateral display acknowledgment')


def send(command):
    subprocess.run(workload_command(), input=(command + '\n').encode(), check=True, timeout=10)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trial', type=Path)
    parser.add_argument('--simulate', action='store_true', help='Inject the lab Band gesture fixture')
    args = parser.parse_args()
    root = args.trial
    path = root / 'band-display.log'
    with path.open('x') as output:
        logcat = subprocess.Popen([*adb(), 'logcat', '-v', 'epoch', '-T', '1', 'FaceclawComm:I',
                                   'FaceclawBandLab:I', '*:S'], stdout=output)
        try:
            # Prime a deterministic retained frame even if the user changed
            # focus while preparing the Band. This action differs from startup.
            send('burst 2 2')
            wait_frame(root, 0, expected(2), action=2)
            offset = len(path.read_text(errors='replace'))
            # This changes the shell display state. The lab runner disables
            # EvenHub suspension when the screen is off.
            send('watch-sleep')
            blank = wait_frame(root, offset, dict.fromkeys(SIDES, BLACK))
            offset = len(path.read_text(errors='replace'))
            if args.simulate:
                gesture_source = 'fixture'
                send('band-double-tap')
            else:
                gesture_source = 'device'
                print('Both lenses acknowledged black. Double-tap the index finger to the thumb once.', flush=True)
            wake = wait_frame(root, offset, expected(2),
                              event=f'source={gesture_source} gesture=double-tap finger=0', timeout=45)
            offset = len(path.read_text(errors='replace'))
            send(f'burst {PATTERN} {PATTERN}')
            frame = wait_frame(root, offset, expected(PATTERN), action=PATTERN)
            print('Both lenses acknowledged the new pattern. Check both lenses for edge static.', flush=True)
            result = {'blank': blank, 'band_gesture': 'index double-tap', 'gesture_source': gesture_source,
                      'wake': wake, 'known_pattern': frame, 'wearer_check': 'pending'}
            (root / 'band-display-check.json').write_text(json.dumps(result, indent=2) + '\n')
        finally:
            logcat.terminate()
            logcat.wait(timeout=10)


if __name__ == '__main__':
    main()
