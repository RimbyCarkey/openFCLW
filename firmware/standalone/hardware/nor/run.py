"""Read external NOR display calibration through ITCM and release installed Daily."""
import argparse
from contextlib import contextmanager, ExitStack
import fcntl
import json
import math
import os
from pathlib import Path
import secrets
import struct
import time
import zlib

from g2_case_pogo_flasher import read_post_reset_case_telemetry, reset_both_temples_and_recheck
from g2patch import link, recovery
from g2patch.case_rom import BootloaderError
from install import BOOT_SHA
from observed_case import prepare, sha

PROGRAM_SHA = {
    "ramload": "a32357edeb5cd94de21bc8f7755655feeb8e779426af2b4da0455cfd04f083b2",
    "dump": "7577fe8aba5540204ec59b237d2b1a297f23e3613038be36c26d6eac18b68e61",
    "checksum": "4bbd4bfbd4f403b9da4967da4a88b23d61f99f00e523cd527262ce10347fc4ac",
}
ADDRESS = 0x1000
APP_CHECK_BYTES = 65408
BOARD_WORD_ADDRESS = 0x2007763c
SUPPORTED_BOARD = {"left": 0x00a60501, "right": 0x00a70501}
EXPECTED_ID = 0xc22539


def panel_maximum(selector, reduction):
    ratios = tuple(map(float.fromhex, (
        "0x1.1f268ap-1", "0x1.3bd152p-1", "0x1.5714fep-1", "0x1.702416p-1",
        "0x1.876b32p-1", "0x1.9e802ep-1", "0x1.b3c462p-1", "0x1.c790dcp-1",
        "0x1.db4b52p-1", "0x1.ecf776p-1", "0x1.000000p+0",
    )))
    index = selector - 5 if 5 <= selector <= 15 else 10
    product = struct.unpack("<f", struct.pack("<f", ratios[index] * 7100))[0]
    return int(struct.unpack("<f", struct.pack("<f", product - 210 * min(10, reduction)))[0])


def require_contacts(case):
    if case["case_version"] != "1.2.57" or not (case["left_present"] and case["right_present"]):
        raise RuntimeError("Case firmware pin or seating check failed")


def require_release(session):
    if not session.report.get("continued") or not session.report.get("route_restored"):
        raise RuntimeError("Installed boot or case route release was not confirmed")


@contextmanager
def case_session(port, output, side):
    for attempt in range(3):
        path = output if not attempt else output.with_name(f"{output.name}-{attempt + 1}")
        session = link.CaseLink(port, path, side, stream_transactions=True)
        with ExitStack() as stack:
            try:
                stack.enter_context(session)
            except BootloaderError as error:
                if (attempt == 2 or "timeout reading UART registers" not in str(error)
                        or session.report.get("case_version") != "1.2.57"
                        or session.report.get("transaction_count")):
                    raise
                print(f"{side}: retrying USB case bridge before temple HOLD.", flush=True)
                continue
            yield session
            return


def run(args, port):
    boot = Path("build/bootloader.bin").read_bytes()
    expected_crc = None
    if args.installed_image:
        image_file = args.installed_image.read_bytes()
        if sha(image_file) != args.installed_sha256:
            raise RuntimeError("Installed reference image hash mismatch")
        installed = recovery.application(image_file)
        if len(installed) < APP_CHECK_BYTES:
            raise RuntimeError("Installed reference image is shorter than the verification range")
        expected_crc = zlib.crc32(installed[:APP_CHECK_BYTES])
    programs = {name: recovery.load_program(name) for name in PROGRAM_SHA}
    if (sha(boot) != BOOT_SHA
            or any(sha(program) != PROGRAM_SHA[name] for name, program in programs.items())):
        raise RuntimeError("Bootloader or RAM helper pin mismatch")
    image = (args.build / "faceclaw.bin").read_bytes()
    if sha(image) != args.sha256:
        raise RuntimeError("Probe image hash mismatch")
    recovery.check_boot_vectors(ADDRESS, image)
    report = struct.Struct("<76I" if args.calibration else "<4I")
    expected_marker = 0x4e4f5242 + (args.side == "right") if args.calibration else 0x4e4f5231
    symbols = (args.build / "symbols.txt").read_text().splitlines()
    addresses = {line.split()[-1]: int(line.split()[0], 16) for line in symbols
                 if line.split()[-1] in ("nor_report", "nor_challenge", "physical_imu_report")}
    report_address = addresses["nor_report"]
    if not 0x2007c000 <= report_address <= 0x2007cc00 - report.size:
        raise RuntimeError("Report outside the probe RAM")
    imu_address = addresses.get("physical_imu_report")
    imu_report_size = 10 * 4 + 8 * 8
    if args.live_imu and (imu_address is None
                          or not 0x2007c000 <= imu_address <= 0x2007cc00 - imu_report_size):
        raise RuntimeError("IMU report outside the probe RAM or missing")
    nonce_offset = addresses["nor_challenge"] - ADDRESS
    if not 8 <= nonce_offset <= len(image) - 4 or image[nonce_offset:nonce_offset + 4] != bytes(4):
        raise RuntimeError("Probe challenge placeholder differs from the verified template")
    challenge = secrets.randbelow(0xffffffff) + 1
    image = image[:nonce_offset] + struct.pack("<I", challenge) + image[nonce_offset + 4:]
    image += bytes(-len(image) % 16)
    args.output.mkdir()
    bridge = prepare(Path(os.environ["FACECLAW_WEBFLASHER"]), args.output)
    link.load_case_image = lambda: bridge
    require_contacts(read_post_reset_case_telemetry(port, attempts=2))
    board = None
    session = None
    try:
        with case_session(port, args.output / "boot", args.side) as session:
            helper = recovery.Recovery(recovery.Client(session.exchange), programs)
            try:
                if (helper.read(recovery.UPDATE_FLAG, 4) != b"\xff" * 4
                        or helper.checksum(0x410000, len(boot)) != zlib.crc32(boot)):
                    raise RuntimeError("Installed bootloader or OTA preflight failed")
                board, = struct.unpack("<I", helper.read(BOARD_WORD_ADDRESS, 4))
                if expected_crc is None and board != SUPPORTED_BOARD[args.side]:
                    raise RuntimeError("Board ID unavailable or unrecognized. Use a verified installed "
                                       "image for this G2 temple or stop the probe.")
                recovery.check_boot_vectors(recovery.APP_BASE, helper.read(recovery.APP_BASE, 8))
                baseline = helper.checksum(recovery.APP_BASE, APP_CHECK_BYTES)
                if expected_crc is not None and expected_crc != baseline:
                    raise RuntimeError("Installed application differs from the requested reference")
                helper.check_api("ramload")
                helper.load_ram(ADDRESS, image)
                if helper.checksum(ADDRESS, len(image)) != zlib.crc32(image):
                    raise RuntimeError("ITCM checksum mismatch")
                helper.select_boot(ADDRESS, session.report)
            finally:
                session.continue_boot()
        require_release(session)
        print(f"{args.side}: RAM boot acknowledged, reading back next.", flush=True)
        time.sleep(5 if args.calibration else 1)
    finally:
        if session and session.report.get("boot_selection") in ("sent", "acknowledged"):
            if args.reset_before_readback:
                require_contacts(reset_both_temples_and_recheck(port))
            with case_session(port, args.output / "readback", args.side) as readback:
                helper = recovery.Recovery(recovery.Client(readback.exchange), programs)
                try:
                    result = report.unpack(helper.read(report_address, report.size))
                    if args.live_imu:
                        live_imu = helper.read(imu_address, imu_report_size)
                    immutable_preserved = helper.checksum(recovery.APP_BASE, APP_CHECK_BYTES) == baseline
                finally:
                    readback.continue_boot()
            require_release(readback)
    marker, first_id, second_id, returned_challenge = result[:4]
    ids = [first_id, second_id]
    fresh = returned_challenge == challenge
    record = {
        "scope": "physical RAM", "side": args.side, "image_sha256": args.sha256,
        "marker": f"{marker:08x}", "jedec": [f"{identity:06x}" for identity in ids],
        "fresh": fresh, "installed_application_preserved": immutable_preserved,
        "case_reset_before_readback": args.reset_before_readback,
        "board_identity_verified": board == SUPPORTED_BOARD[args.side],
        "installed_reference_verified": expected_crc is not None, "normal_boot_released": True,
    }
    verified = marker == expected_marker and ids == [EXPECTED_ID] * 2 and fresh and immutable_preserved
    calibration_ok = not args.calibration
    if args.calibration:
        calibration_ok = True
        for ordinal, name in enumerate(("factory", "settings", "als_scale", "imu_calibration")):
            if args.side == "left" and ordinal >= 2:
                break
            start = 4 + ordinal * 18
            address, valid, invalid, *values = result[start:start + 18]
            trusted = verified and valid == 1 and invalid == 0
            decoded = {"address": f"{address:08x}", "valid_count": valid, "invalid_count": invalid}
            record[name] = decoded
            if ordinal < 2:
                calibration_ok &= trusted
            if not trusted:
                continue
            if name == "factory":
                decoded.update(panel_selector=values[0], canvas_x=values[1] & 0xff,
                               canvas_y=values[1] >> 8)
                if args.side == "right":
                    decoded["lux_base"] = values[2]
            elif name == "settings":
                decoded["panel_reduction"] = values[0]
            elif name == "als_scale":
                decoded["scale_q10"] = values[0]
            else:
                coefficients = struct.unpack("<15f", struct.pack("<15I", *values))
                matrix = coefficients[6:]
                rows = [matrix[i:i + 3] for i in (0, 3, 6)]
                decoded["all_finite"] = all(map(math.isfinite, coefficients))
                decoded["mounting_matrix_plausible"] = decoded["all_finite"] and (
                    all(0.8 <= sum(x * x for x in row) <= 1.2 for row in rows)
                    and all(abs(sum(x * y for x, y in zip(rows[i], rows[j]))) < 0.2
                            for i, j in ((0, 1), (0, 2), (1, 2))))
        if calibration_ok:
            record["panel_maximum_luminance"] = panel_maximum(record["factory"]["panel_selector"],
                                                              record["settings"]["panel_reduction"])
    imu_ok = True
    if args.live_imu:
        imu_marker, stage, identity, _, reads, errors, count, _, _, restored = struct.unpack_from("<10I", live_imu)
        vectors = [sample[1:] for sample in struct.iter_unpack("<Hhhh", live_imu[40:])][:count]
        magnitudes = [round(math.sqrt(sum(axis * axis for axis in vector))) for vector in vectors]
        imu_ok = (verified and imu_marker == 0x494d5531 and stage == 4 and identity == 0x81
                  and reads == count == 8 and errors == 0 and restored == 1
                  and all(2000 <= norm <= 18000 for norm in magnitudes))
        record["live_imu"] = {"passed": imu_ok, "who_am_i": f"{identity:02x}", "reads": reads,
                              "errors": errors, "vectors": vectors, "settings_restored": restored == 1}
    (args.output / "result.json").write_text(json.dumps(record, indent=2) + "\n")
    print(json.dumps(record), flush=True)
    if (marker != expected_marker or ids != [EXPECTED_ID] * 2
            or not fresh or not immutable_preserved or not calibration_ok or not imu_ok):
        raise SystemExit("Requested NOR result did not pass validation")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("side", choices=("left", "right"))
    parser.add_argument("--calibration", action="store_true")
    parser.add_argument("--live-imu", action="store_true", help="require live right IOM4 samples and restore")
    parser.add_argument("--reset-before-readback", action="store_true",
                        help="reset both seated temples to reopen a case route before RAM readback")
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--sha256", required=True)
    parser.add_argument("--installed-image", type=Path,
                        help="verified installed application for this G2 temple")
    parser.add_argument("--installed-sha256", help="recorded digest of that installed image")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--bench-lock", type=Path, required=True)
    args = parser.parse_args()
    if args.live_imu and (not args.calibration or args.side != "right"):
        parser.error("--live-imu requires right --calibration")
    if bool(args.installed_image) != bool(args.installed_sha256):
        parser.error("--installed-image and --installed-sha256 must be used together")
    os.umask(0o077)
    with args.bench_lock.open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if args.bench_lock.with_name("active-ram.json").exists():
            raise RuntimeError("Release the existing module console RAM session first")
        run(args, os.environ["FACECLAW_CASE_PORT"])


if __name__ == "__main__":
    main()
