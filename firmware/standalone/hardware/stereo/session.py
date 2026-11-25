"""Run repeated dock cycles and queue prebuilt RAM trials on the physical bench."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import time

from fixture import identity, manifest, workload_command

SIDES = ('left', 'right')
SCRIPT = Path(__file__).with_name('run.sh')


def read_text(path):
    return path.read_text(errors='replace') if path.exists() else ''


def save(root, receipt):
    pending = root / 'session.json.tmp'
    pending.write_text(json.dumps(receipt, indent=2) + '\n')
    pending.replace(root / 'session.json')


def wait_for(test, seconds, process=None):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if process is not None and process.poll() is not None:
            raise RuntimeError(f'Bench runner exited with status {process.returncode}')
        result = test()
        if result:
            return result
        time.sleep(0.5)
    return None


def close_trial(root, already_reading=False):
    # The caller has confirmed seating, or both temples have reported docked VBUS.
    print(f'{root.name}: waiting for bilateral readback and case restore.', flush=True)
    if not already_reading:
        if read_text(root / 'phase').strip() != 'boot':
            raise RuntimeError(f'{root.name}: expected a held RAM session')
        (root / 'viewer.done').touch()
    if not wait_for(lambda: (root / 'scanner.done').exists(), 150):
        raise RuntimeError(f'{root.name}: readback did not finish')
    results = {}
    for side in SIDES:
        report = json.loads((root / side / 'readback' / 'result.json').read_text())
        if not (report['success'] and report['continued'] and report['route_restored']
                and report['case_version'] == '1.2.57' and not report['case_flash_writes']):
            raise RuntimeError(f'{root.name}: {side} case recovery failed')
        results[side] = {
            'case_version': report['case_version'],
            'normal_boot_acknowledged': report['continued'],
            'ram_report_valid': report.get('physical_session', {}).get('report', [0])[0] == 0x46434C57,
        }
    return results


def fresh_power(root, since_ns, docked):
    matches = {side: [] for side in SIDES}
    latest = {}
    for line in read_text(root / 'temple-live.jsonl').splitlines():
        try:
            sample = json.loads(line)
        except json.JSONDecodeError:
            continue  # The scanner may still be appending this line.
        side = sample['side']
        if side not in matches or sample['received_unix_ns'] < since_ns:
            continue
        if sample.get('cutoff'):
            raise RuntimeError(f'{root.name}: {side} reached the image cutoff')
        if not sample.get('pmic_valid'):
            continue
        if sample['undock']['vbus_present'] != docked:
            matches[side].clear()
            latest.pop(side, None)
            continue
        if sample['tick'] not in matches[side]:
            matches[side].append(sample['tick'])
        if len(matches[side]) >= 2:
            latest[side] = {k: sample[k] for k in
                            ('tick', 'received_unix_ns', 'links', 'disconnects', 'presents', 'pmic', 'undock')}
    return latest


def power_step(root, receipt, process, name, docked, seconds, prompt=None):
    since = time.time_ns()
    receipt['pending'] = name
    save(root, receipt)
    confirm = root / f'{name}.confirm'
    if prompt:
        print(f'{root.name} {name}: {prompt} If live confirmation is missing, use {confirm.name}.', flush=True)

    def observed():
        power = fresh_power(root, since, docked)
        if len(power) == 2 or (prompt and confirm.exists() and
                               time.time_ns() >= confirm.stat().st_mtime_ns + 5_000_000_000):
            return {'observed': power, 'wearer_confirmed': confirm.exists()}
        return None

    result = wait_for(observed, seconds, process)
    if result is None:
        result = {'observed': fresh_power(root, since, docked), 'wearer_confirmed': False}
        if prompt:
            receipt['power'][name] = result
            save(root, receipt)
            raise RuntimeError(f'{root.name}: {name} was not confirmed, RAM trial remains held')
    receipt['power'][name] = result
    save(root, receipt)


def bond_states(root):
    log = read_text(root / 'pairing-helper.log')
    return {side: int(state) for side, state in re.findall(r'^(left|right) bond_state=(\d+)', log, re.M)}


def frames_for_action(log, action):
    frames = []
    for chunk in re.split(r'(?=^.*standalone scheduled frame=)', log, flags=re.M):
        match = re.search(r'standalone scheduled frame=(\d+) action=(\d+)', chunk)
        if match and int(match[2]) == action:
            acks = dict(re.findall(rf'standalone rendered (left|right) frame={match[1]} at_ms=\d+ age_ms=(\d+)', chunk))
            stamp = re.match(r'\d\d-\d\d (\d\d:\d\d:\d\d\.\d+)', chunk)
            frames.append({'number': int(match[1]), 'q25_scheduled_time': stamp[1] if stamp else None,
                           'ack_age_ms': {side: int(age) for side, age in acks.items()}})
    return frames


def probe_frame(root, process, name, action, seconds):
    path = root / 'q25-session.log'
    offset = len(read_text(path))
    bonds_before = bond_states(root)
    sent = subprocess.run(workload_command(), input=f'burst {action} {action}\n', text=True,
                          check=False, timeout=10).returncode == 0
    # Keep collecting the full window even when both ACKs arrive immediately.
    wait_for(lambda: False, seconds, process)
    log = read_text(path)
    window = log[offset:]
    return {'stage': name, 'action': action, 'workload_written': sent,
            'scheduled_frames': frames_for_action(window, action), 'q25_log_window_end_offset': len(log),
            'bond_states_before': bonds_before, 'bond_states_after': bond_states(root),
            'frame_ack_timeouts_in_window': window.count('standalone frame ACK timeout')}


def run_trial(root, trial, cycles, observe_seconds, final, prior):
    command = ['bash', str(SCRIPT), str(root), '--hold', '--auto-pair']
    if sys.platform == 'darwin':
        command[:0] = ['caffeinate', '-i']
    with (root / 'runner.log').open('x') as output:
        child = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                 start_new_session=True)
    receipt = {'trial': trial['serial'], 'image_sha256': trial['images'], 'source': trial['source_commit'],
               'forced_right_disconnect': trial.get('forced_right_disconnect', True), 'runner_pid': child.pid,
               'prior_readback': prior, 'power': {}, 'frame_probes': [], 'pending': 'boot'}
    try:
        save(root, receipt)
        if not wait_for(lambda: (root / 'q25.ready').exists(), 120, child):
            raise RuntimeError(f'{root.name}: Q25 lab did not start, check runner.log')
        power_step(root, receipt, child, 'baseline', True, 55)
        receipt['startup_frame_ack_timeouts'] = read_text(root / 'q25-session.log').count(
            'standalone frame ACK timeout')
        coverage = ', '.join(receipt['power']['baseline']['observed']) or 'no live samples'
        print(f'{root.name}: docked baseline ({coverage}). Queuing a docked frame.', flush=True)
        receipt['frame_probes'].append(probe_frame(root, child, 'baseline', 2, 12))
        for cycle in range(1, cycles + 1):
            power_step(root, receipt, child, f'{cycle}-undock', False, 180,
                       'Remove both temples and keep them out until the redock prompt.')
            receipt['pending'] = f'{cycle}-frame'
            save(root, receipt)
            receipt['frame_probes'].append(probe_frame(root, child, f'{cycle}-undock', 2 * cycle + 1, observe_seconds))
            power_step(root, receipt, child, f'{cycle}-redock', True, 180, 'Seat both temples in the USB case.')
            receipt['frame_probes'].append(probe_frame(root, child, f'{cycle}-redock', 2 * cycle + 2, 12))
            save(root, receipt)
        log = read_text(root / 'q25-session.log')
        for probe in receipt['frame_probes']:
            late_log = log[probe['q25_log_window_end_offset']:]
            probe['scheduled_after_window'] = frames_for_action(late_log, probe['action'])
        receipt['pending'] = None
        if final:
            receipt['held'] = True
            print(f'{root.name}: session complete, RAM trial held.', flush=True)
        else:
            receipt['readback'] = close_trial(root)
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        receipt['error'] = str(error)
        receipt['held'] = child.poll() is None and read_text(root / 'phase').strip() == 'boot'
        raise
    finally:
        save(root, receipt)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('outputs', nargs='+', type=Path, help='Fresh prebuilt trial directories, in order')
    parser.add_argument('--readback', type=Path, help='Previously held trial. Both temples must be seated.')
    parser.add_argument('--cycles', type=int, default=2)
    parser.add_argument('--observe-seconds', type=int, default=30)
    args = parser.parse_args()
    if not 1 <= args.cycles <= 20 or not 1 <= args.observe_seconds <= 180:
        parser.error('Choose 1–20 cycles and 1–180 seconds per frame probe')
    outputs = [root.resolve() for root in args.outputs]
    trials = [manifest(root) for root in outputs]
    identities = set()
    if args.readback:
        identities.add(manifest(args.readback)['serial'])
    for root, trial in zip(outputs, trials):
        expected = identity(int(trial['serial'].removeprefix('FCG2RAMLINK')))
        if (trial['serial'] in identities or trial['addresses'] != expected['addresses']
                or trial['serial'] != expected['serial'] or (root / 'phase').exists()
                or (root / 'runner.log').exists() or list(root.glob('*.confirm'))
                or not trial.get('power_status') or not trial.get('undock_trace')):
            parser.error(f'{root} must be a fresh live power-trace trial with a unique pairing identity')
        identities.add(trial['serial'])
    prior = close_trial(args.readback,
                        already_reading=(args.readback / 'viewer.done').exists()) if args.readback else None
    for index, (root, trial) in enumerate(zip(outputs, trials)):
        run_trial(root, trial, args.cycles, args.observe_seconds, index == len(outputs) - 1, prior)
        prior = None


if __name__ == '__main__':
    main()
