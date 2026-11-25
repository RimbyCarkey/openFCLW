"""Check app-driven blank and unblank after the confirmed stereo recovery."""
import json
from pathlib import Path
import re
import subprocess
import sys
import time

from verify_pattern import fnv1a32, signatures

from fixture import workload_command

root = Path(sys.argv[1])
phone_log = root / 'q25-session.log'
control = workload_command()

def check_action(command, action):
    start = len(phone_log.read_text(errors='replace'))
    subprocess.run(control, input=(command + '\n').encode(), check=True, timeout=10)
    deadline = time.monotonic() + 18
    while time.monotonic() < deadline:
        if (root / 'phase').read_text().strip() != 'boot':
            raise SystemExit(f'RAM session ended during {command} check')
        log = phone_log.read_text(errors='replace')[start:]
        marker = re.search(rf'standalone scheduled frame=(\d+) action={action}\b', log)
        if marker:
            frame = marker[1]
            rest = log[marker.start():]
            ages = dict(re.findall(rf'standalone rendered (left|right) frame={frame} at_ms=\d+ age_ms=(\d+)', rest))
            hashes = dict(re.findall(rf'standalone expected (left|right) ([0-9a-f]{{8}}) frame={frame}\b', rest))
            if set(ages) == {'left', 'right'} and set(hashes) == {'left', 'right'}:
                print(f'Both lenses acknowledged {command}, frame {frame}.', flush=True)
                return {'frame': int(frame), 'expected_pixels_fnv1a32': hashes,
                        'acknowledgment_age_ms': {side: int(age) for side, age in ages.items()}}
        time.sleep(0.25)
    raise SystemExit(f'Timed out waiting for both {command} acknowledgments')

blank = check_action('blank', -1)
black = f'{fnv1a32(bytes(576 * 288)):08x}'
assert set(blank['expected_pixels_fnv1a32'].values()) == {black}
time.sleep(2)
wake = check_action('wake', -2)
assert wake['expected_pixels_fnv1a32'] == {side: f'{signatures(2, side)[0]:08x}' for side in ('left', 'right')}
(root / 'blank-wake.json').write_text(json.dumps({'blank': blank, 'wake': wake}, indent=2) + '\n')
