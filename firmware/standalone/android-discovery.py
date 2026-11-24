#!/usr/bin/env python3
"""Check the Faceclaw onboarding scan on a disposable Android emulator."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import time
import xml.etree.ElementTree as xml

from android_long_display_check import APP, available_memory_kib
from importlib import import_module

wait_for = import_module("android-session").wait_for


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--device", default="emulator-5580")
    parser.add_argument("--serials", required=True, nargs=2, metavar=("RIGHT", "LEFT"))
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    if not re.fullmatch(r"emulator-\d+", args.device):
        parser.error("Use a disposable Android emulator serial")

    def adb(*command, data=None):
        return subprocess.run(["adb", "-s", args.device, *command], input=data,
                              check=True, stdout=subprocess.PIPE, timeout=30).stdout

    minimum_memory = available_memory_kib()
    if adb("shell", "getprop", "ro.kernel.qemu").strip() != b"1":
        raise SystemExit("The selected Android device is not an emulator")
    if adb("shell", "wm", "size").decode().splitlines()[-1].split()[-1] != "1080x2400":
        raise SystemExit("The discovery check uses the lab AVD's 1080x2400 portrait layout")
    args.output.mkdir(parents=True, exist_ok=False)
    activity = APP + "/com.tns.NativeScriptActivity"
    dump = "/sdcard/faceclaw-discovery.xml"
    last_screen = args.output / "screen.xml"

    def screen():
        nonlocal minimum_memory
        minimum_memory = min(minimum_memory, available_memory_kib())
        adb("shell", "rm", "-f", dump)
        adb("shell", "uiautomator", "dump", dump)
        try:
            raw = adb("shell", "cat", dump)
        except subprocess.CalledProcessError:
            return {}
        last_screen.write_bytes(raw)
        return {node.get("text"): node for node in xml.fromstring(raw).iter("node") if node.get("text")}

    def tap(text, title, alternate=None):
        def match():
            nodes = screen()
            if title in nodes and text in nodes:
                return text, nodes[text].get("bounds")
            if alternate and alternate[1] in nodes and alternate[0] in nodes:
                return alternate[0], nodes[alternate[0]].get("bounds")
            return None

        label, bounds = wait_for(f"{text} on {title}", match)
        x1, y1, x2, y2 = map(int, re.findall(r"\d+", bounds))
        adb("shell", "input", "tap", str((x1 + x2) // 2), str((y1 + y2) // 2))
        if label != text:
            tap(text, title)

    adb("shell", "am", "force-stop", APP)
    backup = adb("exec-out", "run-as", APP, "tar", "-cf", "-", "shared_prefs")
    if not backup:
        raise SystemExit("Could not back up emulator preferences")
    try:
        adb("shell", "-T", "run-as", APP, "sh", "-c", "'cat > shared_prefs/prefs.db.xml'",
            data=b'<?xml version="1.0" encoding="utf-8"?><map/>')
        for permission in ("BLUETOOTH_SCAN", "BLUETOOTH_CONNECT", "POST_NOTIFICATIONS"):
            adb("shell", "pm", "grant", APP, "android.permission." + permission)
        adb("shell", "am", "start", "-W", "-n", activity)
        for label, title in (
            ("Next", "Faceclaw"), ("Even G2", "Your Devices"), ("Next", "Your Devices"),
            ("Agree", "Before You Continue"), ("Continue", "Permissions"),
        ):
            tap(label, title)
        tap("Flash Firmware", "Custom Firmware Required", alternate=("CONTINUE", "Missing Permissions"))
        tap("Continue", "Disconnect Other Apps")
        # The pairing page refreshes every 500 ms during scanning, so the
        # Android UI snapshot tool cannot get an idle window until scanning stops.
        time.sleep(6)
        adb("shell", "input", "tap", "292", "2214")
        matched = len(set(args.serials)) == 1

        def rows():
            nodes = screen()
            if "Scan again" not in nodes or not all(serial in nodes for serial in args.serials):
                return None
            labels = list(nodes)
            if matched and not any("serials match" in label for label in labels):
                return None
            if not matched and not (any("Only the left arm" in label for label in labels)
                                    and any("Only the right arm" in label for label in labels)):
                return None
            return nodes

        wait_for("onboarding to discover both virtual temples", rows)
        tap(args.serials[0], "Pair Your Glasses")
        if not matched:
            tap("Continue", "Pair Your Glasses")
        observed = rows()
        if not observed or ("Selected" in observed) != matched:
            raise SystemExit("Onboarding did not keep the expected matching-pair selection")
        if not matched:
            prefs = adb("exec-out", "run-as", APP, "cat", "shared_prefs/prefs.db.xml")
            if b"deviceAddress.right" in prefs or b"deviceAddress.left" in prefs:
                raise SystemExit("Onboarding saved addresses for a mixed pair")
        receipt = dict(serials=args.serials, matched=matched, selectable=matched,
                       screen_labels=list(observed), minimum_workstation_available_kib=minimum_memory)
        (args.output / "discovery.json").write_text(json.dumps(receipt, indent=2) + "\n")
        print(args.output / "discovery.json")
    finally:
        adb("shell", "am", "force-stop", APP)
        adb("shell", "rm", "-f", dump)
        adb("shell", "-T", "run-as", APP, "tar", "-xf", "-", data=backup)
        adb("shell", "am", "start", "-n", activity)


if __name__ == "__main__":
    main()
