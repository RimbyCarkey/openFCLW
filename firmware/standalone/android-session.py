#!/usr/bin/env python3
"""Exercise the real Faceclaw APK against two virtual temples in one Renode."""
import argparse
from contextlib import nullcontext
import fcntl
import hashlib
from io import BytesIO
import json
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import tarfile
import tempfile
import time
from xml.etree import ElementTree as xml

import android_long_display_check
import android_reboot_check
import android_battery_check
import android_input_check
import android_voice_check
import android_mic_timing_check
import android_accessory_check
import sustained_display_check

HERE = Path(__file__).resolve().parent
APP = "com.faceclaw.app"
READY = "FaceclawComm: session ready"
ACK = "Got ACK for prelude(sid=1, id=156)"
SETTINGS_ACK = "Got ACK for battery(sid=9,"


def wait_for(description, check, seconds=50):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        result = check()
        if result:
            return result
        time.sleep(0.5)
    raise SystemExit(f"Timed out waiting for {description}")



def read_preferences(archive):
    with tarfile.open(fileobj=BytesIO(archive)) as prefs:
        return {member.name: prefs.extractfile(member).read() for member in prefs if member.isfile()}


def check_regular_lab_mtu(app_log, wire):
    sizes = {}
    for side in ("right", "left"):
        matches = re.findall(rf"standalone display MTU side={side} negotiated=(\d+) writes=(\d+)", app_log)
        if not matches or any(writes != "23" for _, writes in matches):
            raise SystemExit(f"Regular Lab Mode did not report the 23-byte cap for {side}")
        payload_lengths = []
        for value in re.findall(rf"FACECLAW_HCI_RX {side} (02[0-9a-f]+)", wire):
            packet = bytes.fromhex(value)
            if (len(packet) > 18 and packet[7:9] == b"\x04\x00"
                    and packet[9] in (0x12, 0x52) and packet[10:12] == b"\x42\x00"
                    and packet[12:14] == b"\xaa\x21" and packet[18] == 0xf0):
                if int.from_bytes(packet[5:7], "little") != len(packet) - 9:
                    raise SystemExit(f"{side} standalone GATT write spans multiple ACL packets")
                payload_lengths.append(len(packet) - 12)
        if not payload_lengths or max(payload_lengths) != 20:
            raise SystemExit(f"Expected {side} standalone GATT write values capped at 20 bytes")
        sizes[side] = dict(negotiated_mtu=int(matches[-1][0]), write_mtu=23,
                           max_gatt_value_bytes=max(payload_lengths), gatt_writes=len(payload_lengths))
    return sizes


def main():
    global APP
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--device", default="emulator-5580")
    parser.add_argument("--hci-port", type=int, required=True)
    parser.add_argument("--apk", type=Path, required=True)
    parser.add_argument("--zlib-source", type=Path, help="verify app-generated standalone frames")
    parser.add_argument("--right-present-ack-delay-ms", type=int, default=0,
                        help="delay the first right PRESENT ACK and save the phone session log")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--regular-lab-mtu-check", action="store_true",
                      help="check the write cap and stereo reconnect in regular Faceclaw Lab Mode")
    mode.add_argument("--long-run", type=int, help="drive a controlled burst of 1–998 Android stereo frames")
    mode.add_argument("--sustained", action="store_true", help="verify changed frames and a mid-frame disconnect")
    mode.add_argument("--reboot-check", action="store_true", help="verify recovery after independent virtual temple resets")
    mode.add_argument("--battery-check", action="store_true", help="verify charging pause and undock with modeled telemetry")
    mode.add_argument("--input-check", action="store_true", help="verify modeled idle gestures through Android BLE")
    parser.add_argument("--input-stream-check", action="store_true",
                        help="include microphone and deferred-wake resume using the input-stream lab APK")
    mode.add_argument("--watch-message-check", action="store_true",
                        help="exercise the Android Wear message handler with the watch-message lab APK")
    mode.add_argument("--first-frame-recovery-check", action="store_true",
                      help="verify a left presentation while the first right PRESENT ACK is withheld")
    mode.add_argument("--neural-band-check", action="store_true",
                        help="exercise the phone's Neural Band gesture handler with the Neural Band lab APK")
    parser.add_argument("--band-press-before-hold", action="store_true",
                        help="include a simulated middle-finger press before the hold")
    parser.add_argument("--band-menu-route-check", action="store_true",
                        help="verify and trace a Band menu hold with the glasses locked and unlocked")
    mode.add_argument("--phone-keyboard-check", action="store_true",
                        help="exercise the Android keyboard UI and check both standalone displays")
    mode.add_argument("--mixed-mic-check", action="store_true",
                        help="verify the stock Android G2 microphone controls and LC3 decoder")
    mode.add_argument("--mic-timing-pcap", type=Path, help="compare paced mic timing with a Netsim Android H4 PCAP")
    mode.add_argument("--phone-voice-check", action="store_true",
                        help="verify the Android voice dialog and rendered transcript with a local transcription fixture")
    mode.add_argument("--accessory-link-check", action="store_true",
                        help="verify a guest-initiated accessory link beside live Android")
    parser.add_argument("--accessory-cordio", type=Path, help="exercise Secure Connections using the pinned Cordio archive")
    parser.add_argument("--accessory-input-check", action="store_true", help="verify R1 GATT notifications through Android")
    parser.add_argument("--accessory-hid-check", action="store_true", help="verify HID reports using the Android keyboard client")
    parser.add_argument("--bumble-python", type=Path, help="Python with pinned Bumble installed")
    parser.add_argument("--keep-running", action="store_true", help="leave the disposable app and Renode running on success")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.mic_timing_pcap:
        APP = android_mic_timing_check.LAB_APP
    if args.regular_lab_mtu_check and not args.zlib_source:
        parser.error("--regular-lab-mtu-check requires --zlib-source")
    if args.first_frame_recovery_check and not args.right_present_ack_delay_ms:
        parser.error("--first-frame-recovery-check requires --right-present-ack-delay-ms")
    if args.band_menu_route_check and not args.band_press_before_hold:
        parser.error("--band-menu-route-check requires --band-press-before-hold")
    if args.band_press_before_hold and not args.neural_band_check:
        parser.error("--band-press-before-hold requires --neural-band-check")
    if args.right_present_ack_delay_ms and not (args.zlib_source and 1 <= args.right_present_ack_delay_ms <= 15000):
        parser.error("right PRESENT ACK delay requires zlib and a delay of 1–15000 ms")
    if args.accessory_cordio and not (args.accessory_link_check and args.bumble_python):
        parser.error("--accessory-cordio requires --accessory-link-check and --bumble-python")
    if args.accessory_hid_check and (not args.accessory_cordio or args.accessory_input_check):
        parser.error("--accessory-hid-check requires --accessory-cordio and a separate run from R1 input")
    if args.accessory_input_check and not args.accessory_cordio:
        parser.error("--accessory-input-check requires --accessory-cordio")
    if args.bumble_python and not args.accessory_cordio:
        parser.error("--bumble-python requires --accessory-cordio")
    if args.input_stream_check and not args.input_check:
        parser.error("--input-stream-check requires --input-check")
    if args.long_run is not None and not 1 <= args.long_run <= 998:
        parser.error("--long-run needs a frame count between 1 and 998")
    text_check = (args.watch_message_check or args.phone_keyboard_check or args.phone_voice_check
                  or args.band_press_before_hold)
    if (args.sustained or args.long_run or args.reboot_check or args.battery_check
            or args.input_check or text_check or args.neural_band_check or args.mixed_mic_check or args.mic_timing_pcap or args.accessory_link_check) and not args.zlib_source:
        parser.error("display verification needs --zlib-source")
    if text_check and shutil.which("tesseract") is None:
        parser.error("text verification needs tesseract to read the rendered display")
    if not re.fullmatch(r"emulator-\d+", args.device):
        parser.error("Use a disposable Android emulator serial")
    root = args.output.resolve()
    root.mkdir(parents=True)
    radio = root / "radio"
    trace = radio / "transport.log"

    def adb(*command, data=None, check=True):
        return subprocess.run(["adb", "-s", args.device, *command], input=data,
                              check=check, stdout=subprocess.PIPE, timeout=45).stdout

    def get_log():
        return trace.read_text() if trace.exists() else ""

    def current_app_log():
        pid = adb("shell", "pidof", APP, check=False).strip().decode()
        tags = ["FaceclawComm", "FaceclawBle"]
        if args.band_press_before_hold:
            tags.append("FaceclawBandLab")
        if args.band_menu_route_check:
            tags.append("JS")
        return adb("logcat", "-d", "--pid", pid, *(("-v", "epoch") if args.mic_timing_pcap else ()), "-s", *tags).decode() if pid else ""

    def wait_for_session():
        def complete():
            log = current_app_log()
            if all(marker in log for marker in (ACK, READY, SETTINGS_ACK)):
                return log
            return None

        return wait_for("Faceclaw prelude, session-ready and settings ACK", complete)

    def launch():
        adb("shell", "am", "force-stop", APP)
        adb("shell", "am", "start", "-n", APP + "/com.tns.NativeScriptActivity")

    with Path("/tmp/faceclaw-android-renode.lock").open("w") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise SystemExit("Another Faceclaw Android test is already running")
        voice_fixture = android_voice_check.transcription_fixture() if args.phone_voice_check else nullcontext()
        hid_fixture = (android_accessory_check.hid_peripheral(args.hci_port, root, args.bumble_python)
                       if args.accessory_hid_check else nullcontext())
        with tempfile.TemporaryDirectory(prefix="faceclaw-android-backup-") as scratch, voice_fixture as voice, hid_fixture as hid:
            run_locked(args, root, Path(scratch), radio, trace, adb, get_log, wait_for_session, launch,
                       current_app_log, lock, voice, hid)


def check_first_frame_recovery(app_log, wait_for):
    def read_first_timeout():
        trace = app_log().partition("standalone scheduled frame=1 ")[2]
        first, timeout, _ = trace.partition("standalone frame ACK timeout")
        return first if timeout else None

    first = wait_for("the injected first-frame ACK timeout", read_first_timeout)
    # Ordered completion callbacks remain behind the unresolved right message.
    # Match the raw left PRESENT receipt (one byte with CRC16 of 0x1c).
    left_ack = re.search(r"CFW ACK id=(\d+) .* lens=1 .* size=1 crc=12877 ", first)
    if not left_ack or "standalone rendered right frame=1 " in first:
        raise SystemExit("The phone did not receive the first left PRESENT ACK while the right ACK was outstanding")

    def stereo_after_retry():
        trace = app_log().partition("standalone frame ACK timeout")[2]
        left = set(re.findall(r"standalone rendered left frame=(\d+)", trace))
        right = set(re.findall(r"standalone rendered right frame=(\d+)", trace))
        return min(map(int, left & right)) if left & right else None

    frame = wait_for("stereo frames after the first-frame retry", stereo_after_retry)
    return dict(first_left_present_ack_id=int(left_ack[1]), stereo_recovered_on_frame=frame)


def run_locked(args, root, scratch, radio, trace, adb, get_log, wait_for_session, launch, current_app_log, lock, voice, hid):
    if adb("shell", "getprop", "ro.kernel.qemu").strip() != b"1":
        raise SystemExit("Selected device did not identify itself as an Android emulator")
    if args.reboot_check or args.battery_check or args.accessory_link_check:
        android_long_display_check.available_memory_kib()
    if args.mic_timing_pcap:
        adb("install", "-r", str(args.apk.resolve()))
    adb("shell", "am", "force-stop", APP)
    if args.mic_timing_pcap:
        adb("shell", "run-as", APP, "mkdir", "-p", "shared_prefs")
    backup = adb("exec-out", "run-as", APP, "tar", "-cf", "-", "shared_prefs")
    if not backup:
        raise SystemExit("Installed Faceclaw preferences could not be backed up")
    (scratch / "preferences.tar").write_bytes(backup)
    if not args.mic_timing_pcap:
        adb("install", "-r", str(args.apk.resolve()))
    if adb("exec-out", "run-as", APP, "tar", "-cf", "-", "shared_prefs") != backup:
        raise SystemExit("Preferences changed during APK install")

    controlled_session = (args.long_run or args.reboot_check or args.battery_check
                          or args.input_check or args.watch_message_check or args.neural_band_check
                          or args.first_frame_recovery_check
                          or args.phone_keyboard_check or args.mixed_mic_check or args.mic_timing_pcap or args.phone_voice_check
                          or args.accessory_link_check)
    env = dict(os.environ)
    env.setdefault("DOTNET_GCHeapHardLimit", "0x60000000")
    env.setdefault("DOTNET_GCConserveMemory", "7")
    with (root / "runner.log").open("w") as runner_log:
        process = subprocess.Popen([
            sys.executable, HERE / "transport-smoke.py", "--cold-start",
            "--live-hci-port", str(args.hci_port), "--live-seconds",
            "0" if args.keep_running or args.long_run else "210", "--output", radio,
            *(("--zlib-source", args.zlib_source) if args.zlib_source else ()),
            *(("--right-present-ack-delay-ms", str(args.right_present_ack_delay_ms))
              if args.right_present_ack_delay_ms else ()),
            *(("--battery-fixture",) if args.battery_check else ()),
            *(("--input-fixture", "--touch-gpio", "--pair-serials", "S211GBBC000001", "S211GBBC000001")
              if args.input_check or args.mixed_mic_check or args.mic_timing_pcap or args.phone_voice_check or args.accessory_link_check else ()),
            *(("--accessory-link-fixture",) if args.accessory_link_check else ()),
            *(("--accessory-pairing-fixture", "--cordio-session", "--cordio-crypto-probe",
               "--cordio-archive", str(args.accessory_cordio.resolve())) if args.accessory_cordio else ()),
        ], stdout=runner_log, stderr=subprocess.STDOUT, env=env, start_new_session=True, pass_fds=(lock.fileno(),))
        keep_live = False
        try:
            def read_addresses():
                if process.poll() is not None:
                    raise SystemExit(f"Renode exited early. See {trace}")
                path = radio / "addresses.json"
                if path.exists():
                    return json.loads(path.read_text())
                return None

            addresses = wait_for("both virtual addresses", read_addresses)
            if args.battery_check:
                android_battery_check.set_sample(radio, 61, True)
            if set(addresses) != {"right", "left"} or len(set(addresses.values())) != 2:
                raise SystemExit("Expected two distinct virtual addresses")
            prefs = xml.Element("map")
            for name, value in {"onboarding.complete": "true", "onboarding.previewOnly": "false"}.items():
                xml.SubElement(prefs, "boolean", name=name, value=value)
            for name, value in {"deviceAddress.right": addresses["right"],
                                "deviceAddress.left": addresses["left"], "deviceType": "g2"}.items():
                xml.SubElement(prefs, "string", name=name).text = value
            for perm in ("BLUETOOTH_SCAN", "BLUETOOTH_CONNECT", "POST_NOTIFICATIONS"):
                adb("shell", "pm", "grant", APP, "android.permission." + perm)
            adb("shell", "svc", "bluetooth", "enable")
            def save_preferences(name, values):
                adb("shell", "-T", "run-as", APP, "sh", "-c", f"'cat > shared_prefs/{name}.xml'",
                    data=xml.tostring(values, encoding="utf-8", xml_declaration=True))

            if args.regular_lab_mtu_check:
                profile = xml.Element("map")
                xml.SubElement(profile, "boolean", name="active", value="true")
                save_preferences("faceclaw_lab_profile", profile)
                save_preferences("prefs.db.lab", prefs)
                settings = xml.Element("map")
                xml.SubElement(settings, "string", name="deviceType").text = "g2"
                xml.SubElement(settings, "string", name="display.screenTimeout").text = "never"
                xml.SubElement(settings, "boolean", name="developer.suspendEvenHubWhenScreenOff", value="false")
                xml.SubElement(settings, "string", name="notifications.newNotificationDisplay").text = "off"
                save_preferences("faceclaw_settings.lab", settings)
            else:
                save_preferences("prefs.db", prefs)
            if controlled_session:
                settings = xml.Element("map")
                xml.SubElement(settings, "string", name="display.screenTimeout").text = "never"
                xml.SubElement(settings, "boolean", name="developer.suspendEvenHubWhenScreenOff", value="false")
                xml.SubElement(settings, "string", name="notifications.newNotificationDisplay").text = "off"
                if args.input_stream_check:
                    xml.SubElement(settings, "string", name="voice.wakeWordAction").text = "turn-screen-on"
                if voice is not None:
                    adb("shell", "pm", "grant", APP, "android.permission.RECORD_AUDIO")
                    xml.SubElement(settings, "string", name="voice.provider").text = "whisper-server"
                    xml.SubElement(settings, "string", name="voice.whisperServerUrl").text = f"http://10.0.2.2:{voice.server_port}"
                adb("shell", "-T", "run-as", APP, "sh", "-c", "'cat > shared_prefs/faceclaw_settings.xml'",
                    data=xml.tostring(settings, encoding="utf-8", xml_declaration=True))
                android_long_display_check.set_command(adb, "idle", app=APP)
                if hid:
                    adb("shell", "run-as", APP, "touch", "files/standalone-hid-lab")
            launch()
            def latest_states():
                states = {}
                for side, payload in re.findall(r"FACECLAW_HCI_STATE (right|left) (.+)", get_log()):
                    states[side] = json.loads(payload)
                return states

            def controls_seen(cycle):
                states = latest_states()
                if states.keys() != addresses.keys():
                    return False
                right = states["right"]["controls"]
                return right["settings_reads"] >= cycle and all(
                    state["controls"]["framebuffer_acquires"] >= cycle
                    and state["controls"]["framebuffer_active"]
                    and state["controls"]["wake_releases"] >= cycle
                    and not state["controls"]["wake_active"]
                    for state in states.values())

            def frames_seen(previous):
                if process.poll() is not None:
                    raise SystemExit(f"Renode stopped while rendering. See {trace}")
                log = current_app_log()
                panels = {}
                for side in addresses:
                    match = re.search(rf"standalone expected {side} ([0-9a-f]{{8}})", log)
                    frames = sorted(radio.glob(f"{side}-frame-*.raw"),
                                    key=lambda path: int(path.stem.rsplit("-", 1)[1]))
                    if not match or f"standalone rendered {side}" not in log or len(frames) <= previous:
                        return None
                    data = frames[-1].read_bytes()
                    digest = 0x811c9dc5
                    for value in data:
                        digest = ((digest ^ value) * 0x01000193) & 0xffffffff
                    if len(data) != 576 * 288 or not any(data) or f"{digest:08x}" != match[1]:
                        raise SystemExit(f"{side} frame mismatched the app checksum: expected {match[1]}, got {digest:08x}")
                    panels[side] = {"checksum": match[1], "sha256": hashlib.sha256(data).hexdigest(),
                                    "nonzero_pixels": sum(bool(value) for value in data)}
                return panels

            wait_for_session()
            if not args.battery_check:
                wait_for("settings query and both temples' lease controls", lambda: controls_seen(1))
            if controlled_session:
                if args.battery_check:
                    proof = android_battery_check.exercise(
                        adb, radio, get_log, current_app_log, wait_for, latest_states, process)
                elif args.watch_message_check:
                    proof = android_input_check.check_watch_messages(adb, radio, current_app_log, wait_for)
                elif args.first_frame_recovery_check:
                    proof = check_first_frame_recovery(current_app_log, wait_for)
                elif args.neural_band_check:
                    proof = android_input_check.check_neural_band(
                        adb, radio, current_app_log, wait_for,
                        press_before_hold=args.band_press_before_hold, trace_menu_route=args.band_menu_route_check)
                elif args.phone_keyboard_check:
                    proof = android_input_check.check_phone_keyboard(adb, radio, current_app_log, wait_for)
                elif args.mic_timing_pcap:
                    proof = android_mic_timing_check.exercise(
                        args.device, args.mic_timing_pcap, adb, radio, addresses, get_log, current_app_log, wait_for, root)
                elif args.mixed_mic_check:
                    proof = android_input_check.check_mixed_microphone(adb, radio, get_log, current_app_log, wait_for)
                elif args.phone_voice_check:
                    proof = android_voice_check.exercise(adb, radio, get_log, current_app_log, wait_for, voice)
                elif hid:
                    proof = android_accessory_check.exercise_hid(
                        adb, radio, get_log, current_app_log, wait_for, latest_states, hid)
                elif args.accessory_link_check:
                    proof = android_accessory_check.exercise(
                        args.hci_port, adb, radio, get_log, current_app_log, wait_for, latest_states, args.bumble_python, args.accessory_input_check)
                elif args.input_check:
                    proof = android_input_check.exercise(
                        adb, radio, get_log, current_app_log, wait_for, latest_states, process,
                        stream_check=args.input_stream_check)
                    (radio / "disconnect").touch()

                    def leases_cleared():
                        states = latest_states()
                        return (len(states) == 2 and all(
                            not state["controls"]["wake_active"] and not state["controls"]["framebuffer_active"]
                            for state in states.values())
                            and all(f"FACECLAW_HCI_RX {side} 04050400" in get_log() for side in states))

                    wait_for("both input-session leases to clear on disconnect", leases_cleared)
                    try:
                        android_long_display_check.set_command(adb, "idle", app=APP)
                        launch()
                        wait_for_session()
                        wait_for("both framebuffer leases to recover", lambda: controls_seen(2))
                        proof["ring_after_reconnect"] = android_input_check.check_ring_reports(
                            radio, get_log, current_app_log, wait_for, reconnect=True)
                        proof["leases_cleared_on_disconnect"] = True
                    finally:
                        adb("shell", "run-as", APP, "rm", "-f", android_long_display_check.COMMAND)
                elif args.reboot_check:
                    proof = android_reboot_check.exercise(
                        adb, radio, get_log, current_app_log, wait_for, latest_states, process)
                else:
                    proof = android_long_display_check.exercise(
                        args.device, args.long_run, adb, radio, get_log, current_app_log,
                        wait_for, latest_states, process, root)
                with args.apk.open("rb") as apk:
                    apk_hash = hashlib.file_digest(apk, "sha256").hexdigest()
                receipt = dict(
                    android_api=int(adb("shell", "getprop", "ro.build.version.sdk").strip()),
                    apk_sha256=apk_hash, firmware_sha256=hashlib.sha256((radio / "faceclaw.bin").read_bytes()).hexdigest(),
                    **proof,
                )
            elif args.sustained:
                frames = sustained_display_check.exercise(
                    adb, radio, get_log, current_app_log, wait_for, latest_states)
                with args.apk.open("rb") as apk:
                    apk_hash = hashlib.file_digest(apk, "sha256").hexdigest()
                receipt = dict(
                    android_api=int(adb("shell", "getprop", "ro.build.version.sdk").strip()),
                    apk_sha256=apk_hash, firmware_sha256=hashlib.sha256((radio / "faceclaw.bin").read_bytes()).hexdigest(),
                    frames=frames, same_app_process=True, left_link_retained=True, right_connected_twice=True,
                )
            else:
                first_frames = wait_for("first app-generated frame on both temples", lambda: frames_seen(0)) if args.zlib_source else None
                if args.regular_lab_mtu_check:
                    first_app_log = current_app_log()
                    (root / "first-phone-session.log").write_text(first_app_log)
                    first_wire = get_log()
                    first_mtu = check_regular_lab_mtu(first_app_log, first_wire)
                (root / "first.png").write_bytes(adb("exec-out", "screencap", "-p"))
                (radio / "disconnect").touch()

                def returned_to_advertising():
                    if process.poll() is not None:
                        raise SystemExit(f"Renode stopped before reconnect. See {trace}")
                    log = get_log()
                    states = latest_states()
                    return all(not state["controls"]["framebuffer_active"] and not state["controls"]["wake_active"]
                               for state in states.values()) and all(f"FACECLAW_HCI_RX {side} 04050400" in log
                               and log.count(f"FACECLAW_HCI_TX {side} 010a200101") >= 2
                               for side in addresses)

                wait_for("both temples to restart advertising", returned_to_advertising)
                launch()
                wait_for_session()
                wait_for("reacquired framebuffer leases and fresh settings query", lambda: controls_seen(2))
                second_frames = wait_for("new app-generated frame on both temples", lambda: frames_seen(1)) if args.zlib_source else None
                (root / "second.png").write_bytes(adb("exec-out", "screencap", "-p"))
                wire = get_log()
                summary = {}
                for side in ("right", "left"):
                    connections = wire.count(f"FACECLAW_HCI_RX {side} 043e130100")
                    data = re.findall(rf"FACECLAW_HCI_RX {side} ([0-9a-f]+)", wire)
                    cccds = sum(packet[18:] == "1246000100" for packet in data if packet.startswith("02"))
                    if connections < 2 or cccds < 2:
                        raise SystemExit(f"{side} did not repeat connection and subscriptions")
                    summary[side] = {"connections": connections, "protocol_cccd_enables": cccds,
                                     "controls": latest_states()[side]["controls"]}
                with args.apk.open("rb") as apk:
                    apk_hash = hashlib.file_digest(apk, "sha256").hexdigest()
                receipt = dict(
                    android_api=int(adb("shell", "getprop", "ro.build.version.sdk").strip()),
                    apk_sha256=apk_hash, firmware_sha256=hashlib.sha256((radio / "faceclaw.bin").read_bytes()).hexdigest(),
                    sides=summary, first_session_ready=True, second_session_ready=True, prelude_acks_accepted=2,
                    settings_acks_accepted=2, leases_cleared_on_disconnect=True,
                )
                if first_frames and second_frames:
                    receipt["frames"] = {"first": first_frames, "second": second_frames}
            if args.regular_lab_mtu_check:
                receipt["regular_lab_mtu"] = {
                    "first": first_mtu,
                    "second": check_regular_lab_mtu(current_app_log(), get_log()[len(first_wire):]),
                }
            if args.right_present_ack_delay_ms:
                wire = get_log()
                delayed = re.search(r"FACECLAW_HCI_PRESENT_ACK_DELAYED right (\d+) (\d+) (\d+)", wire)
                if not delayed:
                    raise SystemExit("The bridge did not delay the first right PRESENT ACK")
                message_id, held_at, deadline = map(int, delayed.groups())
                released = re.search(rf"FACECLAW_HCI_PRESENT_ACK_RELEASED right {message_id} (\d+)", wire)
                if not released or int(released[1]) < deadline:
                    raise SystemExit("The delayed PRESENT ACK was not forwarded at or after its deadline")
                receipt["right_present_ack_delay"] = dict(
                    message_id=message_id, requested_ms=deadline - held_at,
                    observed_ms=int(released[1]) - held_at,
                )
            keep_live = args.keep_running and process.poll() is None
            if keep_live:
                (radio / "runner.pid").write_text(str(process.pid) + "\n")
                (radio / "proof-complete").touch()
        finally:
            if args.right_present_ack_delay_ms or args.band_menu_route_check or args.regular_lab_mtu_check:
                try:
                    (root / "phone-session.log").write_text(current_app_log())
                except (subprocess.SubprocessError, OSError) as error:
                    print(f"Could not save phone session log: {error}", file=sys.stderr)
            if not keep_live:
                if radio.exists():
                    (radio / "stop").touch()
                try:
                    try:
                        process.wait(timeout=15)
                    except subprocess.TimeoutExpired:
                        os.killpg(process.pid, signal.SIGKILL)
                        process.wait()
                finally:
                    adb("shell", "am", "force-stop", APP)
                    if hid:
                        adb("shell", "run-as", APP, "rm", "-f", "files/standalone-hid-lab")
                    adb("shell", "-T", "run-as", APP, "tar", "-xf", "-", data=backup)
                    restored = adb("exec-out", "run-as", APP, "tar", "-cf", "-", "shared_prefs")
                    if args.regular_lab_mtu_check or args.mic_timing_pcap:
                        before = read_preferences(backup)
                        for path in read_preferences(restored).keys() - before.keys():
                            if not re.fullmatch(r"shared_prefs/[A-Za-z0-9._-]+\.xml", path):
                                raise SystemExit("Unexpected file in disposable emulator preferences")
                            adb("shell", "run-as", APP, "rm", "-f", path)
                        restored = adb("exec-out", "run-as", APP, "tar", "-cf", "-", "shared_prefs")
                        same_preferences = read_preferences(restored) == before
                    else:
                        same_preferences = restored == backup
                    if not same_preferences:
                        raise SystemExit("The emulator preferences could not be verified after restore")
        if not keep_live and process.returncode:
            raise SystemExit(f"Renode exited with status {process.returncode}. See {trace}")
    evidence = root / "android-session.json"
    evidence.write_text(json.dumps(receipt, sort_keys=True, indent=2) + "\n")
    print(evidence)


if __name__ == "__main__":
    main()
