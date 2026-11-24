#!/usr/bin/env python3
"""Build the standalone display target and verify a frame, blank and wake in Blackwall."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import zlib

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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blackwall", type=Path)
    parser.add_argument("--renode", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    blackwall = (args.blackwall or HERE.parents[2] / "blackwall").resolve()
    if output("git", "-C", str(blackwall), "rev-parse", "HEAD").strip() != BLACKWALL_COMMIT:
        raise SystemExit(f"Expected Blackwall {BLACKWALL_COMMIT}")
    subprocess.run(["git", "-C", blackwall, "diff", "--quiet", "HEAD", "--", "models/stock24"], check=True)
    renode = (args.renode or blackwall / ".git/local/runtime/renode").resolve()
    destination = args.output.resolve()
    destination.mkdir(parents=True)
    env = dict(os.environ, XDG_CONFIG_HOME=str(destination / "config"))
    if f"Renode v{RENODE_VERSION}" not in output_env_version(renode, env):
        raise SystemExit(f"Expected Renode {RENODE_VERSION}")

    model = blackwall / "models/stock24"
    (destination / "nema-prologue.h").write_text(model_prologue((model / "strict.cs").read_text()))
    flat, ram = build(destination, (HERE / "display.c",), ("-DFACECLAW_DISPLAY_SMOKE", "-I", str(destination)))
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
        (scratch / "observe.py").write_text(
            f"OUTPUT = {str(scratch / 'output')!r}\n"
            f"PHASE = {symbol(elf, 'display_phase')}\n"
            f"WAKES = {symbol(elf, 'display_wakes')}\n" + (HERE / "display-observe.py").read_text()
        )
        recipe = scratch / "display.resc"
        recipe.write_text(f"""include @{scratch}/model/strict.cs
mach create "faceclaw-display"
machine LoadPlatformDescription @{scratch}/model/board.repl
sysbus LoadBinary @{scratch}/image.bin 0x438000
cpu VectorTableOffset 0x438000
include @{scratch}/observe.py
quit
""")
        with log.open("w") as handle:
            subprocess.run([renode, "--disable-gui", "--console", "-p", "-e", f"include @{recipe}"],
                           env=env, stdin=subprocess.DEVNULL, stdout=handle, stderr=subprocess.STDOUT,
                           timeout=60, check=True)

    matches = re.findall(r"^FACECLAW_DISPLAY (.+)$", log.read_text(), re.M)
    if len(matches) != 1:
        raise SystemExit(f"Missing display observation. See {log}")
    records = json.loads(matches[0])
    validate(records, destination)
    evidence = destination / "display.json"
    evidence.write_text(json.dumps(dict(blackwall_commit=BLACKWALL_COMMIT, renode=RENODE_VERSION,
                                        image_sha256=hashlib.sha256(flat.read_bytes()).hexdigest(),
                                        static_ram_bytes=ram, idle_interval_ms=30, phases=records), indent=2) + "\n")
    print(evidence)


if __name__ == "__main__":
    main()
