"""Verify standalone guest resets with the same Android app process."""
import json
import re
import time

from android_long_display_check import (
    APP, COMMAND, SIDES, available_memory_kib, completion, connections, expected_frame,
    latest_frames, set_command,
)


def exercise(adb, radio, get_log, app_log, wait_for, latest_states, process):
    minimum_available = available_memory_kib()
    pid = adb("shell", "pidof", APP).decode().strip()

    def guarded_wait(description, check):
        def guarded():
            nonlocal minimum_available
            minimum_available = min(minimum_available, available_memory_kib())
            if process.poll() is not None:
                raise SystemExit("The virtual temples stopped during the reboot check")
            return check()

        return wait_for(description, guarded)

    def scene_matches(action, after):
        serial = completion(app_log(), action, after)
        if serial and all(path.read_bytes() == expected_frame(action, side)
                          for side, path in latest_frames(radio).items()):
            return serial
        return None

    def app_in_foreground():
        activities = adb("shell", "dumpsys", "activity", "activities")
        top = re.search(rb"topResumedActivity=([^\n]+)", activities)
        return APP.encode() in top[1] if top else None

    def reboot(side, survivor, action, after):
        initial = latest_states()
        old_handle = initial[side]["guest"][2]
        other_handle = initial[survivor]["guest"][2]
        prior_log = get_log()
        offset = len(prior_log)
        prior_connections = connections(prior_log)
        start = time.monotonic()
        (radio / f"reboot-{side}").touch()

        def recovered():
            log = get_log()
            states = latest_states()
            if (connections(log) == {**prior_connections, side: prior_connections[side] + 1}
                    and states[side]["guest"][2]
                    and states[survivor]["guest"][2] == other_handle
                    and f"FACECLAW_HCI_ADDRESS {side} " in log[offset:]
                    and all(states[eye]["subscribed"] and states[eye]["controls"]["framebuffer_active"]
                            for eye in SIDES)):
                return states[side]["guest"][2]
            return None

        handle = guarded_wait(f"{side} temple cold boot and reconnection", recovered)
        recovery_ms = round((time.monotonic() - start) * 1000)
        trace = get_log()[offset:]
        commands = re.findall(rf"FACECLAW_HCI_TX {side} 01([0-9a-f]{{4}})", trace)
        states = [json.loads(payload) for payload in re.findall(rf"FACECLAW_HCI_STATE {side} (.+)", trace)]
        if (f"FACECLAW_HCI_REBOOT {side} {old_handle}" not in trace
                or commands[:6] != ["030c", "010c", "0120", "0620", "0820", "0a20"]
                or f"FACECLAW_HCI_RX {survivor} 04050400" in trace
                or not any(not state["guest"][2] and not state["subscribed"]
                           and not any(state["controls"].values()) for state in states)):
            raise SystemExit(f"{side} did not cold boot independently")
        set_command(adb, f"burst {action} {action}")
        serial = guarded_wait(f"app-acknowledged stereo pixels after the {side} reboot",
                              lambda: scene_matches(action, after))
        if adb("shell", "pidof", APP).decode().strip() != pid:
            raise SystemExit("Faceclaw restarted during temple recovery")
        return serial, dict(rebooted_handle=old_handle, reconnected_handle=handle, retained_handle=other_handle,
                            cold_start_opcodes=commands[:6], reset_cleared_session=True,
                            controller_address_unchanged=True, reconnect_ms=recovery_ms, stereo_frame=serial)

    try:
        guarded_wait("the Faceclaw activity in the foreground", app_in_foreground)
        set_command(adb, "burst 1 1")
        first = guarded_wait("initial app-acknowledged stereo pixels", lambda: scene_matches(1, 0))
        second, right = reboot("right", "left", 2, first)
        adb("shell", "input", "keyevent", "KEYCODE_HOME")
        guarded_wait("Android leaving the Faceclaw activity",
                     lambda: app_in_foreground() is False)
        _, left = reboot("left", "right", 3, second)
        if app_in_foreground() is not False:
            raise SystemExit("Android brought Faceclaw to the foreground during recovery")
        return dict(right_foreground_reboot=right, left_background_reboot=left, same_android_process=True,
                    minimum_workstation_available_kib=minimum_available)
    finally:
        adb("shell", "run-as", APP, "rm", "-f", COMMAND)
