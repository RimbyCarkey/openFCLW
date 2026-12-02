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
    parser.add_argument("--pairing-trace", type=Path, help="continue into the opt-in SMP initiation diagnostic")
    parser.add_argument("--expect-cordio", action="store_true", help="verify Cordio dispatch and timers in the guests")
    parser.add_argument("--expect-cordio-crypto", action="store_true", help="also verify Cordio controller crypto")
    parser.add_argument("--expect-encrypted", action="store_true", help="require encrypted Android sessions on both temples")
    parser.add_argument("--expect-retained-bond", action="store_true", help="also require encrypted reconnect after reset")
    parser.add_argument("--expect-stale-bond", action="store_true",
                        help="also invalidate virtual bonds and verify rejection and re-pairing")
    parser.add_argument("--expect-phone-forget", action="store_true",
                        help="forget the Android bonds, keep the temple journals and pair again")
    parser.add_argument("--expect-standalone-ready", action="store_true",
                        help="verify the app accepts both standalone capabilities")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    if not re.fullmatch(r"emulator-\d+", args.device):
        parser.error("Use a disposable Android emulator serial")
    if args.pairing_trace and (len(set(args.serials)) != 1 or not args.pairing_trace.is_file()):
        parser.error("--pairing-trace requires matching serials and the running transport log")
    if (args.expect_cordio or args.expect_cordio_crypto or args.expect_encrypted) and not args.pairing_trace:
        parser.error("Cordio observations require --pairing-trace")
    if args.expect_retained_bond and not args.expect_encrypted:
        parser.error("--expect-retained-bond requires --expect-encrypted")

    if (args.expect_stale_bond or args.expect_phone_forget) and not args.expect_retained_bond:
        parser.error("Forget checks require --expect-retained-bond")
    if args.expect_stale_bond and args.expect_phone_forget:
        parser.error("Run each forget direction separately")

    if args.expect_standalone_ready and not args.expect_encrypted:
        parser.error("--expect-standalone-ready requires --expect-encrypted")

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

    def screen(include_descriptions=False):
        nonlocal minimum_memory
        minimum_memory = min(minimum_memory, available_memory_kib())
        adb("shell", "rm", "-f", dump)
        try:
            adb("shell", "uiautomator", "dump", dump)
            raw = adb("shell", "cat", dump)
        except subprocess.CalledProcessError:
            return {}
        last_screen.write_bytes(raw)
        nodes = list(xml.fromstring(raw).iter("node"))
        labels = {node.get("text"): node for node in nodes if node.get("text")}
        if include_descriptions:
            labels.update({node.get("content-desc"): node for node in nodes if node.get("content-desc")})
        return labels

    def click(bounds):
        x1, y1, x2, y2 = map(int, re.findall(r"\d+", bounds))
        adb("shell", "input", "tap", str((x1 + x2) // 2), str((y1 + y2) // 2))

    def tap(text, title, alternate=None, include_descriptions=False):
        def match():
            nodes = screen(include_descriptions)
            if title in nodes and text in nodes:
                return text, nodes[text].get("bounds")
            if alternate and alternate[1] in nodes and alternate[0] in nodes:
                return alternate[0], nodes[alternate[0]].get("bounds")
            return None

        label, bounds = wait_for(f"{text} on {title}", match)
        click(bounds)
        if label != text:
            tap(text, title)

    def start_scan():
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

    adb("shell", "am", "force-stop", APP)
    backup = adb("exec-out", "run-as", APP, "tar", "-cf", "-", "shared_prefs")
    if not backup:
        raise SystemExit("Could not back up emulator preferences")
    try:
        start_scan()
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
        if args.pairing_trace:
            addresses = json.loads(args.pairing_trace.with_name("addresses.json").read_text())
            confirmed = set()

            def confirm(side, stage="start"):
                key = (side, stage)
                if key in confirmed:
                    return
                suffix = addresses[side].replace(":", "")[-6:]
                name = f"Even G2_0_{side[0].upper()}_{suffix}"
                title = f"Pair with {name}?"
                nodes = screen()
                if title not in nodes:
                    adb("shell", "cmd", "statusbar", "expand-notifications")
                    nodes = screen()
                    if f"Tap to pair with {name}." in nodes and "Pair & connect" in nodes:
                        click(nodes["Pair & connect"].get("bounds"))
                        nodes = screen()
                if title in nodes and "Pair" in nodes:
                    sharing = nodes.get("Also allow access to contacts and call history")
                    if sharing is not None and sharing.get("checked") == "true":
                        click(sharing.get("bounds"))
                    click(nodes["Pair"].get("bounds"))
                    confirmed.add(key)
                adb("shell", "cmd", "statusbar", "collapse")

            def pair():
                confirmed.clear()
                start = args.pairing_trace.stat().st_size
                pid = adb("shell", "pidof", APP).decode().strip()
                tap("Continue", "Pair Your Glasses")
                pairing = wait_for(
                    "Android's pairing exchange on both temples",
                    lambda: pairing_observation(args.pairing_trace, start, adb, pid, confirm, args.expect_encrypted),
                    seconds=140)
                if args.expect_standalone_ready:
                    def standalone_ready():
                        nodes = screen()
                        return ("Standalone Firmware Ready" in nodes
                                and "Both G2 arms support Faceclaw standalone flat display." in nodes)

                    wait_for("Android to confirm agreement between both standalone temples", standalone_ready)
                    pairing["standalone_capability_agreement"] = 1
                return pairing

            def forget_android_bonds():
                adb("shell", "am", "force-stop", APP)
                adb("shell", "am", "start", "-W", "-a", "android.settings.BLUETOOTH_SETTINGS")
                for side in ("right", "left"):
                    address = addresses[side]
                    suffix = address.replace(":", "")[-6:]
                    name = f"Even G2_0_{side[0].upper()}_{suffix}"
                    details = f"{name}. Configure device detail."

                    # A rejected encryption attempt can temporarily hide the bond
                    # while Android is still completing the pairing transaction.
                    def saved_device():
                        nodes = screen(include_descriptions=True)
                        if f"Can’t connect {name}" in nodes and "Close" in nodes:
                            click(nodes["Close"].get("bounds"))
                            return None
                        if "Connected devices" in nodes and details in nodes:
                            return nodes[details].get("bounds")
                        return None

                    click(wait_for(f"the saved {side} bond to settle", saved_device, seconds=70))
                    tap("Forget", f"Device's Bluetooth address: {address}")
                    tap("Forget device", "Forget device?")
                    def bond_removed():
                        nodes = screen(include_descriptions=True)
                        return "Connected devices" in nodes and details not in nodes

                    wait_for(f"Android to remove the {side} bond", bond_removed)

            receipt["pairing"] = pair()
            if args.expect_cordio or args.expect_cordio_crypto:
                receipt["pairing"]["cordio"] = wait_for(
                    "one dispatched Cordio request and timer callback per temple",
                    lambda: cordio_observation(args.pairing_trace, args.expect_cordio_crypto), seconds=10)
            if args.expect_retained_bond:
                receipt["retained_bonds"] = reconnect_bonds(
                    adb, args.pairing_trace, start_scan, rows, tap, args.serials[0])
            if args.expect_stale_bond:
                trace = args.pairing_trace
                adb("shell", "am", "force-stop", APP)
                before = trace.stat().st_size
                for side in ("right", "left"):
                    (trace.parent / f"forget-bond-{side}").touch()

                def both_advertising():
                    wire = trace.read_bytes()[before:].decode(errors="replace")
                    return all(
                        f"FACECLAW_HCI_TX {side} 01030c00" in wire
                        and f"FACECLAW_HCI_RX {side} 040e04010a2000" in wire
                        for side in ("right", "left")
                    )

                wait_for("both temples to restart with no retained bond", both_advertising)
                start_scan()
                wait_for("onboarding to rediscover the stale pair", rows)
                tap(args.serials[0], "Pair Your Glasses")
                before = trace.stat().st_size
                pid = adb("shell", "pidof", APP).decode().strip()
                tap("Continue", "Pair Your Glasses")

                def stale_key_rejected():
                    wire = trace.read_bytes()[before:].decode(errors="replace")
                    app = adb("logcat", "-d", "--pid", pid, "-s", "FaceclawDeviceInfo").decode()
                    if "security auth complete: right lens" in app or re.search(
                        r"FACECLAW_HCI_RX right 04080400[0-9a-f]{4}01", wire
                    ):
                        raise SystemExit("The stale right bond unexpectedly authenticated")
                    return "FACECLAW_HCI_TX right 011b2002" in wire

                wait_for("the right temple to reject Android's stale key", stale_key_rejected)
                forget_android_bonds()
                start_scan()
                wait_for("onboarding to rediscover the unbonded pair", rows)
                tap(args.serials[0], "Pair Your Glasses")
                receipt["stale_bond"] = {"right_key_rejected": True, "re_pairing": pair()}
            if args.expect_phone_forget:
                forget_android_bonds()
                trace = args.pairing_trace
                reboot_bonded_temples(trace)
                start_scan()
                wait_for("onboarding to rediscover the phone-forgotten pair", rows)
                tap(args.serials[0], "Pair Your Glasses")
                start = trace.stat().st_size
                (args.output / "phone-forget-trace-offset").write_text(f"{start}\n")
                receipt["phone_forget"] = {"re_pairing": pair()}

                def both_replaced():
                    wire = trace.read_bytes()[start:].decode(errors="replace")
                    return all(f'FACECLAW_HCI_BOND_STORE {side} {{"committed": 1, "failed": 0, "unchanged": 0}}'
                               in wire for side in ("right", "left"))

                wait_for("both temples to commit replacement bonds", both_replaced)
                receipt["phone_forget"]["replacement_bonds_committed"] = True
                receipt["phone_forget"]["reconnect"] = reconnect_bonds(
                    adb, trace, start_scan, rows, tap, args.serials[0])
            receipt["minimum_workstation_available_kib"] = min(minimum_memory, available_memory_kib())
        (args.output / "discovery.json").write_text(json.dumps(receipt, indent=2) + "\n")
        print(args.output / "discovery.json")
    finally:
        adb("shell", "am", "force-stop", APP)
        adb("shell", "rm", "-f", dump)
        adb("shell", "-T", "run-as", APP, "tar", "-xf", "-", data=backup)
        adb("shell", "am", "start", "-n", activity)


def pairing_observation(trace, start, adb, pid, confirm, encrypted):
    memory_kib = available_memory_kib()
    wire = trace.read_bytes()[start:].decode(errors="replace")
    app = adb("logcat", "-d", "--pid", pid, "-s", "FaceclawDeviceInfo").decode()
    results = {}
    for side in ("right", "left"):
        packets = [(direction, bytes.fromhex(data)) for direction, data in re.findall(
            rf"FACECLAW_HCI_(RX|TX) {side} (02[0-9a-f]+)", wire)]
        events = []
        pending = {}
        for direction, packet in packets:
            if len(packet) < 5 or int.from_bytes(packet[3:5], "little") != len(packet) - 5:
                continue
            handle = int.from_bytes(packet[1:3], "little")
            key = (direction, handle & 0xfff)
            if handle & 0x3000 == 0x1000:
                if key not in pending:
                    continue
                packet_data = pending[key] + packet[5:]
            else:
                packet_data = packet[5:]
            pending.pop(key, None)
            if len(packet_data) < 4 or packet_data[2:4] != b"\x06\x00":
                continue
            length = int.from_bytes(packet_data[:2], "little") + 4
            if len(packet_data) < length:
                pending[key] = packet_data
            elif len(packet_data) == length:
                event = (direction, packet_data[4:])
                if event not in events:
                    events.append(event)
        request = next((payload for direction, payload in events if direction == "RX"
                        and len(payload) == 7 and payload[0] == 1), None)
        if request is None and ("TX", b"\x0b\x09") in events and (
                f"the OS is pairing with the {side} lens" in app):
            confirm(side)
        if encrypted:
            encryption = re.search(rf"FACECLAW_HCI_RX {side} 04080400[0-9a-f]{{4}}01\b", wire)
            key_exchange = {(direction, payload[0]) for direction, payload in events if payload}
            if not encryption and ("TX", 0x04) in key_exchange and ("RX", 0x0d) not in key_exchange:
                confirm(side, "secure-connections")
            authenticated = f"security auth complete: {side} lens" in app
            reply = re.search(rf"FACECLAW_HCI_TX {side} 02[0-9a-f]*1b4500aa12[0-9a-f]{{8}}8000", wire)
            if (not encryption or not reply or reply.start() <= encryption.end()
                    or not authenticated or request is None
                    or not {("TX", 0x0c), ("RX", 0x0c), ("TX", 0x0d), ("RX", 0x0d)} <= key_exchange):
                return None
            results[side] = dict(android_pairing_request=request.hex(), encrypted=True, auth_acknowledged=True,
                                 encryption_before_auth_ack=True)
            continue
        if (request is None or ("TX", b"\x0b\x09") not in events or ("TX", b"\x05\x05") not in events
                or f"security auth: {side} lens, bond state none" not in app):
            return None
        sequence = [("TX", b"\x0b\x09"), ("RX", request), ("TX", b"\x05\x05")]
        if [events.index(event) for event in sequence] != sorted(events.index(event) for event in sequence):
            raise SystemExit(f"Unexpected SMP event order on the {side} temple")
        if f"security auth complete: {side} lens" in app:
            raise SystemExit(f"Unexpected application authentication success on the {side} temple")
        results[side] = dict(security_request="0b09", android_pairing_request=request.hex(),
                             pairing_failed_not_supported="0505", initial_bond_state="none")
    return dict(temples=results, sample_available_kib=memory_kib)


def cordio_observation(trace, expect_crypto):
    latest = {side: json.loads(payload) for side, payload in re.findall(
        r"FACECLAW_HCI_STATE (right|left) (.+)", trace.read_text())}
    expected = dict(timer_callbacks=1, queued_requests=1, sent_requests=1, finished_requests=1, pairing_timeouts=0)
    if latest.keys() != {"right", "left"} or any(state.get("cordio") != expected for state in latest.values()):
        return None
    if expect_crypto:
        crypto = dict(random_completions=5, random_received=1, aes_verified=1, cmac_verified=1, p256_verified=1)
        if any(state.get("crypto") != crypto for state in latest.values()):
            return None
        return {side: {key: state[key] for key in ("cordio", "crypto")} for side, state in latest.items()}
    return {side: state["cordio"] for side, state in latest.items()}


def reboot_bonded_temples(trace):
    before = len(trace.read_bytes())
    for side in ("right", "left"):
        (trace.parent / f"reboot-{side}").touch()

    def both_restored():
        available_memory_kib()
        wire = trace.read_bytes()[before:].decode(errors="replace")
        return all(
            f"FACECLAW_HCI_TX {side} 01030c00" in wire
            and f"FACECLAW_HCI_TX {side} 01272027" in wire
            and f"FACECLAW_HCI_RX {side} 040e0401272000" in wire
            and f"FACECLAW_HCI_RX {side} 040e04010a2000" in wire for side in ("right", "left")
        )

    wait_for("bond records to restore before advertising", both_restored)



def reconnect_bonds(adb, trace, start_scan, rows, tap, serial):
    adb("shell", "am", "force-stop", APP)
    reboot_bonded_temples(trace)
    before = len(trace.read_bytes())
    start_scan()
    wait_for("onboarding to find the rebooted pair", rows)
    tap(serial, "Pair Your Glasses")
    pid = adb("shell", "pidof", APP).decode().strip()
    tap("Continue", "Pair Your Glasses")

    def both_reconnected():
        available_memory_kib()
        wire = trace.read_bytes()[before:].decode(errors="replace")
        app = adb("logcat", "-d", "--pid", pid, "-s", "FaceclawDeviceInfo").decode()
        if re.search(r"FACECLAW_HCI_RX (right|left) 02[0-9a-f]{12}060001", wire):
            raise SystemExit("Android attempted a new Pairing Request during bond restoration")
        return all(
            f"FACECLAW_HCI_TX {side} 011a2012" in wire
            and re.search(rf"FACECLAW_HCI_RX {side} 04080400[0-9a-f]{{4}}01\b", wire)
            and f"security auth complete: {side} lens" in app for side in ("right", "left")
        )

    wait_for("both temples to encrypt using their saved bonds", both_reconnected)
    return {"right": True, "left": True, "without_new_pairing": True}


if __name__ == "__main__":
    main()
