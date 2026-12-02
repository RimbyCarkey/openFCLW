"""Run the temporary, address-scoped Bluetooth pairing listener on the Q25."""
import argparse
import os
from pathlib import Path
import selectors
import subprocess
import tempfile
import time

from fixture import adb, identity, manifest


def build(output):
    sdk = Path(os.environ.get('ANDROID_HOME', Path.home() / 'Library/Android/sdk'))
    platform = sdk / 'platforms/android-35/android.jar'
    d8 = sdk / 'build-tools/36.0.0/d8'
    javac = Path(os.environ['JAVA_HOME']) / 'bin/javac' if 'JAVA_HOME' in os.environ else 'javac'
    subprocess.run([javac, '--release', '8', '-cp', platform, '-d', output,
                    *(Path(__file__).with_name(name) for name in ('PairTrial.java', 'PairGatt.java', 'PairAudioReplay.java'))], check=True)
    jar = output / 'pair-trial.jar'
    subprocess.run([d8, '--lib', platform, '--output', jar, *output.glob('*.class')], check=True)
    return jar


def run(root, prepare_only=False, side=None, audio_mode=None):
    trial = manifest(root)
    expected = identity(int(trial['serial'].removeprefix('FCG2RAMLINK')))
    if trial['serial'] != expected['serial'] or trial['addresses'] != expected['addresses']:
        raise SystemExit('Unexpected RAM trial identity')

    if audio_mode and (not trial.get('audio_mtu_verified_boot')
                      or (root / 'phase').read_text().strip() != 'boot'):
        raise SystemExit('Audio MTU requires the verified RAM boot trial')

    if audio_mode in ('audio-replay', 'audio-fast-link') and not (trial.get('audio_replay_sha256') or trial.get('audio_live_lc3_commit')):
        raise SystemExit('Audio receive requires the LC3 replay or live RAM build')

    if prepare_only:
        with tempfile.TemporaryDirectory() as directory:
            (root / 'pair-trial.jar').write_bytes(build(Path(directory)).read_bytes())
        return

    bridge = adb()
    product = subprocess.check_output([*bridge, 'shell', 'getprop', 'ro.product.device'], text=True, timeout=8)
    if product.strip() != 'Q25':
        raise SystemExit('Pairing helper requires the physical Q25')

    remote = f"/data/local/tmp/{trial['serial']}-pair-{os.getpid()}.jar"
    try:
        subprocess.run([*bridge, 'push', root / 'pair-trial.jar', remote], check=True, timeout=10)
        command = [*bridge, 'shell', '-T', f'CLASSPATH={remote}', 'app_process', '/system/bin', 'PairTrial',
                   trial['addresses']['left'], trial['addresses']['right']]
        if audio_mode:
            subprocess.run([*bridge, 'shell', 'chmod', '0444', remote], check=True, timeout=8)
            with subprocess.Popen([*command, audio_mode], stdin=subprocess.PIPE) as proc:
                try:
                    status = proc.wait(timeout=33)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
                    raise SystemExit('Q25 audio helper timed out') from None
            if status != 0:
                raise SystemExit('Q25 audio or bond-state check failed')
            return
        if side:
            command.append(side)
        verified = False
        with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0) as proc:
            with selectors.DefaultSelector() as selector:
                selector.register(proc.stdout, selectors.EVENT_READ)
                deadline = time.monotonic() + (50 if side else 250)
                try:
                    while (time.monotonic() < deadline and (root / 'phase').read_text().strip() == 'boot'
                           and not (root / 'viewer.done').exists() and not (root / 'scanner.done').exists()):
                        if not selector.select(timeout=0.5):
                            continue
                        line = proc.stdout.readline()
                        if not line:
                            break
                        print(line.decode(errors='replace').rstrip(), flush=True)
                        if side and line.strip() == f'{side} bond_verified=true'.encode():
                            verified = True
                        if not side and line.strip() == b'ready':
                            (root / 'pairing.ready').touch()
                finally:
                    proc.stdin.close()
                    try:
                        proc.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        proc.terminate()
        if side and not verified:
            raise SystemExit(f'{side} bond verification failed')
    finally:
        subprocess.run([*bridge, 'shell', 'rm', '-f', remote], timeout=8, check=False)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trial', type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--prepare', action='store_true')
    mode.add_argument('--audio-mtu', action='store_true')
    mode.add_argument('--audio-replay', action='store_true')
    mode.add_argument('--audio-fast-link', action='store_true')
    mode.add_argument('--side', choices=('left', 'right'))
    args = parser.parse_args()
    audio_mode = next((name for name in ('audio-mtu', 'audio-replay', 'audio-fast-link')
                       if getattr(args, name.replace('-', '_'))), None)
    run(args.trial, prepare_only=args.prepare, side=args.side, audio_mode=audio_mode)
