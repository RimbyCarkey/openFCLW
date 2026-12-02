"""Exercise the Android patch's app-private stereo workload against live Netsim."""
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess
import time

import sustained_display_check

SIDES = ("right", "left")
APP = "com.faceclaw.app"
MEMORY_HEADROOM_KIB = 5 * 1024 * 1024
COMMAND = "files/standalone-display-lab"


def set_command(adb, command, app=APP):
    script = f"'mkdir -p files && cat > {COMMAND}.tmp && mv {COMMAND}.tmp {COMMAND}'"
    adb("shell", "-T", "run-as", app, "sh", "-c", script, data=command.encode())


def observations(log):
    scheduled = {int(serial): (int(action), int(source), int(messages)) for serial, action, source, messages
                 in re.findall(r"standalone scheduled frame=(\d+) action=(-?\d+) source_ms=(\d+) messages=(\d+)", log)}
    rendered = {side: {} for side in SIDES}
    for side, serial, at, age in re.findall(
            r"standalone rendered (right|left) frame=(\d+) at_ms=(\d+) age_ms=(\d+)", log):
        rendered[side][int(serial)] = (int(at), int(age))
    return scheduled, rendered


def report_timings(values):
    ordered = sorted(values)
    return dict(median=ordered[math.ceil(len(ordered) / 2) - 1],
                p95=ordered[math.ceil(len(ordered) * 0.95) - 1], max=ordered[-1])


def latest_frames(radio):
    return {side: max(radio.glob(f"{side}-frame-*.raw"), key=lambda p: int(p.stem.rsplit("-", 1)[1]))
            for side in SIDES}


def frame_id(path):
    return int(path.stem.rsplit("-", 1)[1])


def expected_frame(action, side):
    width, height = 576, 288
    pixels = bytearray(width * height)
    shift = -2 if side == "right" else 2
    bright_x = 64 + action % 32 * 12 - 32 + shift
    bright_y = 120 + action // 32 * 4 - 96
    dim_x = 208 - 32 + shift
    for y in range(bright_y, bright_y + 72):
        start = y * width + bright_x
        pixels[start:start + 64] = bytes([238]) * 64
    for y in range(194, 234):
        start = y * width + dim_x
        pixels[start:start + 224] = bytes([102]) * 224
    return pixels


def check_pattern_frames(radio, before_ids, count):
    for action in range(1, count + 1):
        for side in SIDES:
            path = radio / f"{side}-frame-{before_ids[side] + action}.raw"
            if path.read_bytes() != expected_frame(action, side):
                raise SystemExit(f"Unexpected app-composited scene in {path.name} for action {action}")


def available_memory_kib():
    available = int(re.search(r"^MemAvailable:\s+(\d+)", Path("/proc/meminfo").read_text(), re.M)[1])
    if available < MEMORY_HEADROOM_KIB:
        raise SystemExit(f"Stopped the Android lab below 5 GiB available memory ({available} KiB)")
    return available


def memory_sample(adb, pid, process):
    sample = {}
    info = adb("shell", "dumpsys", "meminfo", "-s", pid).decode()
    for kind, value in re.findall(r"TOTAL (PSS|RSS):\s*(\d+)", info):
        sample["android_" + kind.lower() + "_kib"] = int(value)
    children = Path(f"/proc/{process.pid}/task/{process.pid}/children").read_text().split()
    if len(children) == 1:
        status = Path(f"/proc/{children[0]}/status").read_text()
        fields = dict(re.findall(r"^(VmRSS|VmHWM):\s+(\d+) kB", status, re.M))
        if len(fields) == 2:
            sample.update(renode_rss_kib=int(fields["VmRSS"]), renode_peak_rss_kib=int(fields["VmHWM"]))
    return sample


def connections(trace):
    return {side: trace.count(f"FACECLAW_HCI_RX {side} 043e130100") for side in SIDES}


def completion(log, action, after=0):
    scheduled, rendered = observations(log)
    return next((serial for serial, row in scheduled.items() if row[0] == action and serial > after
                 and all(serial in rendered[side] for side in SIDES)), None)


def run_workload(count, adb, pid, radio, get_log, log_text, wait_for, latest_states, process):
    before = latest_frames(radio)
    before_ids = {side: frame_id(path) for side, path in before.items()}
    before_links = connections(get_log())
    if before_links != {"right": 1, "left": 1}:
        raise SystemExit(f"Unexpected startup connections: {before_links}")

    memory = [memory_sample(adb, pid, process)]
    last_sample = time.monotonic()
    last_report = 0
    minimum_available = available_memory_kib()
    set_command(adb, f"burst 1 {count}")

    def complete_burst():
        nonlocal last_report, last_sample, minimum_available
        minimum_available = min(minimum_available, available_memory_kib())
        if process.poll() is not None:
            raise SystemExit("The virtual temples exited during the stereo burst")
        scheduled, rendered = observations(log_text())
        completed = {}
        for serial, (action, _, _) in scheduled.items():
            if 1 <= action <= count and all(serial in rendered[side] for side in SIDES):
                if action in completed:
                    raise SystemExit(f"Duplicate stereo acknowledgement for test frame {action}")
                completed[action] = serial
        if len(completed) >= last_report + 25:
            print(f"Confirmed {len(completed)}/{count} stereo frames", flush=True)
            last_report = len(completed)
        if time.monotonic() - last_sample >= 25:
            memory.append(memory_sample(adb, pid, process))
            last_sample = time.monotonic()
        if len(completed) == count:
            return scheduled, rendered, completed
        return None

    scheduled, rendered, completed = wait_for("the Android stereo burst", complete_burst, seconds=max(90, count * 5))
    trace = get_log()
    if connections(trace) != before_links:
        raise SystemExit("A temple reconnected during the consecutive-frame test")
    after = latest_frames(radio)
    for side in SIDES:
        if frame_id(after[side]) - before_ids[side] != count:
            raise SystemExit(f"{side} capture count differs from Android's completed frame count")
    check_pattern_frames(radio, before_ids, count)
    frames = [completed[action] for action in range(1, count + 1)]
    if frames != list(range(frames[0], frames[0] + count)):
        raise SystemExit("Android produced unexpected extra frames during the controlled burst")

    frequency = int(re.search(r"FACECLAW_HCI_TICK_FREQUENCY (\d+)", trace)[1])
    stamps = {side: {int(index): int(tick) for index, tick in re.findall(
        rf"FACECLAW_HCI_FRAME_TIME {side} (\d+) (\d+)", trace)} for side in SIDES}
    skew = [abs(stamps["right"][before_ids["right"] + index] - stamps["left"][before_ids["left"] + index])
            * 1000 / frequency for index in range(1, count + 1)]
    age = [max(rendered[side][serial][1] for side in SIDES) for serial in frames]
    finish = [max(rendered[side][serial][0] for side in SIDES) for serial in frames]
    message_peak = max(scheduled[serial][2] for serial in frames)
    epochs = {side: trace.count(f"FACECLAW_HCI_RING_REUSE {side} ") for side in SIDES}
    if message_peak > 96 or (count >= 334 and not all(epochs.values())):
        raise SystemExit(f"Expected bounded queueing and ring reuse: {message_peak=} {epochs=}")

    expected_wake = {side: hashlib.sha256(path.read_bytes()).hexdigest() for side, path in after.items()}
    set_command(adb, "blank")
    blank = wait_for("an app-blanked frame on both temples", lambda: completion(log_text(), -1, frames[-1]))
    if any(any(path.read_bytes()) for path in latest_frames(radio).values()):
        raise SystemExit("App blanking committed a nonzero pixel")
    set_command(adb, "wake")
    wake = wait_for("the app to restore the retained scene", lambda: completion(log_text(), -2, blank))
    if expected_wake != {side: hashlib.sha256(path.read_bytes()).hexdigest()
                         for side, path in latest_frames(radio).items()}:
        raise SystemExit("Wake did not reproduce the retained image")

    def drop_and_recover(side, other, action, after_serial):
        initial = latest_states()
        prior = connections(get_log())
        previous_capture = frame_id(latest_frames(radio)[side])
        (radio / f"drop-{side}").touch()
        set_command(adb, f"burst {action} {action}")

        def dropped():
            match = re.search(rf"FACECLAW_HCI_DISCONNECTED {side} (.+)", get_log())
            return json.loads(match[1]) if match else None

        partial = wait_for(f"{side} temple to drop during DRAW", dropped)
        if not 0 < partial["rows"] < 288 or partial["captures"] != previous_capture:
            raise SystemExit(f"{side} link did not drop with an unpublished partial frame: {partial}")

        def rejoined():
            states = latest_states()
            return (connections(get_log()) == {**prior, side: prior[side] + 1}
                    and states[side]["guest"][2] not in (0, initial[side]["guest"][2])
                    and states[other]["guest"][2] == initial[other]["guest"][2]
                    and all(states[eye]["controls"]["framebuffer_acquires"] >
                            initial[eye]["controls"]["framebuffer_acquires"] for eye in SIDES))

        wait_for(f"{side} temple to recover with the {other} link retained", rejoined)

        def recovered_frame():
            _, rendered = observations(log_text())
            complete = {serial for serial in rendered[side].keys() & rendered[other].keys()
                        if serial > after_serial}
            if not complete:
                return None
            # The replayed scene has no original frame-timing ID.
            if any(path.read_bytes() != expected_frame(action, eye) for eye, path in latest_frames(radio).items()):
                return None
            return max(complete)

        recovered = wait_for("the intended stereo pixels after reconnect", recovered_frame)
        print(f"Verified {side} mid-frame disconnect and reconnect", flush=True)
        return recovered, dict(interrupted=partial, surviving_link=other, recovered_serial=recovered)

    right, right_proof = drop_and_recover("right", "left", count + 1, wake)
    _, left_proof = drop_and_recover("left", "right", count + 2, right)
    if adb("shell", "pidof", APP).decode().strip() != pid:
        raise SystemExit("Android app restarted during the stereo test")

    memory.append(memory_sample(adb, pid, process))
    if any(len(sample) != 4 for sample in memory):
        raise SystemExit(f"Incomplete memory receipts: {memory}")
    elapsed_ms = finish[-1] - scheduled[frames[0]][1]
    return dict(
        consecutive_frames=count, first_workload_capture={side: index + 1 for side, index in before_ids.items()},
        elapsed_ms=elapsed_ms, completed_stereo_fps=round(count * 1000 / elapsed_ms, 3),
        frame_age_ms=report_timings(age), inter_eye_capture_skew_ms=report_timings([round(value, 3) for value in skew]),
        peak_queued_display_messages_per_frame=message_peak, ring_reuses=epochs,
        blank_and_wake=True, same_process=True, right_recovery=right_proof, left_recovery=left_proof,
        minimum_workstation_available_kib=min(minimum_available, available_memory_kib()),
        memory_samples_kib=memory,
    )


def exercise(device, count, adb, radio, get_log, current_app_log, wait_for, latest_states, process, root):
    pid = adb("shell", "pidof", APP).decode().strip()
    wait_for("both initial Android frames", lambda: sustained_display_check.samples(radio, current_app_log(), 0, {}))
    path = root / "workload.log"
    with path.open("wb") as record:
        logger = subprocess.Popen(["adb", "-s", device, "logcat", "--pid", pid, "-T", "1",
                                   "-s", "FaceclawComm:I"], stdout=record, stderr=subprocess.STDOUT)
        try:
            return run_workload(count, adb, pid, radio, get_log, lambda: path.read_text(errors="replace"),
                                wait_for, latest_states, process)
        finally:
            logger.terminate()
            logger.wait(timeout=10)
            adb("shell", "run-as", APP, "rm", "-f", COMMAND)
