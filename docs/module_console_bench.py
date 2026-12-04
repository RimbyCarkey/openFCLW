"""Local, allowlisted module-console actions for the CachyOS bench."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
REPO = Path(os.environ.get("OPENFCLW_BENCH_REPO", ROOT.parent / "faceclaw-g2-firmware")).resolve()
STEREO = ROOT / "firmware/standalone/hardware/stereo"
RECOVERY = Path(os.environ.get("FACECLAW_RECOVERY", ROOT.parent / "outputs/faceclaw-rev44-recovery/recovery-tool")).resolve()
DEPS = REPO / "build/dock-compare/deps"
WEBFLASHER = Path(os.environ.get("FACECLAW_WEBFLASHER", DEPS / "webflasher")).resolve()
PORT = os.environ.get("FACECLAW_CASE_PORT", "/dev/faceclaw-case")
BENCH = REPO / "build/module-console"
SIDES = ("left", "right")
PROFILES = {"daily": "Daily full-panel", "ram": "Connected full-panel RAM", "brightness": "openCFW brightness (offline build)"}
OFFLINE = "m23-daily-offline-rebuild-dec04.json"
DAILY_BASE = "8ed94bd5b704ef7c362c6930e162215735ec0d6c"


def write_json(path, record):
    temp = path.with_suffix(".tmp")
    temp.write_text(json.dumps(record, indent=2) + "\n")
    temp.replace(path)


def read_json(path):
    return json.loads(path.read_text())


def checked_file(path, expected):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != expected:
        raise RuntimeError(f"Checksum mismatch for {path.name}.")
    return data


def recovery_imports():
    sys.path[:0] = [str(STEREO), str(RECOVERY / "tools"), str(WEBFLASHER / "scripts")]


def case_status():
    from g2_case_pogo_flasher import (
        _drain_case_console, _open_case_console, parse_case_restore_evidence,
    )

    with _open_case_console(PORT) as serial:
        _drain_case_console(serial, 0.25)
        serial.reset_input_buffer()
        serial.write(b"DEA0\n")
        serial.flush()
        banner = _drain_case_console(serial, 0.9)
        serial.reset_input_buffer()
        serial.write(b"DEA3\n")
        serial.flush()
        telemetry = _drain_case_console(serial, 1.0)
    verified = parse_case_restore_evidence(banner + telemetry, require_reset_confirmation=False)
    result = {name: verified[name] for name in ("case_version", "left_present", "right_present")}
    fields = dict(re.findall(rb"\b(vol|pct|open|usb|cur|temp):(-?\d+)", telemetry))
    for name in ("vol", "pct", "open", "usb", "cur", "temp"):
        result[name] = int(fields[name.encode()]) if name.encode() in fields else None
    charging = re.findall(rb"Charging status\(([0-9a-fA-F]+)\)", telemetry)
    if charging:
        result["charging_raw"] = charging[-1].decode("ascii")
    return result


def require_seated():
    state = case_status()
    if not state["left_present"] or not state["right_present"]:
        raise RuntimeError("Seat both temples before starting this operation.")
    return state


def expected_pair(pair, kind):
    manifest = read_json(pair / "manifest.json")
    result = {}
    for side in SIDES:
        expected = manifest["images"][side]
        if kind == "daily":
            approval = read_json(ROOT / "evidence" / OFFLINE)
            expected = approval["images"][side]["sha256"]
        elif kind == "hybrid":
            approval = read_json(ROOT / "evidence/m23-installed-hybrid-daily-capture.json")
            expected = approval["temples"][side]["application_sha256"]
        if manifest["images"][side] != expected:
            raise RuntimeError(f"Unexpected {side} hash in the {kind} build manifest.")
        raw = checked_file(pair / side / "faceclaw.bin", expected)
        if kind in ("daily", "hybrid"):
            if (manifest.get("application_base") != 0x438000 or
                    manifest.get("bond_mram") != {"start": 0x447F80, "length": 128} or
                    len(raw) != 65536 or any(raw[-128:])):
                raise RuntimeError(f"Invalid {side} application size or bond journal layout.")
        elif manifest.get("application_base") is not None or not manifest.get("seed_ram_bonds"):
            raise RuntimeError("The RAM loader requires the connected, bond-seeded RAM recipe.")
        result[side] = {"sha256": expected, "bytes": len(raw)}
    return result


def daily_reference():
    if BENCH.joinpath("daily-pointer.json").exists():
        return Path(read_json(BENCH / "daily-pointer.json")["pair"])
    pairs = sorted(REPO.glob("build/build-daily-offline.*/images"))
    for pair in pairs:
        try:
            expected_pair(pair, "daily")
        except (OSError, ValueError, KeyError, RuntimeError):
            continue
        return pair
    raise RuntimeError("Build the verified Daily profile first.")


def build(profile, job):
    output = job / "pair"
    common = ["--output", str(output), "--zlib-source", str(DEPS / "zlib"),
              "--cordio-archive", str(DEPS / "cordio.tar.gz")]
    if profile == "daily":
        src = job / "source"
        approval = read_json(ROOT / "evidence" / OFFLINE)
        patch = ROOT / approval["inputs"]["overlay"]
        checked_file(patch, approval["inputs"]["overlay_sha256"])
        assets = Path(os.environ.get("OPENFCLW_HACK_ASSETS",
                                      REPO / "build/hybrid-menu.7wAWLt/assets")).resolve()
        checked_file(assets / "hack-lab-atlas.inc", approval["inputs"]["hack_atlas_sha256"])
        subprocess.run(["git", "-C", ROOT, "worktree", "add", "--detach", src, DAILY_BASE], check=True)
        try:
            subprocess.run(["git", "-C", src, "apply", "--check", patch], check=True)
            subprocess.run(["git", "-C", src, "apply", patch], check=True)
            options = ["--pair-index", "130", "--application-image", "--persistent-bonds",
                       "--scene-cache", "--install-scene-cache", "--hack-lab-assets", str(assets),
                       "--daily-als-telemetry", "--full-panel", "--full-panel-wake-cache"]
            subprocess.run([sys.executable, src / STEREO.relative_to(ROOT) / "build.py",
                            *common, *options], cwd=src, check=True, timeout=180)
        finally:
            subprocess.run(["git", "-C", ROOT, "worktree", "remove", "--force", src], check=True)
        images = expected_pair(output, "daily")
        write_json(BENCH / "daily-pointer.json", {"pair": str(output)})
    else:
        options = ["--awake-touch", "--panel-crystal-delays", "--touch-wait-rx", "--touch-wait-cmdact",
                   "--no-forced-disconnect", "--full-panel", "--daily-als-telemetry", "--run-ticks", "12000"]
        if profile == "ram":
            options += ["--pair-index", "130", "--seed-ram-bonds", "--case-uart", "both",
                        "--connected-wake-fallback"]
        else:
            options += ["--pair-index", "129", "--opencfw-brightness", "--opencfw-panel-max-luminance", "7100"]
        subprocess.run([sys.executable, STEREO / "build.py", *common, *options],
                       cwd=ROOT, check=True, timeout=180)
        if profile == "ram":
            images = expected_pair(output, "ram")
            write_json(BENCH / "ram-pointer.json", {"pair": str(output)})
        else:
            manifest = read_json(output / "manifest.json")
            images = {side: {"sha256": manifest["images"][side],
                             "bytes": (output / side / "faceclaw.bin").stat().st_size} for side in SIDES}
    return {"profile": PROFILES[profile], "images": images, "message": "Both images built and checked."}


def rollback_path():
    configured = os.environ.get("OPENFCLW_REV45")
    if configured:
        return Path(configured).resolve()
    pointer = (REPO / "build/case-uart-installed-current").read_text().strip()
    return (REPO / (REPO / pointer / "rev45-path").read_text().strip()).resolve()


def recovery_environment():
    return {**os.environ, "FACECLAW_WEBFLASHER": str(WEBFLASHER), "FACECLAW_CASE_PORT": PORT,
            "PYTHONPATH": os.pathsep.join(map(str, (STEREO, RECOVERY / "tools", WEBFLASHER / "scripts")))}


def run_recovery(script, *args):
    subprocess.run([sys.executable, STEREO / script, *args], cwd=RECOVERY,
                   env=recovery_environment(), check=True)


def inspect(job):
    from g2patch import link, recovery
    from install import BOOT_SHA, REV45_SHA, PROGRAMS
    from observed_case import prepare

    case = require_seated()
    daily = daily_reference()
    expected_pair(daily, "daily")
    hybrid = Path(os.environ.get("OPENFCLW_HYBRID_PAIR",
                                 REPO / "build/hybrid-menu.7wAWLt/daily-ready")).resolve()
    if hybrid.is_dir():
        expected_pair(hybrid, "hybrid")
    rollback = recovery.application(checked_file(rollback_path(), REV45_SHA))
    boot = checked_file(RECOVERY / "build/bootloader.bin", BOOT_SHA)
    dump = recovery.load_program("dump")
    if hashlib.sha256(dump).hexdigest() != PROGRAMS["dump"]:
        raise RuntimeError("Recovery read helper hash mismatch.")
    result = {}
    os.chdir(RECOVERY)
    for side in SIDES:
        side_dir = job / ("inspect-" + side)
        side_dir.mkdir()
        bridge = prepare(WEBFLASHER, side_dir)
        original_loader = link.load_case_image
        try:
            link.load_case_image = lambda: bridge
            with link.CaseLink(PORT, side_dir / "session", side, stream_transactions=True) as session:
                try:
                    reader = recovery.Recovery(recovery.Client(session.exchange), {"dump": dump})
                    if (reader.read(0x410000, len(boot)) != boot or
                            reader.read(recovery.UPDATE_FLAG, 4) != b"\xff" * 4):
                        raise RuntimeError(f"Recovery bootloader or OTA flag check failed on {side}.")
                    installed = reader.read(recovery.APP_BASE, 65408)
                    expected = {"Daily full-panel": (daily / side / "faceclaw.bin").read_bytes()[:65408],
                                "Rev 45": rollback[:65408]}
                    if hybrid.is_dir():
                        expected["Daily hybrid"] = (hybrid / side / "faceclaw.bin").read_bytes()[:65408]
                    result[side] = next((name for name, code in expected.items() if installed == code), "Unknown")
                finally:
                    session.continue_boot()
        finally:
            link.load_case_image = original_loader
        if not session.report.get("route_restored") or not session.report.get("continued"):
            raise RuntimeError(f"Normal boot restoration unconfirmed on {side}.")
    return case, result, daily, hybrid


def flash_daily(job):
    case, installed, daily, hybrid = inspect(job)
    if "Unknown" in installed.values():
        raise RuntimeError("Installed firmware was unrecognized. No write started.")
    receipt = {"case": case, "before": installed, "verified": [], "written": []}
    rollback = rollback_path()
    for side in SIDES:
        if installed[side] == "Daily full-panel":
            receipt["verified"].append(side)
            continue
        options = ["--upgrade-from", hybrid] if installed[side] == "Daily hybrid" else []
        receipt["current_side"] = side
        write_json(job / "flash-progress.json", receipt)
        run_recovery("install.py", "install", side, "--pair", daily, "--rollback", rollback,
                     "--out", job / ("install-" + side), *options)
        receipt["written"].append(side)
        write_json(job / "flash-progress.json", receipt)
        run_recovery("install.py", "verify-boot", side, "--pair", daily, "--rollback", rollback,
                     "--out", job / ("verify-" + side))
        receipt["verified"].append(side)
        receipt.pop("current_side", None)
        write_json(job / "flash-progress.json", receipt)
    return {**receipt, "message": ("Daily flash verified on both temples." if receipt["written"]
                                    else "Both temples already matched Daily. No write performed.")}


def ram_action(job, load):
    require_seated()
    state_path = BENCH / "active-ram.json"
    state = read_json(state_path) if state_path.exists() else None
    if load:
        if state:
            raise RuntimeError("Return the existing RAM session to installed firmware first.")
        build_path = Path(read_json(BENCH / "ram-pointer.json")["pair"])
        pair = job / "ram"
        shutil.copytree(build_path, pair, ignore=shutil.ignore_patterns("*.o", "*.su", "*.map", "*.elf", "src"))
        expected_pair(pair, "ram")
        daily = daily_reference()
        expected_pair(daily, "daily")
        state = {"pair": str(pair), "daily": str(daily), "pending": []}
    elif not state:
        raise RuntimeError("There is no tracked RAM session to release.")
    else:
        pair, daily = Path(state["pair"]), Path(state["daily"])
        expected_pair(pair, "ram")
        expected_pair(daily, "daily")

    phase = "boot" if load else "readback"
    (pair / "phase").write_text(phase + "\n")
    for side in SIDES if load else tuple(state["pending"]):
        if load:
            state["pending"].append(side)
            write_json(state_path, state)
        elif (pair / side / phase).exists():
            (pair / side / phase).rename(job / ("prior-" + side))
        run_recovery("hardware.py", pair / side, "--installed-development-baseline", daily)
        if not load:
            state["pending"].remove(side)
            write_json(state_path, state)
    if not load:
        state_path.unlink()
    return {"message": ("Both RAM images loaded. Use Return to installed firmware after the test."
                        if load else "Both temples returned to installed firmware.")}


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("case", "build", "identify", "flash-daily", "ram-load", "ram-return"))
    parser.add_argument("job", type=Path)
    parser.add_argument("--profile", choices=PROFILES, default="daily")
    args = parser.parse_args()
    recovery_imports()
    if (BENCH / "active-ram.json").exists() and args.action in ("flash-daily", "identify"):
        raise RuntimeError("Return the active RAM session before probing or flashing the installed application.")
    if args.action == "case":
        result = {"case": case_status(), "message": "Fresh case readings."}
    elif args.action == "build":
        result = build(args.profile, args.job)
    elif args.action == "identify":
        case, installed, _, _ = inspect(args.job)
        result = {"case": case, "installed": installed, "message": "Both temples returned to normal boot."}
    elif args.action == "flash-daily":
        result = flash_daily(args.job)
    else:
        result = ram_action(args.job, args.action == "ram-load")
    write_json(args.job / "result.json", result)


if __name__ == "__main__":
    main()
