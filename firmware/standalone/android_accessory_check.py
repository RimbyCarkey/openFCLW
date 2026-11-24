"""Verify that the guest owns an independent central link while Android renders."""
from contextlib import ExitStack
import json
from pathlib import Path
import re
import subprocess

from accessory_controller import Controller
from android_input_check import changed_stereo_frames, first_stereo_frames, send_watch_message


def exercise(port, adb, radio, get_log, app_log, wait_for, latest_states, bumble_python=None):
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
                                      latest_states, phone_handles, initial_log, initial, bumble_python)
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
                       phone_handles, initial_log, initial, bumble_python):
    fixture_log = stack.enter_context((radio.parent / "accessory.log").open("w"))
    proof = radio.parent / "accessory-proof.json"
    address = "ring:902547"
    process = subprocess.Popen([bumble_python, Path(__file__).with_name("bumble-accessory.py"),
                                str(port), str(proof)],
                               stdout=fixture_log, stderr=subprocess.STDOUT)

    def stop():
        if process.poll() is None:
            process.terminate()
            process.wait(timeout=5)

    stack.callback(stop)
    target = radio / "accessory-target.tmp"
    target.write_text(address)
    target.replace(radio / "accessory-target")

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

    send_watch_message(adb, app_log, wait_for, "watch-sleep", 1)
    blank = wait_for("both displays to blank while the accessory is encrypted",
                     lambda: changed_stereo_frames(radio, initial, blank=True))
    send_watch_message(adb, app_log, wait_for, "watch-wake", 2)
    wait_for("both displays to wake while the accessory is encrypted",
             lambda: changed_stereo_frames(radio, blank, blank=False))

    if ({side: state["guest"][2] for side, state in latest_states().items()} != phone_handles
            or re.search(r"FACECLAW_HCI_DISCONNECTED (?:right|left) ", get_log()[len(initial_log):])):
        raise SystemExit("Phone sessions did not survive accessory pairing")
    return dict(receipt, guest_accessory_handle=handle, phone_handles=phone_handles,
                phone_sessions_preserved=True, bilateral_display_with_encrypted_accessory=True)
