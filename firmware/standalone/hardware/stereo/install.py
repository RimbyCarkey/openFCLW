"""Install or restore a development main application through the pinned case bridge."""
import argparse
import json
import os
from pathlib import Path
import struct
import sys
import zlib

from g2_case_pogo_flasher import read_post_reset_case_telemetry
from g2patch import link, recovery

from fixture import manifest, read_bond_store_report, read_case_uart_report
from observed_case import REPO, prepare, sha

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from bond_mram_layout import APPLICATION_PREFIX_SIZE, BOND_SIZE, BOND_START


BOOT_SHA = '7010d103d02a49333362ec185fb04c9657626f97cec5240063375d1c52e55a7e'
REV45_SHA = 'a71f5d3c3012c59db429645df4f91dcf4d0d28d0818ccb5b479ff6adfcc9246c'
PROGRAMS = {
    'dump': '7577fe8aba5540204ec59b237d2b1a297f23e3613038be36c26d6eac18b68e61',
    'checksum': '4bbd4bfbd4f403b9da4967da4a88b23d61f99f00e523cd527262ce10347fc4ac',
    'recover': 'f046754b6ecba4dd4e3c8e7aa568a713e0961e7f286e98a6f96f955882408732',
}


def trial_140_identity(side, path):
    receipt = json.loads((REPO / 'evidence/hardware-linux-q25-installed-bond-replacement-140.json').read_text())
    installed = path.read_bytes()
    if sha(installed) != receipt['candidate_images_sha256'][side]:
        raise RuntimeError('Installed image file does not match the selected Trial 140 temple')
    bootloader = Path('build/bootloader.bin').read_bytes()
    if sha(bootloader) != BOOT_SHA:
        raise RuntimeError('Recovery bootloader image SHA-256 mismatch')
    return bootloader, installed[:receipt['immutable_bytes_written_per_side']]


def verify_trial_140(helper, bootloader, installed_prefix):
    if helper.checksum(0x410000, len(bootloader)) != zlib.crc32(bootloader):
        raise RuntimeError('Temple recovery bootloader checksum mismatch')
    if helper.checksum(recovery.APP_BASE, len(installed_prefix)) != zlib.crc32(installed_prefix):
        raise RuntimeError('Temple application checksum does not match the selected Trial 140 image')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('install', 'verify-boot', 'rollback'))
    parser.add_argument('side', choices=('right', 'left'))
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--rollback', type=Path, required=True, help='Pinned full Rev 45 application')
    parser.add_argument('--upgrade-from', type=Path,
                        help='Install over this verified development pair while preserving its bond journal')
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    if args.upgrade_from and args.mode != 'install':
        parser.error('--upgrade-from requires install')
    os.umask(0o077)

    pair = manifest(args.pair)
    side_dir = args.pair / args.side
    candidate = recovery.application((side_dir / 'faceclaw.bin').read_bytes())
    rollback = recovery.application(args.rollback.read_bytes())
    boot = Path('build/bootloader.bin').read_bytes()
    base = recovery.APP_BASE
    _, size = recovery.memory_range(base, len(candidate))
    if (pair.get('application_base') != base or sha(candidate) != pair['images'][args.side]
            or sha(rollback) != REV45_SHA or sha(boot) != BOOT_SHA
            or 0x410000 + len(boot) > base or size > len(rollback)
            or base + size > recovery.UPDATE_FLAG):
        raise RuntimeError('Application, rollback, bootloader or write-range validation failed')
    journal = pair.get('bond_mram')
    immutable_size = size
    if journal is not None or pair.get('power_cycle_bonds_persist'):
        if (not pair.get('power_cycle_bonds_persist') or
                journal != {'start': BOND_START, 'length': BOND_SIZE} or
                len(candidate) != APPLICATION_PREFIX_SIZE or
                candidate[-BOND_SIZE:] != bytes(BOND_SIZE)):
            raise RuntimeError('Unexpected MRAM bond region in the development image')
        immutable_size = BOND_START - base
    before_image = rollback
    if args.upgrade_from:
        previous = manifest(args.upgrade_from)
        before_image = recovery.application((args.upgrade_from / args.side / 'faceclaw.bin').read_bytes())
        if (journal is None or previous.get('bond_mram') != journal
                or not previous.get('power_cycle_bonds_persist') or previous.get('application_base') != base
                or previous.get('serial') != pair['serial'] or previous.get('addresses') != pair['addresses']
                or len(before_image) != size or sha(before_image) != previous['images'][args.side]):
            raise RuntimeError('Previous image or bond identity differs from the development upgrade plan')
        size = immutable_size
        candidate = candidate[:size]
    programs = {name: recovery.load_program(name) for name in PROGRAMS}
    if any(sha(programs[name]) != digest for name, digest in PROGRAMS.items()):
        raise RuntimeError('Recovery helper hash mismatch')

    port = os.environ['FACECLAW_CASE_PORT']
    case = read_post_reset_case_telemetry(port, attempts=2)
    if case['case_version'] != '1.2.57' or not (case['left_present'] and case['right_present']):
        raise RuntimeError('Case firmware or seating check failed')
    args.out.mkdir()
    bridge = prepare(Path(os.environ['FACECLAW_WEBFLASHER']), args.out)
    link.load_case_image = lambda: bridge
    session = link.CaseLink(port, args.out / 'session', args.side, stream_transactions=True)
    expected_candidate = candidate + rollback[len(candidate):size]

    class ScopedRecovery(recovery.Recovery):
        def preflight(self):
            actual = self.read(0x410000, len(boot))
            flag = self.read(recovery.UPDATE_FLAG, 4)
            if actual != boot or flag != b'\xff' * 4:
                raise RuntimeError('Recovery bootloader mismatch or OTA flag set')
            if args.upgrade_from:
                if self.checksum(base, size) != zlib.crc32(before_image[:size]):
                    raise RuntimeError('The installed application does not match the previous development image')
                self.journal_crc = self.checksum(BOND_START, BOND_SIZE)
            elif args.mode == 'install' and self.checksum(base, len(rollback)) != zlib.crc32(rollback):
                raise RuntimeError('The installed application does not match Rev 45')
            session.report.update(bootloader_sha256=sha(actual), ota_flag=flag.hex())
            session.save()
            return flag

        def write(self, address, data, progress=None):
            if not base <= address < address + len(data) <= base + size:
                raise RuntimeError('Write was outside the standalone application prefix')
            return super().write(address, data, progress)

        def install(self, image, before, progress, address=base, vectors_last=True):
            if args.mode == 'install' and before != before_image[:size]:
                raise RuntimeError('Application backup differs from the expected starting prefix')
            super().install(image, before, progress, address, vectors_last)
            expected = rollback[:size] if args.mode == 'rollback' else expected_candidate
            if self.read(base, size) != expected:
                raise RuntimeError('Exact application readback failed')
            if self.read(0x410000, len(boot)) != boot or self.read(recovery.UPDATE_FLAG, 4) != b'\xff' * 4:
                raise RuntimeError('Bootloader or OTA flag changed')
            if args.mode == 'rollback' and self.checksum(base, len(rollback)) != zlib.crc32(rollback):
                raise RuntimeError('Full Rev 45 image CRC differs after rollback')
            if args.upgrade_from:
                if self.checksum(BOND_START, BOND_SIZE) != self.journal_crc:
                    raise RuntimeError('The bond journal changed during the application upgrade')
                session.report['bond_journal_preserved'] = True
            session.report.update(exact_application_readback=True, bootloader_preserved=True, ota_flag_clear=True)
            session.save()

    if args.mode == 'verify-boot':
        symbols = json.loads((side_dir / 'symbols.json').read_text())
        with session:
            helper = ScopedRecovery(recovery.Client(session.exchange), programs)
            try:
                helper.preflight()
                if helper.read(base, immutable_size) != expected_candidate[:immutable_size]:
                    raise RuntimeError('Cold-boot readback differs from the installed candidate')
                boot_report = struct.unpack('<4I', helper.read(symbols['report'], 16))
                transport = struct.unpack('<7I', helper.read(symbols['transport_report'], 28))
                session.report.update(boot_report=boot_report, transport_report=transport,
                                      mutable_bond_region=journal)
                if 'case_uart_report' in symbols:
                    session.report['case_uart'] = read_case_uart_report(helper, symbols['case_uart_report'])
                if 'bond_store_report' in symbols:
                    session.report['bond_store'] = read_bond_store_report(helper, symbols['bond_store_report'])
                    paired, = struct.unpack('<I', helper.read(symbols['physical_bonds'], 4))
                    session.report['physical_bonds'] = paired
                    if 'physical_reencrypted' in symbols:
                        reencrypted, = struct.unpack('<I', helper.read(symbols['physical_reencrypted'], 4))
                        session.report['physical_reencrypted'] = reencrypted
                session.save()
                if boot_report[0] != 0x46434c57 or boot_report[3] or transport[6] or not transport[0]:
                    raise RuntimeError('Installed transport did not start cleanly')
            finally:
                session.continue_boot()
        session.report['success'] = True
        session.save()
    else:
        data = candidate if args.mode == 'install' else rollback[:size]
        recovery.Recovery = ScopedRecovery
        recovery.recover(session, data, programs, address=base, vectors_last=True)

    if not session.report.get('route_restored') or not session.report.get('continued'):
        raise RuntimeError('Normal boot release or case route was not confirmed')
    print(f'{args.side}: {args.mode} verified, boot released, and case restored.', flush=True)


if __name__ == '__main__':
    main()
