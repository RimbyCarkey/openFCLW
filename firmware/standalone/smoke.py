#!/usr/bin/env python3
"""Build and boot the standalone main image twice on Blackwall's G2 model."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

SOURCE = Path(__file__).resolve().parent
LLVM_VERSION = "23.1.5"
BLACKWALL_COMMIT = "0f6c94fbbb7681b48faecfa8566e692f874e8dd4"
RENODE_VERSION = "1.17.0"


def output(*command):
    return subprocess.check_output(command, text=True, stderr=subprocess.STDOUT)


def require_version(tool):
    if not re.search(rf"\b{re.escape(LLVM_VERSION)}\b", output(tool, "--version")):
        raise SystemExit(f"{tool} must be LLVM {LLVM_VERSION}")


def build(directory, extra_sources=(), flags=(), link_flags=(), source_flags=None):
    for tool in ("clang", "ld.lld", "llvm-objcopy", "llvm-nm"):
        require_version(tool)
    objects = []
    for source in (SOURCE / "startup.c", *extra_sources):
        obj = directory / (source.stem + ".o")
        subprocess.run([
            "clang", "--target=arm-none-eabi", "-mcpu=cortex-m55", "-mthumb",
            "-mfloat-abi=soft", "-ffreestanding", "-fno-builtin", "-Wall", "-Wextra",
            "-Werror", "-Oz", *flags, *(source_flags or {}).get(source, ()), "-c", source, "-o", obj,
        ], check=True)
        objects.append(obj)
    elf = directory / "faceclaw.elf"
    flat = directory / "faceclaw.bin"
    subprocess.run([
        "ld.lld", "-T", SOURCE / "application.ld", "-Map", directory / "faceclaw.map",
        *link_flags, "-o", elf, *objects,
    ], check=True)
    subprocess.run(["llvm-objcopy", "-O", "binary", elf, flat], check=True)
    ram = re.search(r"^([0-9a-f]+) A static_ram_bytes$", output("llvm-nm", str(elf)), re.M)
    if ram is None:
        raise SystemExit("Link map is missing static RAM accounting")
    return flat, int(ram[1], 16)


def boot(renode, args, log, env):
    with log.open("w") as handle:
        subprocess.run([
            renode, "--disable-gui", "--console", "-p", "-e", f"include @{args}",
        ], stdin=subprocess.DEVNULL, stdout=handle, stderr=subprocess.STDOUT,
            env=env, timeout=60, check=True)
    records = re.findall(r"^FACECLAW_BOOT_REPORT ([0-9a-f ]+)$", log.read_text(), re.M)
    expected = "46434c57 00000001 0000000f 00000000 00000000 00000000"
    if records != [expected]:
        raise SystemExit(f"Unexpected boot report {records!r}. See {log}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blackwall", type=Path, help="Blackwall checkout (defaults to the sibling checkout)")
    parser.add_argument("--renode", type=Path, help="Renode executable (defaults to the local Blackwall runtime)")
    parser.add_argument("--output", type=Path, required=True, help="New directory for build and boot evidence")
    args = parser.parse_args()
    blackwall = (args.blackwall or SOURCE.parents[2] / "blackwall").resolve()
    head = output("git", "-C", str(blackwall), "rev-parse", "HEAD").strip()
    if head != BLACKWALL_COMMIT:
        raise SystemExit(f"Expected Blackwall {BLACKWALL_COMMIT}, got {head}")
    model = blackwall / "models/stock24"
    subprocess.run([
        "git", "-C", blackwall, "diff", "--quiet", "HEAD", "--", "models/stock24",
    ], check=True)
    renode = (args.renode or blackwall / ".git/local/runtime/renode").resolve()
    directory = args.output.resolve()
    directory.mkdir(parents=True)
    flat, static_ram = build(directory)
    data = flat.read_bytes()
    stack, reset = struct.unpack_from("<II", data)
    if stack != 0x20082000 or not reset & 1 or not 0x438400 <= reset < 0x438000 + len(data):
        raise SystemExit("Invalid startup vectors in the flat image")

    env = dict(os.environ, XDG_CONFIG_HOME=str(directory / "config"))
    if f"Renode v{RENODE_VERSION}" not in output_env_version(renode, env):
        raise SystemExit(f"Expected Renode {RENODE_VERSION}")

    with tempfile.TemporaryDirectory(prefix="faceclaw-smoke-", dir="/tmp") as temporary:
        scratch = Path(temporary)
        temporary_files = scratch / "renode-temp"
        temporary_files.mkdir()
        env["TMPDIR"] = str(temporary_files)
        # Renode monitor @paths cannot contain spaces. Use temporary aliases.
        (scratch / "model").symlink_to(model, target_is_directory=True)
        (scratch / "image.bin").symlink_to(flat)
        shutil.copyfile(SOURCE / "observe.py", scratch / "observe.py")
        recipe = scratch / "boot.resc"
        recipe.write_text(
            f"include @{scratch}/model/strict.cs\n"
            'mach create "faceclaw-standalone"\n'
            f"machine LoadPlatformDescription @{scratch}/model/board.repl\n"
            f"sysbus LoadBinary @{scratch}/image.bin 0x438000\n"
            "cpu VectorTableOffset 0x438000\n"
            f"include @{scratch}/observe.py\n"
            "quit\n"
        )
        for index in (1, 2):
            boot(renode, recipe, directory / f"boot-{index}.log", env)

    result = {
        "blackwall_commit": head, "llvm": LLVM_VERSION, "renode": RENODE_VERSION,
        "image_sha256": hashlib.sha256(data).hexdigest(), "image_bytes": len(data),
        "static_ram_bytes": static_ram, "stack_reserved_bytes": 1024,
        "startup_marker": "0x46434c57", "timer_interrupts_per_boot": 1,
        "timer_exception": 15, "faults": 0, "clean_boots": 2,
    }
    evidence = directory / "report.json"
    evidence.write_text(json.dumps(result, indent=2) + "\n")
    print(evidence)


def output_env_version(renode, env):
    return subprocess.check_output([renode, "--version"], env=env, text=True, timeout=15)


if __name__ == "__main__":
    main()
