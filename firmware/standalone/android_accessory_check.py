"""Verify that the guest owns an independent central link while Android renders."""
from contextlib import contextmanager, ExitStack
import json
from pathlib import Path
import re
import subprocess

from accessory_controller import Controller
from android_input_check import changed_stereo_frames, first_stereo_frames, send_watch_message


def exercise(port, adb, radio, get_log, app_log, wait_for, latest_states, bumble_python=None, ring_reports=False):
    initial = first_stereo_frames(radio, wait_for)
    phone_handles = {side: state["guest"][2] for side, state in latest_states().items()}
    if set(phone_handles) != {"left", "right"} or not all(phone_handles.values()):
        raise SystemExit("Android state did not have two established phone links")
    def phone_connections(log, side):
        return len(re.findall(rf"FACECLAW_HCI_RX {side} 043e130100[0-9a-f]{{4}}01", log))

    initial_log = get_log()
    connection_counts = {side: phone_connections(initial_log, side) for side in phone_handles}
    if any(count != 1 for count in connection_counts.values()):
        raise SystemExit("Expected one original peripheral-role HCI connection per temple")

    def guest_handle(after, connected):
        handles = re.findall(r"FACECLAW_HCI_ACCESSORY_HANDLE right (\d+)", get_log()[after:])
        if handles and (int(handles[-1]) != 0) == connected:
            return int(handles[-1]) if connected else True
        return None

    def advertising_name(name):
        return bytes((len(name) + 1, 9)) + name

    with ExitStack() as stack:
        if bumble_python:
            return exercise_encrypted(stack, port, adb, radio, get_log, app_log, wait_for,
                                      latest_states, phone_handles, initial_log, initial, bumble_python, ring_reports)
        accessory = Controller(stack, port)

        ring_id = accessory.address[:3][::-1].hex().upper()
        decoy = Controller(stack, port)
        decoy.advertise(advertising_name(b"EVEN R1_FFFFFF"))

        def connect():
            pending = radio / "accessory-target.tmp"
            pending.write_text("ring:" + ring_id)
            after = len(get_log())
            pending.replace(radio / "accessory-target")
            decoy_report = "0000" + decoy.address.hex()
            wait_for("scan report for unselected ring", lambda: re.search(
                rf"FACECLAW_HCI_RX right 043e[0-9a-f]{{2}}0201{decoy_report}", get_log()[after:]))
            if "FACECLAW_HCI_TX right 010d20" in get_log()[after:]:
                raise SystemExit("Unselected advertisement prompted a connection")
            accessory.advertise(advertising_name(b"EVEN R1_" + ring_id.encode()))
            peer_handle = accessory.connection(1)
            handle = wait_for("guest central link", lambda: guest_handle(after, True))
            if handle == phone_handles["right"]:
                raise SystemExit("Guest used the phone handle for its accessory")
            return handle, peer_handle

        def disconnect(peer_handle):
            after = len(get_log())
            accessory.disconnect(peer_handle)
            wait_for("guest central link cleanup", lambda: guest_handle(after, False))

        first_handle, peer_handle = connect()
        send_watch_message(adb, app_log, wait_for, "watch-sleep", 1)
        blank = wait_for("both displays to blank with the central link up",
                         lambda: changed_stereo_frames(radio, initial, blank=True))
        send_watch_message(adb, app_log, wait_for, "watch-wake", 2)
        awake = wait_for("both displays to wake with the central link up",
                         lambda: changed_stereo_frames(radio, blank, blank=False))
        disconnect(peer_handle)

        second_handle, peer_handle = connect()
        disconnect(peer_handle)
        send_watch_message(adb, app_log, wait_for, "watch-sleep-for-side", 7)
        blank = wait_for("both displays to blank after the central link closes",
                         lambda: changed_stereo_frames(radio, awake, blank=True))
        send_watch_message(adb, app_log, wait_for, "watch-side-back", 6)
        wait_for("both displays to wake after the central link closes",
                 lambda: changed_stereo_frames(radio, blank, blank=False))

    end_handles = {side: state["guest"][2] for side, state in latest_states().items()}
    final_log = get_log()
    if end_handles != phone_handles or any(
            phone_connections(final_log, side) != count
            or f"FACECLAW_HCI_DISCONNECTED {side} " in final_log[len(initial_log):]
            for side, count in connection_counts.items()):
        raise SystemExit("An Android link changed during the accessory lifecycle")
    return dict(phone_handles=phone_handles, accessory_handles=[first_handle, second_handle],
                central_disconnects=2, unselected_advertisement_ignored=True,
                address_learned_by_guest_scan=True, bilateral_display_with_accessory=True,
                bilateral_display_after_accessory=True, phone_sessions_preserved=True)


def exercise_encrypted(stack, port, adb, radio, get_log, app_log, wait_for, latest_states,
                       phone_handles, initial_log, initial, bumble_python, ring_reports):
    fixture_log = stack.enter_context((radio.parent / "accessory.log").open("w"))
    proof = radio.parent / "accessory-proof.json"
    process = subprocess.Popen([bumble_python, Path(__file__).with_name("bumble-accessory.py"),
                                str(port), str(proof), *(("--ring-reports",) if ring_reports else ())],
                               stdout=fixture_log, stderr=subprocess.STDOUT)

    def stop():
        if process.poll() is None:
            process.terminate()
            process.wait(timeout=5)

    stack.callback(stop)
    request_ring_scan(radio)

    def fixture_proof():
        if process.poll() is not None:
            raise SystemExit(f"Accessory fixture exited with {process.returncode}. See {fixture_log.name}")
        return json.loads(proof.read_text()) if proof.exists() else None

    receipt = wait_for("accessory Secure Connections pairing", fixture_proof)
    log = get_log()[len(initial_log):]
    handle = int(re.search(r"FACECLAW_HCI_ACCESSORY_HANDLE right (\d+)", log)[1])
    handle_wire = handle.to_bytes(2, "little").hex()
    if (not receipt["secure_connections"] or not receipt["encrypted"]
            or not re.search(r"FACECLAW_HCI_TX right 0119201c \[crypto bytes omitted\]", log)
            or f"FACECLAW_HCI_RX right 04080400{handle_wire}01" not in log):
        raise SystemExit("Accessory and guest did not both confirm encryption")

    if ring_reports:
        receipt.update(exercise_ring_reports(radio, get_log, app_log, wait_for, handle_wire, initial_log, process))

    send_watch_message(adb, app_log, wait_for, "watch-sleep", 1)
    blank = wait_for("both displays to blank while the accessory is encrypted",
                     lambda: changed_stereo_frames(radio, initial, blank=True))
    if ring_reports:
        send_ring_report(radio, "00096100020aa721430000")
        receipt["ring_report_woke_both_displays"] = True
    else:
        send_watch_message(adb, app_log, wait_for, "watch-wake", 2)
    wait_for("both displays to wake while the accessory is encrypted",
             lambda: changed_stereo_frames(radio, blank, blank=False))

    if ring_reports:
        before_reconnect = request_reconnect(radio, get_log, wait_for)
        request_ring_scan(radio)
        receipt.update(verify_reconnect(radio, get_log, wait_for, before_reconnect, process))
        send_ring_report(radio, "000961000a0aa722430000")
        wait_for("Android R1 release after reconnect", lambda:
                 ("14", "2", "17186", "10", "10", "167") in RING_CALLBACK.findall(app_log()))
        receipt["ring_report_after_reconnect"] = True

    if ({side: state["guest"][2] for side, state in latest_states().items()} != phone_handles
            or re.search(r"FACECLAW_HCI_DISCONNECTED (?:right|left) ", get_log()[len(initial_log):])):
        raise SystemExit("Phone sessions did not survive accessory pairing")
    return dict(receipt, guest_accessory_handle=handle, phone_handles=phone_handles,
                phone_sessions_preserved=True, bilateral_display_with_encrypted_accessory=True)


RING_CALLBACK = re.compile(r"standalone ring input type=(\d+) source=(\d+) tick=(\d+) "
                           r"raw=(\d+) aux=(\d+) speed=(\d+)")


def request_ring_scan(radio):
    pending = radio / "accessory-target.tmp"
    pending.write_text("ring:902547")
    pending.replace(radio / "accessory-target")


def request_reconnect(radio, get_log, wait_for):
    start = len(get_log())
    (radio.parent / "accessory-disconnect").touch()
    wait_for("accessory disconnection without a phone disconnect", lambda:
             "FACECLAW_HCI_ACCESSORY_HANDLE right 0" in get_log()[start:])
    return start


def verify_reconnect(radio, get_log, wait_for, start, process):
    path = radio.parent / "accessory-reconnect.json"

    def get_proof():
        if process.poll() is not None:
            raise SystemExit(f"Accessory reconnect fixture exited with {process.returncode}")
        return json.loads(path.read_text()) if path.exists() else None

    proof = wait_for("retained accessory encryption and notification subscription", get_proof)
    trace = get_log()[start:]
    handle = int(re.search(r"FACECLAW_HCI_ACCESSORY_HANDLE right ([1-9]\d*)", trace)[1])
    wire_handle = handle.to_bytes(2, "little").hex()
    if (not proof["encrypted"] or not proof["resubscribed"]
            or f"FACECLAW_HCI_RX right 04080400{wire_handle}01" not in trace
            or re.search(r"FACECLAW_HCI_TX right 02[0-9a-f]{12}060001", trace)):
        raise SystemExit("Accessory did not restore encryption without fresh pairing")
    return dict(accessory_reconnected=True, encrypted_without_fresh_pairing=True, reconnect_handle=handle)


def send_ring_report(radio, wire):
    pending = radio.parent / "r1-notify.tmp"
    pending.write_text(wire)
    pending.replace(radio.parent / "r1-notify.hex")


def exercise_ring_reports(radio, get_log, app_log, wait_for, handle_wire, initial_log, process):
    path = radio.parent / "r1-gatt.json"

    def gatt_confirmed():
        if process.poll() is not None:
            raise SystemExit(f"R1 fixture exited with {process.returncode}. See its log")
        return json.loads(path.read_text()) if path.exists() else None

    proof = wait_for("R1 legacy notification subscription and authorization", gatt_confirmed)
    if not (proof["encrypted_cccd"] and proof["glass_role_auth"]):
        raise SystemExit("R1 did not authorize an encrypted notification subscription")
    value_wire = proof["report_handle"].to_bytes(2, "little").hex()

    def received(wire, after=0):
        return re.search(
            rf"FACECLAW_HCI_RX right 02[0-9a-f]{{4}}[0-9a-f]{{8}}04001b{value_wire}{wire}",
            get_log()[after:])

    # HCI ACL handle flags vary by controller. Check the accessory handle independently of PB flags.
    preauth = wait_for("R1 sent pre-authorization report", lambda: received("00096100020aa7d1070000", len(initial_log)))
    if int.from_bytes(bytes.fromhex(preauth[0].split()[-1][2:6]), "little") & 0x0fff != int.from_bytes(bytes.fromhex(handle_wire), "little"):
        raise SystemExit("Pre-authorization report did not arrive on the accessory link")
    malformed = "01096100020aa7d2070000"
    before = len(get_log())
    send_ring_report(radio, malformed)
    wait_for("malformed R1 notification to reach the guest", lambda: received(malformed, before))

    observed = []
    for raw, event, tick in ((5, 2, 8010), (9, 11, 8011), (10, 14, 8012)):
        wire = "00096100" + bytes((raw, 10, 167)).hex() + tick.to_bytes(4, "little").hex()
        before = len(get_log())
        send_ring_report(radio, wire)
        wait_for("R1 report to reach the guest", lambda: received(wire, before))
        callback = tuple(map(str, (event, 2, tick, raw, 10, 167)))
        wait_for(f"Android received R1 report {raw}", lambda: callback in RING_CALLBACK.findall(app_log()))
        callbacks = RING_CALLBACK.findall(app_log())
        if callbacks.count(callback) != 1 or any(int(item[2]) in (2001, 2002) for item in callbacks):
            raise SystemExit("R1 notification was duplicated or a negative control was accepted")
        observed.append(dict(raw=raw, event=event, tick=tick, aux=10, speed=167))
    return dict(proof, accepted_reports=observed, pre_authorization_and_malformed_reports_rejected=True)

@contextmanager
def hid_peripheral(port, output, python):
    with (output / "accessory.log").open("w") as log:
        script = Path(__file__).with_name("bumble-accessory.py")
        process = subprocess.Popen([python, script, str(port), output / "accessory-proof.json", "--hid"],
                                   stdout=log, stderr=subprocess.STDOUT)
        try:
            yield process
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)


def exercise_hid(adb, radio, get_log, app_log, wait_for, latest_states, process):
    initial = first_stereo_frames(radio, wait_for)
    phone_handles = {side: state["guest"][2] for side, state in latest_states().items()}
    initial_log = get_log()

    def configured():
        log = app_log()
        error = re.search(r"standalone HID failed (.+)", log)
        if error:
            raise SystemExit(error[0])
        if process.poll() is not None:
            raise SystemExit(f"HID fixture exited with {process.returncode}. See accessory.log")
        path = radio.parent / "hid-gatt.json"
        if path.exists() and "standalone HID configured pointer=true" in log:
            return json.loads(path.read_text())
        return None

    handles = wait_for("Android keyboard client to discover and configure HID", configured)
    secure = json.loads((radio.parent / "accessory-proof.json").read_text())
    if not (secure["secure_connections"] and secure["encrypted"]):
        raise SystemExit("HID fixture did not verify Secure Connections encryption")
    def input_reports(expected):
        before_reports = len(app_log())
        (radio.parent / "hid-send").touch()
        wait_for("Android key press, release, and pointer reports", lambda:
                 all("standalone HID " + item in app_log()[before_reports:] for item in expected))
        observed = re.findall(r"standalone HID ((?:key|pointer) [^\r\n]+)", app_log()[before_reports:])
        if tuple(observed) != expected:
            raise SystemExit(f"Unexpected HID report order or duplication: {observed!r}")
        return observed

    observed = input_reports(("key 7 81 true", "key 7 81 false", "pointer 1 5 -3 -1 0", "pointer 0 0 0 0 0"))
    send_watch_message(adb, app_log, wait_for, "watch-sleep", 1)
    blank = wait_for("both temples to blank with HID connected",
                     lambda: changed_stereo_frames(radio, initial, blank=True))
    send_watch_message(adb, app_log, wait_for, "watch-wake", 2)
    wait_for("both temples to wake with HID connected",
             lambda: changed_stereo_frames(radio, blank, blank=False))
    start = request_reconnect(radio, get_log, wait_for)
    reconnect = verify_reconnect(radio, get_log, wait_for, start, process)
    after_reconnect = input_reports(("key 7 82 true", "key 7 82 false", "pointer 2 2 -1 1 0", "pointer 0 0 0 0 0"))
    if ({side: state["guest"][2] for side, state in latest_states().items()} != phone_handles
            or re.search(r"FACECLAW_HCI_DISCONNECTED (?:right|left) ", get_log()[len(initial_log):])):
        raise SystemExit("Phone sessions did not survive HID reports")
    return dict(secure, **handles, **reconnect, android_reports_after_reconnect=after_reconnect,
                phone_handles=phone_handles, phone_sessions_preserved=True,
                scan_via_phone_keyboard_client=True, dynamic_hid_configuration=True,
                android_input_reports=observed, bilateral_display_with_encrypted_hid=True)
