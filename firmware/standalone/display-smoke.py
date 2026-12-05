#!/usr/bin/env python3
"""Build and verify a standalone display profile in Blackwall."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import zlib

import panel_check
import panel_fixture

from smoke import BLACKWALL_COMMIT, RENODE_VERSION, build, output, output_env_version

HERE = Path(__file__).resolve().parent
WIDTH, HEIGHT = 576, 288


def model_prologue(strict_source):
    """Use the pinned emulator's expected initialization fixture at build time."""
    source = strict_source.split("private static uint[] InitialWords()", 1)[1]
    source = source.split("return v.ToArray();", 1)[0]
    initial = re.search(r"List<uint>\{([^}]+)\}", source)
    final = re.search(r"v.AddRange\(new uint\[\]\{(0x1d0[^}]+)\}", source, re.S)
    values = [int(word.strip(), 0) for word in initial[1].split(",")]
    for slot in range(0x18, 0x20):
        values.extend((0xc4, slot, 0xc8, 0x08000002 if slot == 0x1f else 0,
                       0xcc, 0x80000009 if slot == 0x1f else 0))
    values.extend(int(word.strip(), 0) for word in final[1].split(","))
    return "static const uint32_t nema_prologue[] = {" + ", ".join(map(hex, values)) + "};\n"


def symbol(elf, name):
    match = re.search(rf"^([0-9a-f]+) [A-Za-z] {name}$", output("llvm-nm", str(elf)), re.M)
    if match is None:
        raise ValueError(f"Missing firmware symbol {name}")
    return int(match[1], 16)


def png(raw):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\x00" + raw[i:i + WIDTH] for i in range(0, len(raw), WIDTH))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", WIDTH, HEIGHT, 8, 0, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def validate(records, destination):
    pattern = bytes(255 if (48 <= x < 240 and 40 <= y < 112) or (336 <= x < 528 and 152 <= y < 248)
                    else 0 for y in range(HEIGHT) for x in range(WIDTH))
    expected = (("first", 1, 0, pattern), ("blank", 2, 0, bytes(WIDTH * HEIGHT)),
                ("idle", 2, 0, bytes(WIDTH * HEIGHT)), ("wake", 3, 1, pattern))
    for name, phase, interrupts, expected_frame in expected:
        record = records[name]
        raw = (destination / f"{name}.raw").read_bytes()
        if (record["phase"] != phase or record["wake_interrupts"] != interrupts
                or record["frames"] != phase or record["completions"] != phase
                or record["gpu_rejections"] or record["gpu_fault"] or record["fault_exception"]
                or any(record["architectural_faults"]) or record["halted"]
                or record["size"] != [WIDTH, HEIGHT] or raw != expected_frame):
            raise ValueError(f"{name} did not match the expected frame or firmware state: {record}")
        record["frame_sha256"] = hashlib.sha256(raw).hexdigest()
        (destination / f"{name}.png").write_bytes(png(raw))
    if records["idle"]["instructions"] != records["blank"]["instructions"]:
        raise ValueError("CPU executed instructions during the quiet idle interval")


RING_FRAME_INTERVAL_US = 125_000


def ring_observation(elf, frames):
    symbols = {
        "FRAMES": "ring_test_frames",
        "STAGE_AND_PRESENT": "ring_test_stage_and_present_us",
        "PRESENT": "ring_test_present_us",
        "ERROR": "ring_test_error",
    }
    expected = [
        hashlib.sha256(b"".join(bytes([((index >> shift) & 15) * 17]) * (WIDTH * HEIGHT // 3)
                                for shift in (0, 4, 8))).hexdigest()
        for index in range(frames)
    ]
    return (f"INTERVAL_US = {RING_FRAME_INTERVAL_US}\nEXPECTED_HASHES = {expected!r}\n"
            + "".join(f"{key} = {symbol(elf, name)}\n" for key, name in symbols.items())
            + (HERE / "display-ring-observe.py").read_text())


def validate_ring(record, frames, capacity):
    expected_reuse = list(range(capacity + 1, frames + 1, capacity))
    if (record["frames"] != frames or record["completions"] != frames or record["interrupt_acks"] != frames
            or record["reuse_frames"] != expected_reuse or record["power_cycles"] != len(expected_reuse)
            or any(record[key] for key in ("gpu_rejections", "gpu_fault", "halted", "blocked_mmio",
                                            "exception", "guest_error", "error"))
            or any(record["architectural_faults"])):
        diagnostic = {k: v for k, v in record.items() if k not in ("stage_and_present_us", "present_us")}
        raise ValueError(f"Display ring did not match the completion contract: {diagnostic}")
    present = record.pop("present_us")
    if any(latency <= 0 or latency > total or total >= RING_FRAME_INTERVAL_US
           for latency, total in zip(present, record["stage_and_present_us"], strict=True)):
        raise ValueError("Inconsistent virtual SysTick measurements")
    record["ring_capacity_frames"] = capacity
    record["interval_us"] = RING_FRAME_INTERVAL_US
    record["pixels_compared"] = frames * WIDTH * HEIGHT
    for key, values in (("stage_and_present_us", record.pop("stage_and_present_us")),
                        ("present_us", present)):
        ordered = sorted(values)
        record[key] = {"min": ordered[0], "median": ordered[math.ceil(frames / 2) - 1],
                       "p95": ordered[math.ceil(frames * 0.95) - 1], "max": ordered[-1]}
    record["present_at_reuse_us"] = [present[count - 1] for count in expected_reuse]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blackwall", type=Path)
    parser.add_argument("--renode", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--panel", choices=tuple(panel_fixture.MODES), help="verify panel selection, transfer, or a failure fixture")
    mode.add_argument("--ring-frames", type=int, help="verify up to 4096 distinct scenes, including ring reuse")
    parser.add_argument("--model-stale-edge-rows", type=int, metavar="COUNT",
                        help="model each eye retaining dim edge rows after an otherwise clean PIO transfer")
    args = parser.parse_args()
    if args.model_stale_edge_rows is not None and (
            args.panel not in panel_fixture.HARDWARE_PIO or args.panel == "hardware-pio-unknown-id"
            or not 1 <= args.model_stale_edge_rows <= 96):
        parser.error("--model-stale-edge-rows requires a hardware PIO profile and a count from 1 to 96")
    frames = args.ring_frames
    if frames is not None and not 1 <= frames <= 4096:
        parser.error("--ring-frames must be between 1 and 4096")
    blackwall = (args.blackwall or HERE.parents[2] / "blackwall").resolve()
    if output("git", "-C", str(blackwall), "rev-parse", "HEAD").strip() != BLACKWALL_COMMIT:
        raise SystemExit(f"Expected Blackwall {BLACKWALL_COMMIT}")
    subprocess.run(["git", "-C", blackwall, "diff", "--quiet", "HEAD", "--", "models/stock24"], check=True)
    renode = (args.renode or blackwall / ".git/local/runtime/renode").resolve()
    destination = args.output.resolve()
    destination.mkdir(parents=True)
    env = dict(os.environ, XDG_CONFIG_HOME=str(destination / "config"))
    env.setdefault("DOTNET_GCHeapHardLimit", "0x30000000")
    env.setdefault("DOTNET_GCConserveMemory", "7")
    if f"Renode v{RENODE_VERSION}" not in output_env_version(renode, env):
        raise SystemExit(f"Expected Renode {RENODE_VERSION}")

    model = blackwall / "models/stock24"
    strict_source = (model / "strict.cs").read_text()
    prologue = model_prologue(strict_source)
    (destination / "nema-prologue.h").write_text(prologue)
    sources = (HERE / "display.c",)
    flags = ("-I", str(destination))
    if args.panel:
        panel_source = HERE / ("hardware/panel/panel-wire.c" if args.panel in panel_fixture.HARDWARE_PIO else "panel.c")
        sources += (HERE / "flat-scene.c", panel_source, HERE / "display-panel-test.c")
        if args.panel in panel_fixture.HARDWARE_PIO:
            flags += ("-I", str(HERE), "-DFACECLAW_PANEL_PIO_TEST")
            if args.panel in ("hardware-pio-sweep", "hardware-pio-startup"):
                flags += ("-DFACECLAW_PANEL_OFFSET_SWEEP",)
            if args.panel == "hardware-pio-startup":
                flags += ("-DFACECLAW_PANEL_STARTUP_BLACK",)
        flags += ("-DFACECLAW_DISPLAY_PANEL_TEST", "-DFACECLAW_APP_DISPLAY", "-DFACECLAW_PANEL_OUTPUT")
    elif frames:
        sources += (HERE / "flat-scene.c", HERE / "display-ring-test.c")
        flags += ("-DFACECLAW_DISPLAY_RING_TEST", "-DFACECLAW_APP_DISPLAY",
                  f"-DRING_TEST_FRAMES={frames}", f"-DRING_TEST_INTERVAL_US={RING_FRAME_INTERVAL_US}")
    else:
        flags += ("-DFACECLAW_DISPLAY_SMOKE",)
    flat, ram = build(destination, sources, flags)
    elf = destination / "faceclaw.elf"
    log = destination / "display.log"
    with tempfile.TemporaryDirectory(prefix="faceclaw-display-", dir="/tmp") as temporary:
        scratch = Path(temporary)
        temporary_files = scratch / "renode-temp"
        temporary_files.mkdir()
        env["TMPDIR"] = str(temporary_files)
        (scratch / "model").symlink_to(model, target_is_directory=True)
        (scratch / "image.bin").symlink_to(flat)
        (scratch / "output").symlink_to(destination, target_is_directory=True)
        board = scratch / "model/board.repl"
        common = f"OUTPUT = {str(scratch / 'output')!r}\n"
        if args.panel:
            configured_board = panel_fixture.board_source(board.read_text(), args.panel)
            board = scratch / "board.repl"
            board.write_text(configured_board)
            strict = panel_fixture.model_source(strict_source, args.panel)
            (scratch / "strict.cs").write_text(strict)
            observer = (common + f"FRAMES = {symbol(elf, 'panel_test_frames')}\n"
                        f"ERROR = {symbol(elf, 'panel_test_error')}\n"
                        f"VARIANT = {symbol(elf, 'panel_variant')}\n"
                        f"MODE = {symbol(elf, 'panel_test_mode')}\n"
                        f"MODE_VALUE = {panel_fixture.MODES[args.panel]}\n"
                        f"PIO_ROWS = {args.panel in panel_fixture.HARDWARE_PIO}\n"
                        + (HERE / "display-panel-observe.py").read_text())
        elif frames:
            observer = ring_observation(elf, frames)
        else:
            observer = (common + f"PHASE = {symbol(elf, 'display_phase')}\n"
                        f"WAKES = {symbol(elf, 'display_wakes')}\n" + (HERE / "display-observe.py").read_text())
        (scratch / "observe.py").write_text(observer)
        recipe = scratch / "display.resc"
        strict_file = scratch / ("strict.cs" if args.panel else "model/strict.cs")
        recipe.write_text(f"""include @{strict_file}
mach create "faceclaw-display"
machine LoadPlatformDescription @{board}
sysbus LoadBinary @{scratch}/image.bin 0x438000
cpu VectorTableOffset 0x438000
include @{scratch}/observe.py
quit
""")
        with log.open("w") as handle, subprocess.Popen(
            [renode, "--disable-gui", "--console", "-p", "-e", f"include @{recipe}"],
            env=env, stdin=subprocess.PIPE, stdout=handle, stderr=subprocess.STDOUT,
        ) as process:
            try:
                status = process.wait(timeout=max(60, frames or 0))
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                raise
            if status:
                raise subprocess.CalledProcessError(status, process.args)

    marker = "FACECLAW_PANEL" if args.panel else "FACECLAW_RING" if frames else "FACECLAW_DISPLAY"
    matches = re.findall(rf"^{marker} (.+)$", log.read_text(), re.M)
    if len(matches) != 1:
        raise SystemExit(f"Missing display observation. See {log}")
    records = json.loads(matches[0])
    receipt = dict(blackwall_commit=BLACKWALL_COMMIT, renode=RENODE_VERSION,
                   image_sha256=hashlib.sha256(flat.read_bytes()).hexdigest(), static_ram_bytes=ram)
    if args.panel:
        if args.panel in panel_fixture.HARDWARE_PIO and args.panel != "hardware-pio-unknown-id":
            captures = panel_check.validate_hardware_pio(
                records, destination, offset_sweep=args.panel != "hardware-pio",
                startup_black=args.panel == "hardware-pio-startup")
            if args.model_stale_edge_rows is not None:
                receipt["hypothetical_scanout"] = panel_check.model_stale_edge_rows(
                    captures, destination, args.model_stale_edge_rows)
        else:
            panel_check.validate(records, destination, args.panel, symbol(elf, "transfer"))
        receipt.update(profile=args.panel, **records)
    elif frames:
        # The pinned consumer requires the end pointer to be strictly inside the ring.
        capacity = (4096 - len(re.findall(r"0x[0-9a-f]+", prologue)) - 1) // 12
        validate_ring(records, frames, capacity)
        receipt.update(records)
    else:
        validate(records, destination)
        receipt.update(idle_interval_ms=30, phases=records)
    evidence = destination / "display.json"
    evidence.write_text(json.dumps(receipt, indent=2) + "\n")
    print(evidence)


if __name__ == "__main__":
    main()
