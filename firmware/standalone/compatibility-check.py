#!/usr/bin/env python3
"""Verify the Faceclaw/44 patch inventory and the phone settings boundary."""
import argparse
from binascii import crc_hqx
import hashlib
import io
import json
from pathlib import Path
import re
import subprocess
import tarfile
import tempfile

HERE = Path(__file__).resolve().parent
UPSTREAM = "2e4dd01677783826c582bd539341d579a7332b4e"
PHONE = "8daa61dc7cee3c03c54ce0a91fa02506951e7a06"
G2FLASH = "e42c34b9505c73f06498ebf8fb451cf649a775b5"
KOTLIN = "native/kotlin/shared/src/commonMain/kotlin/com/faceclaw/app"
MANIFEST = "app/g2/firmware/cfw-patches.ts"


def git_file(repo, revision, path):
    return subprocess.check_output(["git", "-C", repo, "show", f"{revision}:{path}"], text=True)


def phone_manifest(repo, revision):
    source = git_file(repo, revision, MANIFEST)
    payload = source.split("export const CFW_PATCH_SET: FirmwarePatchSet = ", 1)[1]
    value, _ = json.JSONDecoder().raw_decode(payload)
    return value


def check_inventory(args):
    origin = json.loads(git_file(args.g2flash, G2FLASH, "patches/cfw_patches.json"))
    manifest = {"base": origin["base"], "baseSha256": origin["base_sha256"],
                "outputSha256": origin["output_sha256"], "patches": origin["patches"]}
    if manifest != phone_manifest(args.upstream, UPSTREAM) or manifest != phone_manifest(args.phone, PHONE):
        raise ValueError("The pinned Faceclaw manifests differ from g2flash")
    if '"Faceclaw/44"' not in git_file(args.g2flash, G2FLASH, "patches/settings_ext.c"):
        raise ValueError("Pinned extension reports a different revision")
    doc = (HERE.parents[1] / "docs/faceclaw-44-compatibility.md").read_text()
    rows = re.findall(r"^\| `0x([a-f0-9]+)` \| [^|]+ \| `([^`]+)`", doc, re.M)
    offsets = [int(offset, 16) for offset, _ in rows]
    if len(offsets) != len(set(offsets)) or offsets != [op["offset"] for op in origin["patches"]]:
        raise ValueError("Inventory rows must cover every manifest operation in order")
    paths = {name for _, cell in rows for name in cell.split(" / ") if "." in name}
    sources = {name: git_file(args.g2flash, G2FLASH, f"patches/{name}") for name in paths}
    for _, cell in rows:
        parts = cell.split(" / ")
        if len(parts) == 2 and "." not in parts[1] and not re.search(
                rf"\b{re.escape(parts[1])}\b", sources[parts[0]]):
            raise ValueError(f"Missing pinned source entry: {cell}")

    stock = bytearray(args.stock.read_bytes())
    if hashlib.sha256(stock).hexdigest() != manifest["baseSha256"]:
        raise ValueError("Stock package does not match the pinned base")
    for op in origin["patches"]:
        offset = op["offset"]
        before, after = bytes.fromhex(op["old"]), bytes.fromhex(op["new"])
        if not before and offset != len(stock):
            raise ValueError(f"Append operation at an unexpected offset {offset:#x}")
        if stock[offset:offset + len(before)] != before:
            raise ValueError(f"Patch preimage mismatch at {offset:#x}")
        stock[offset:offset + len(before)] = after
    if hashlib.sha256(stock).hexdigest() != manifest["outputSha256"]:
        raise ValueError("Offline patched output did not match the published hash")
    return dict(patch_operations=len(offsets), stock_sha256=manifest["baseSha256"],
                patched_sha256=manifest["outputSha256"])


def check_phone(args, scratch):
    sources = [f"{KOTLIN}/g2protocol/{name}.kt" for name in ("BleProtocol", "CfwMessageType")]
    sources.extend(f"{KOTLIN}/util/{name}.kt" for name in ("ByteSink", "CollectionUtils"))
    ts = "app/g2/firmware-compat.ts"
    ts_test = "tests/firmware-compat.test.cjs"
    files = [*sources, ts, ts_test, f"{KOTLIN}/g2protocol/session"]
    archive = subprocess.check_output(["git", "-C", args.phone, "archive", PHONE, "--", *files])
    with tarfile.open(fileobj=io.BytesIO(archive)) as tree:
        tree.extractall(scratch, filter="data")
    subprocess.run(["git", "apply", "--unidiff-zero", HERE / "android-sustained-display.patch"],
                   cwd=scratch, check=True)

    wire = []
    for name, flags in (("settings", []), ("standalone", ["-DFACECLAW_APP_DISPLAY"])):
        binary = scratch / name
        subprocess.run([
            "clang", "-Wall", "-Wextra", "-Werror", "-DFACECLAW_LIVE_HCI", *flags,
            HERE / "ble-session.c", HERE / "session-controls.c",
            HERE / "compatibility-settings-fixture.c", "-o", binary,
        ], check=True)
        frames = subprocess.check_output([binary], text=True).splitlines()
        if len(frames) != 2:
            raise ValueError("Expected two firmware settings ACKs")
        for frame in frames:
            payload = bytes.fromhex(frame)[20:]
            if crc_hqx(payload[:-2], 0xffff) != int.from_bytes(payload[-2:], "little"):
                raise ValueError("Firmware settings ACK CRC mismatch")
        wire.extend(frames)

    classes = scratch / "classes"
    subprocess.run([
        args.kotlinc, *(scratch / file for file in sources),
        scratch / f"{KOTLIN}/g2protocol/session/StandaloneDisplayProfile.kt",
        HERE / "compatibility-settings-check.kt", "-d", classes,
    ], check=True)
    subprocess.run([args.kotlin, "-classpath", classes, "com.faceclaw.app.CompatibilitySettingsCheck", *wire], check=True)

    subprocess.run([
        args.tsc, "--target", "ES2022", "--module", "commonjs", "--skipLibCheck",
        "--rootDir", scratch, "--outDir", scratch / ".test-build", scratch / ts,
    ], check=True)
    ts_results = subprocess.check_output(
        ["node", "--test", "--test-isolation=none", "--test-reporter=tap", scratch / ts_test],
        text=True,
    )
    match = re.search(r"^# pass (\d+)$", ts_results, re.M)
    if not match or int(match[1]) != 7:
        raise ValueError("Expected seven passing production onboarding tests")
    return dict(firmware_settings_acks=len(wire), phone_settings_cases=12,
                patched_onboarding_tests=int(match[1]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("phone", "upstream", "g2flash", "stock", "tsc", "output"):
        parser.add_argument(f"--{name}", required=True, type=lambda path: Path(path).resolve())
    parser.add_argument("--kotlinc", default="kotlinc")
    parser.add_argument("--kotlin", default="kotlin")
    args = parser.parse_args()

    receipt = dict(upstream_faceclaw=UPSTREAM, private_phone=PHONE, g2flash=G2FLASH)
    receipt.update(check_inventory(args))
    with tempfile.TemporaryDirectory(prefix="faceclaw-compatibility-") as work:
        receipt.update(check_phone(args, Path(work)))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(receipt, sort_keys=True, indent=2) + "\n")
    print(args.output)


if __name__ == "__main__":
    main()
