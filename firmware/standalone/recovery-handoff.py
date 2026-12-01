#!/usr/bin/env python3
"""Verify the pinned recovery bootloader's normal application handoff in Blackwall."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from recovery_support import run_renode
from smoke import BLACKWALL_COMMIT, RENODE_VERSION, output, output_env_version

BOOT_SHA = "7010d103d02a49333362ec185fb04c9657626f97cec5240063375d1c52e55a7e"
FACECLAW_APPLICATION_SHA = {
    44: "fe49137f6d196e8f278754b653cc61ee0d9727d3970a0922d424f0c289dfa7ce",
    45: "a71f5d3c3012c59db429645df4f91dcf4d0d28d0818ccb5b479ff6adfcc9246c",
}
BOOT_COMMIT = "42e27e9c999a340e8b7af406b83a52dc56fcf926"


def specialize_board(board):
    edits = [
        ("chipRevision: 35", "chipRevision: 33"),
        ("bootReadPc: 0x42e582", "bootReadPc: 0x42e572"),
        ("startupPc: 0x44ac6c", "startupPc: 0x44a962"),
        ("setterEntry: 0x483708", "setterEntry: 0x480d54"),
        ("halStorage: true", "halStorage: true\n    b0TonConfiguration: true"),
        ("guard_iom7_tail: Miscellaneous.BlackwallG2StartupFixture @ sysbus 0x40057400\n",
         "guard_iom7_tail: Miscellaneous.BlackwallG2StartupFixture @ sysbus 0x40057400\n    info1TrimRevision: 1\n"),
    ]
    for old, new in edits:
        if board.count(old) != 1:
            raise ValueError(f"Unexpected Blackwall model anchor: {old}")
        board = board.replace(old, new)
    return board


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blackwall", required=True, type=Path)
    parser.add_argument("--renode", required=True, type=Path)
    parser.add_argument("--bootloader", required=True, type=Path)
    parser.add_argument("--application", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--physical-elf", type=Path,
                      help="check a physical MRAM build through transport entry")
    for revision in FACECLAW_APPLICATION_SHA:
        mode.add_argument(f"--faceclaw-rev{revision}", dest="faceclaw_revision",
                          action="store_const", const=revision,
                          help=f"observe the pinned Faceclaw/{revision} reset through early initialization")
    args = parser.parse_args()

    boot = args.bootloader.read_bytes()
    if len(boot) != 159744 or hashlib.sha256(boot).hexdigest() != BOOT_SHA:
        raise SystemExit("Expected the reviewed 2.3.2.14 recovery bootloader binary")
    app = args.application.read_bytes()
    if not 8 <= len(app) <= 0x3c0000:
        raise SystemExit("Application does not fit the modeled main slot")
    stack, reset = struct.unpack_from("<II", app)
    early_init = 0x43a18a if args.faceclaw_revision else None
    report_address = 0x20080000
    expected_stack = 0x20082000
    if args.physical_elf:
        with tempfile.TemporaryDirectory(prefix="faceclaw-elf-check-") as temp:
            flat = Path(temp) / "faceclaw.bin"
            subprocess.run(["llvm-objcopy", "-O", "binary", args.physical_elf, flat], check=True)
            if flat.read_bytes() != app:
                raise SystemExit("Physical ELF does not match the application image")
        symbols = {name: int(address, 16) for address, _, name in
                   (line.split() for line in output("llvm-nm", str(args.physical_elf)).splitlines())}
        expected_stack = symbols["stack_top"]
        report_address = symbols["report"]
        early_init = symbols["transport_run"] & ~1
    if args.faceclaw_revision:
        if hashlib.sha256(app).hexdigest() != FACECLAW_APPLICATION_SHA[args.faceclaw_revision] or (stack, reset) != (0x2007fb00, 0x601a3f):
            raise SystemExit(f"Expected the pinned Faceclaw/{args.faceclaw_revision} application and reset vector")
    elif stack != expected_stack or not (reset & 1) or not 0x438400 <= reset < 0x438000 + len(app):
        raise SystemExit("Invalid standalone application startup vectors")

    blackwall = args.blackwall.resolve()
    if output("git", "-C", str(blackwall), "rev-parse", "HEAD").strip() != BLACKWALL_COMMIT:
        raise SystemExit(f"Expected Blackwall {BLACKWALL_COMMIT}")
    subprocess.run([
        "git", "-C", blackwall, "diff", "--quiet", "HEAD", "--", "models/stock24", "tools",
    ], check=True)
    sys.path.insert(0, str(blackwall / "tools"))
    from verify_b0_ton_profile import bind_b0_ton
    from verify_info1_trim_profile import bind_trim_profile

    model = blackwall / "models/stock24"
    boot_points = [("boot-reset", 0x432ca2), ("boot-manager", 0x42e640),
                   ("patched-manager", 0x4354a8), ("handoff", 0x42dfd8),
                   ("main-reset", reset & ~1)]
    stop = ""
    if early_init is not None:
        boot_points.append(("transport-entry" if args.physical_elf else "faceclaw-early-init", early_init))
        stop = f"def stop_at_early_init(cpu, addr): cpu.IsHalted = True\ncpu.AddHook({early_init}, stop_at_early_init)"
    destination = args.output.resolve()
    destination.mkdir(parents=True)
    renode = args.renode.resolve()
    env = dict(os.environ, XDG_CONFIG_HOME=str(destination / "config"))
    if f"Renode v{RENODE_VERSION}" not in output_env_version(renode, env):
        raise SystemExit(f"Expected Renode {RENODE_VERSION}")

    with tempfile.TemporaryDirectory(prefix="faceclaw-handoff-", dir="/tmp") as work:
        scratch = Path(work)
        temp = scratch / "renode-temp"
        temp.mkdir()
        env["TMPDIR"] = str(temp)
        (scratch / "board.repl").write_text(specialize_board((model / "board.repl").read_text()))
        (scratch / "strict.cs").write_text(bind_b0_ton(bind_trim_profile((model / "strict.cs").read_text())))
        (scratch / "boot.bin").write_bytes(boot)
        (scratch / "main.bin").write_bytes(app)
        for name, size in (("itcm", 262144), ("sram", 3670016)):
            (scratch / f"{name}.bin").write_bytes(b"\xa5" * size)
        (scratch / "observe.py").write_text(f"""
import json
import clr
from Antmicro.Renode.Core import EmulationManager
from Antmicro.Renode.Time import TimeInterval
from Antmicro.Renode.Utilities import TypeManager
clr.AddReference(TypeManager.Instance.GetTypeByName('Antmicro.Renode.Peripherals.Miscellaneous.BlackwallMemoryPolicy').Assembly)
from Antmicro.Renode.Peripherals.Miscellaneous import BlackwallMemoryPolicy, BlackwallSystemControl, BlackwallExecutionObserver
m = monitor.Machine
bus = m.SystemBus
cpu = m['sysbus.cpu']
policy = BlackwallMemoryPolicy(m, cpu, m['sysbus.main'], m['sysbus.itcm'], {len(app)})
policy.BindBootImage(m['sysbus.boot'], {len(boot)})
policy.Attach()
BlackwallSystemControl(m, cpu, m['sysbus.nvic'], True, True, True).Attach()
guard = m['sysbus.guard']
guard.Mspi1Config.AttachRetentionPower(guard.Mspi1Power)
observer = BlackwallExecutionObserver(cpu, 128)
for label, address in {boot_points!r}:
    observer.AddPoint(label, address)
{stop}
EmulationManager.Instance.CurrentEmulation.RunFor(TimeInterval.FromMicroseconds(4000000))
report = [int(bus.ReadDoubleWord({report_address} + offset)) for offset in (0, 4, 8, 12)]
faults = [int(bus.ReadDoubleWord(address)) for address in (0xe000ed28, 0xe000ed2c)]
print('RECOVERY_HANDOFF ' + json.dumps(dict(report=report, faults=faults,
    violations=int(policy.Violations), points=[(str(p.Label), int(p.Hits)) for p in observer.Points])))
""")
        recipe = scratch / "run.resc"
        recipe.write_text(f"""include @{scratch}/strict.cs
mach create "standalone-recovery-handoff"
machine LoadPlatformDescription @{scratch}/board.repl
sysbus LoadBinary @{scratch}/itcm.bin 0
sysbus LoadBinary @{scratch}/sram.bin 0x20000000
sysbus LoadBinary @{scratch}/main.bin 0x438000
sysbus LoadBinary @{scratch}/boot.bin 0x410000
cpu VectorTableOffset 0x410000
include @{scratch}/observe.py
quit
""")
        log = destination / "handoff.log"
        run_renode(renode, recipe, log, env, timeout=75)

    prefix = "RECOVERY_HANDOFF "
    observations = [json.loads(line[len(prefix):]) for line in log.read_text().splitlines() if line.startswith(prefix)]
    expected = dict(report=[0x46434c57, 1, 15, 0], faults=[0, 0], violations=0,
                    points=[[label, 1] for label, _ in boot_points])
    if args.physical_elf:
        expected["report"] = [0x46434c57, 0, 0, 0]
    if args.faceclaw_revision and len(observations) == 1:
        expected["report"] = observations[0]["report"]  # This application has no standalone boot report.
    if observations != [expected]:
        raise SystemExit(f"Unexpected handoff result {observations!r}. See {log}")
    receipt = dict(blackwall_commit=BLACKWALL_COMMIT, renode=RENODE_VERSION, board="synthetic B0 trim1",
                   bootloader_commit=BOOT_COMMIT, bootloader_sha256=BOOT_SHA,
                   application_sha256=hashlib.sha256(app).hexdigest(), **expected)
    if args.faceclaw_revision:
        del receipt["report"]
        receipt["scope"] = f"recovery handoff and Faceclaw/{args.faceclaw_revision} reset through early initialization"
    evidence = destination / "handoff.json"
    evidence.write_text(json.dumps(receipt, indent=2) + "\n")
    print(evidence)


if __name__ == "__main__":
    main()
