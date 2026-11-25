"""Use the previously verified observed-00 case bridge from SRAM."""
import hashlib
import json
from pathlib import Path
import subprocess

from g2patch import link

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[3]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def prepare(webflasher, output):
    evidence = json.loads((REPO / 'evidence/hardware-right-recovery-bootloader.json').read_text())['case']
    head = subprocess.check_output(['git', '-C', webflasher, 'rev-parse', 'HEAD'], text=True).strip()
    if head != evidence['webflasher_commit']:
        raise RuntimeError(f"Expected WebFlasher {evidence['webflasher_commit']}")
    image, manifest, pins = link.load_case_image()
    reviewed = Path('tools/g2patch/data/case_bridge.bin').read_bytes()
    profile = bytes.fromhex(subprocess.check_output(['node', HERE / 'case-profile.mjs', webflasher], text=True))
    offsets = evidence['recovery_bridge_byte_offsets']
    if (sha(image) != evidence['base_recovery_bridge_sha256'] or sha(reviewed) != pins['base_sha256']
            or sha(profile) != evidence['stock_probe_bridge_sha256'] or len(profile) != len(reviewed)
            or len(image) != evidence['adapted_recovery_bridge_bytes']):
        raise RuntimeError('Case bridge inputs failed their pinned length or hash check')
    if [i for i, byte in enumerate(profile) if byte != reviewed[i]] != offsets:
        raise RuntimeError('The verified profile differs outside its four table bytes')
    derived = bytearray(image)
    for i in offsets:
        if derived[i] != 0x22 or profile[i] != 0:
            raise RuntimeError('Unexpected before/after case profile value')
        derived[i] = profile[i]
    digest = sha(derived)
    if digest != evidence['adapted_recovery_bridge_sha256']:
        raise RuntimeError('Adapted case bridge SHA-256 mismatch')
    result = bytes(derived), {**manifest, 'sha256': digest}, pins
    (output / 'bridge-derivation.json').write_text(json.dumps({'profile': 'observed-00', 'sha256': digest}, indent=2) + '\n')
    return result
