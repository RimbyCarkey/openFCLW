"""Queue a unique stereo pattern after the forced right-link reconnect."""
import json
from pathlib import Path
import re
import subprocess
import sys
import time

from fixture import workload_command, manifest

root = Path(sys.argv[1])
phone_log = root / 'q25-session.log'
control = workload_command()

right = manifest(root)['addresses']['right']
disconnected = f'address={right} status=19 newState=0'
connected = f'address={right} status=0 newState=2'
auth = 'Got ACK for security auth R'
deadline = time.monotonic() + 265
injected = False
while time.monotonic() < deadline:
    if (root / 'phase').read_text().strip() != 'boot':
        raise SystemExit('RAM session ended before both post-reconnect acknowledgments')
    log = phone_log.read_text(errors='replace')
    after_drop = log.partition(disconnected)[2]
    after_connect = after_drop.partition(connected)[2]
    if after_connect and auth in after_connect and not injected:
        subprocess.run(control, input=b'burst 2 2\n', check=True, timeout=10)
        injected = True
        print('Queued stereo pattern 2 after the right encrypted authentication acknowledgment.', flush=True)
    marker = re.search(r'standalone scheduled frame=(\d+) action=2\b', after_connect)
    if injected and marker:
        frame = marker[1]
        acknowledgments = {
            side: int(age) for side, age in re.findall(
                rf'standalone rendered (left|right) frame={frame} at_ms=\d+ age_ms=(\d+)',
                after_connect[marker.start():])
        }
        if set(acknowledgments) == {'left', 'right'}:
            receipt = {'frame': int(frame), 'action': 2, 'acknowledgment_age_ms': acknowledgments}
            (root / 'post-reconnect-frame.json').write_text(json.dumps(receipt, indent=2) + '\n')
            print(f'Both temples acknowledged post-reconnect frame {frame}.', flush=True)
            break
    time.sleep(0.5)
else:
    raise SystemExit('Timed out waiting for both post-reconnect frame acknowledgments')
