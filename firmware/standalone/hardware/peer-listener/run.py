"""Boot a right-only UART0 recorder in ITCM or retrieve its retained SRAM report."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import runpy
import secrets
import struct
import zlib

from g2_case_pogo_flasher import read_post_reset_case_telemetry
from g2patch import link, recovery
from observed_case import prepare, sha

WORD_CAPACITY = 128
WINDOW_SECONDS = 180
FORMAT = struct.Struct("<29I" + "II" * WORD_CAPACITY + "I" * WINDOW_SECONDS)
FIELDS = ("challenge", "stage", "elapsed_ticks", "received", "errors",
          "pmic_reads", "pmic_failures", "docked_samples", "undocked_samples",
          "first_undock_tick", "first_redock_tick", "bias_mode", "bias_failures",
          "bias_docked_cycles", "bias_undocked_cycles",
          "docked_no_pull_high", "docked_pull_up_high", "docked_pull_down_high",
          "undocked_no_pull_high", "undocked_pull_up_high", "undocked_pull_down_high",
          "uart_no_pull_samples", "uart_pull_up_samples", "uart_no_pull_high", "uart_pull_up_high",
          "uart_no_pull_words", "uart_pull_up_words", "uart_no_pull_errors", "uart_pull_up_errors")


def run(args):
    nor = runpy.run_path(str(Path(__file__).resolve().parents[1] / "nor/run.py"))
    port = os.environ["FACECLAW_CASE_PORT"]
    expected = args.installed_image.read_bytes()
    image = (args.image / "faceclaw.bin").read_bytes()
    boot = Path("build/bootloader.bin").read_bytes()
    programs = {name: recovery.load_program(name) for name in nor["PROGRAM_SHA"]}
    if (sha(boot) != nor["BOOT_SHA"] or sha(image) != args.sha256 or
            sha(expected) != args.installed_sha256 or
            any(sha(code) != nor["PROGRAM_SHA"][name] for name, code in programs.items())):
        raise RuntimeError("Probe, installed reference, bootloader or helper hash mismatch")

    address = nor["ADDRESS"]
    recovery.check_boot_vectors(address, image)
    app_size = nor["APP_CHECK_BYTES"]
    if len(expected) < app_size:
        raise RuntimeError("Installed reference is shorter than the verification range")
    symbols = {fields[-1]: int(fields[0], 16)
               for line in (args.image / "symbols.txt").read_text().splitlines()
               if len(fields := line.split()) == 3 and fields[-1] in ("peer_challenge", "peer_report")}
    report_address = symbols["peer_report"]
    if not 0x2007c000 <= report_address <= 0x2007cc00 - FORMAT.size:
        raise RuntimeError("Report outside retained probe SRAM")
    offset = symbols["peer_challenge"] - address
    if not 8 <= offset <= len(image) - 4 or image[offset:offset + 4] != bytes(4):
        raise RuntimeError("Missing challenge template")

    state_path = args.output / "challenge.json"
    if args.phase == "boot":
        nonce = secrets.randbelow(0xffffffff) + 1
        with state_path.open("x") as state:
            json.dump({"nonce": nonce, "image_sha256": args.sha256}, state)
    else:
        state = json.loads(state_path.read_text())
        if state["image_sha256"] != args.sha256:
            raise RuntimeError("Readback image differs from the selected RAM build")
        nonce = state["nonce"]

    nor["require_contacts"](read_post_reset_case_telemetry(port, attempts=2))
    bridge = prepare(Path(os.environ["FACECLAW_WEBFLASHER"]), args.output)
    link.load_case_image = lambda: bridge
    with nor["case_session"](port, args.output / args.phase, "right") as session:
        helper = recovery.Recovery(recovery.Client(session.exchange), programs)
        try:
            if (helper.read(recovery.UPDATE_FLAG, 4) != b"\xff" * 4 or
                    helper.checksum(0x410000, len(boot)) != zlib.crc32(boot) or
                    helper.checksum(recovery.APP_BASE, app_size) != zlib.crc32(expected[:app_size])):
                raise RuntimeError("Right installed bootloader, OTA flag or application prefix mismatch")
            if args.phase == "boot":
                selected = image[:offset] + struct.pack("<I", nonce) + image[offset + 4:]
                selected += bytes(-len(selected) % 16)
                helper.check_api("ramload")
                helper.load_ram(address, selected)
                if helper.checksum(address, len(selected)) != zlib.crc32(selected):
                    raise RuntimeError("ITCM checksum mismatch")
                helper.select_boot(address, session.report)
            else:
                values = FORMAT.unpack(helper.read(report_address, FORMAT.size))
        finally:
            session.continue_boot()
    nor["require_release"](session)

    if args.phase == "boot":
        print("Right recorder boot selected and released. No firmware written.", flush=True)
        return
    result = dict(zip(FIELDS, values))
    if result["challenge"] != nonce:
        raise RuntimeError("Readback challenge mismatch")
    result["seconds"] = round(result["elapsed_ticks"] / 32768, 3)
    first = max(0, result["received"] - WORD_CAPACITY)
    result["words"] = [{"tick": values[len(FIELDS) + 2 * (index % WORD_CAPACITY)],
                        "value": values[len(FIELDS) + 1 + 2 * (index % WORD_CAPACITY)]}
                       for index in range(first, result["received"])]
    timeline = values[len(FIELDS) + 2 * WORD_CAPACITY:]
    result["timeline"] = [{"second": second, "words": value & 0xffff,
                           "docked": (value >> 16) & 0xff, "undocked": value >> 24}
                          for second, value in enumerate(timeline) if value]
    (args.output / "result.json").write_text(json.dumps(result, indent=2) + "\n")
    print({key: value for key, value in result.items() if key not in ("challenge", "words", "timeline")}, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("phase", choices=("boot", "readback"))
    parser.add_argument("image", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--sha256", required=True)
    parser.add_argument("--installed-image", type=Path, required=True)
    parser.add_argument("--installed-sha256", required=True)
    parser.add_argument("--bench-lock", type=Path, required=True)
    args = parser.parse_args()
    os.umask(0o077)
    with args.bench_lock.open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if args.bench_lock.with_name("active-ram.json").exists():
            raise RuntimeError("Release the existing module console RAM session first")
        run(args)


if __name__ == "__main__":
    main()
