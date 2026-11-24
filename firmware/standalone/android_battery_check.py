"""Check Android charging behavior with explicit emulator-only battery samples."""
from binascii import crc_hqx
import re
import time

from android_long_display_check import APP, COMMAND, available_memory_kib, completion, connections, expected_frame
from android_long_display_check import latest_frames, set_command


def set_sample(radio, percentage, charging):
    path = radio / "battery-right"
    temporary = path.with_suffix(".tmp")
    temporary.write_text(f"{0x10000 | (int(charging) << 8) | percentage:x}\n")
    temporary.replace(path)


def battery_reply(log, percentage, charging):
    nested = bytes((0x22, 4, 0x60, percentage, 0x68, int(charging)))
    for record in re.findall(r"FACECLAW_HCI_TX right (02[0-9a-f]+)", log):
        packet = bytes.fromhex(record)
        if len(packet) < 22 or packet[9:14] != bytes.fromhex("1b4500aa12") or packet[18] != 9:
            continue
        payload = packet[20:-2]
        if nested in payload and crc_hqx(payload, 0xffff) == int.from_bytes(packet[-2:], "little"):
            return True
    return False


def exercise(adb, radio, get_log, app_log, wait_for, latest_states, process):
    minimum_available = available_memory_kib()
    pid = adb("shell", "pidof", APP).decode().strip()

    def guard(check):
        nonlocal minimum_available
        minimum_available = min(minimum_available, available_memory_kib())
        if process.poll() is not None:
            raise SystemExit("The battery fixture stopped")
        return check()

    try:
        wait_for("charging display pause", lambda: guard(lambda: (
            "glasses are charging; pausing display communication" in app_log()
            and "Got ACK for case info(" in app_log()
            and battery_reply(get_log(), 61, True))))
        before = latest_states()
        ready_before = app_log().count("FaceclawComm: session ready")
        links_before = connections(get_log())
        captures = sorted(radio.glob("*-frame-*.raw"))
        set_command(adb, "burst 1 1")
        end = time.monotonic() + 3
        while time.monotonic() < end:
            guard(lambda: True)
            time.sleep(0.5)
        if captures != sorted(radio.glob("*-frame-*.raw")):
            raise SystemExit("The app sent display frames while charging")

        set_sample(radio, 62, False)

        def recovered():
            log = get_log()
            states = latest_states()
            app = app_log()
            return ("glasses removed from charger; reconnecting" in app
                    and battery_reply(log, 62, False)
                    and app.count("FaceclawComm: session ready") > ready_before
                    and all(states[side]["controls"]["framebuffer_active"]
                            and states[side]["controls"]["framebuffer_acquires"]
                            > before[side]["controls"]["framebuffer_acquires"] for side in before))

        wait_for("undock and both framebuffer leases", lambda: guard(recovered), seconds=80)
        # The same pending frame should resume once the app leaves charging mode.
        resumed = wait_for("both resumed display acknowledgments", lambda: guard(lambda: completion(app_log(), 1)))
        if any(path.read_bytes() != expected_frame(1, side) for side, path in latest_frames(radio).items()):
            raise SystemExit("Unexpected resumed display pixels")
        set_command(adb, "blank")
        blank = wait_for("both blank display acknowledgments", lambda: guard(lambda: completion(app_log(), -1, resumed)))
        if any(any(path.read_bytes()) for path in latest_frames(radio).values()):
            raise SystemExit("Display blanking left visible pixels")
        set_command(adb, "wake")
        wait_for("both wake display acknowledgments", lambda: guard(lambda: completion(app_log(), -2, blank)))
        if any(path.read_bytes() != expected_frame(1, side) for side, path in latest_frames(radio).items()):
            raise SystemExit("Wake did not restore the resumed scene")
        if adb("shell", "pidof", APP).decode().strip() != pid:
            raise SystemExit("The Android process restarted during undock")
        return dict(charging_percentage=61, undocked_percentage=62, display_paused=True,
                    stereo_display_resumed=True, blank_and_wake=True, same_android_process=True,
                    bluetooth_connections_before=links_before, bluetooth_connections_after=connections(get_log()),
                    minimum_workstation_available_kib=minimum_available)
    finally:
        adb("shell", "run-as", APP, "rm", "-f", COMMAND)
