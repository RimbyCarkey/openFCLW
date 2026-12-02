"""Compare paced LC3 on a disposable Android emulator with one and two links."""
import base64
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import time

from android_input_check import encode_lc3_tone
from android_long_display_check import set_command

LAB_APP = "com.faceclaw.app.cfwlab"
GROUPS = 20
PERIOD_MS = 50
LATE_MS = 90
HERE = Path(__file__).resolve().parent


def metric(timestamps):
    gaps = [round(b - a, 3) for a, b in zip(timestamps, timestamps[1:])]
    return {"count": len(timestamps), "gaps_ms": gaps,
            "max_gap_ms": max(gaps, default=None), "late_intervals": sum(x > LATE_MS for x in gaps)}


def phone_hci(path, begin, end, tone):
    timestamps = []
    counters = []
    with path.open("rb") as pcap:
        header = pcap.read(24)
        if header[:4] != bytes.fromhex("d4c3b2a1") or struct.unpack_from("<I", header, 20)[0] != 187:
            raise SystemExit("Expected microsecond H4 PCAP from Netsim")
        while record := pcap.read(16):
            if len(record) != 16:
                break
            seconds, micros, count, _ = struct.unpack("<IIII", record)
            packet = pcap.read(count)
            when = seconds * 1000 + micros / 1000
            if (len(packet) == 217 and packet[0] == 2 and packet[9:12] == b"\x1b\x4a\x00"
                    and packet[12:212] == tone and begin <= when <= end):
                timestamps.append(when)
                counters.append(packet[-1])
    return {**metric(timestamps), "counters": counters}


def start_train(radio, tone):
    request = radio / "mic-train-right"
    temporary = request.with_suffix(".tmp")
    temporary.write_text(f"{GROUPS} {PERIOD_MS} {tone.hex()}\n")
    temporary.replace(request)


def check_wire(log, frequency, tone):
    inbound = [tuple(map(int, row)) for row in re.findall(r"FACECLAW_HCI_MIC_IN_TIME right (\d+) (\d+) (\d+)", log)]
    sent = [tuple(map(int, row)) for row in re.findall(r"FACECLAW_HCI_MIC_TX_TIME right (\d+) (\d+)", log)]
    rows = log.splitlines()
    begin = next(i for i, row in enumerate(rows) if "FACECLAW_HCI_MIC_IN_TIME right 0 " in row)
    end = max(i for i, row in enumerate(rows) if "FACECLAW_HCI_MIC_TX_TIME right " in row) if sent else len(rows)
    writes = {side: sum(
        row.startswith(f"FACECLAW_HCI_RX {side} 02") and row.split()[2][18:28] == "524200aa21"
        and row.split()[2][36:38] == "f0" for row in rows[begin:end + 1])
        for side in ("left", "right")}
    expected = range(GROUPS)
    valid_payloads = sum(
        row.startswith("FACECLAW_HCI_TX right 02") and row.endswith(f"1b4a00{tone.hex()}00000000{seq:02x}")
        for seq, row in zip((idx for idx, _ in sent),
                            [line for line in rows if line.startswith("FACECLAW_HCI_TX right 02")
                             and line.split()[2][18:24] == "1b4a00"]))
    return dict(
        scheduled=metric([target * 1000 / frequency for _, target, _ in inbound]),
        injected=metric([at * 1000 / frequency for _, _, at in inbound]),
        max_injection_slip_ms=round(max((at - target for _, target, at in inbound), default=0) * 1000 / frequency, 3),
        firmware_hci=metric([at * 1000 / frequency for _, at in sent]),
        firmware_counters=[idx for idx, _ in sent], input_sequence_complete=[idx for idx, _, _ in inbound] == list(expected),
        valid_firmware_payloads=valid_payloads, stereo_gatt_writes=writes,
        disconnects=len(re.findall(r"FACECLAW_HCI_RX (?:right|left) 04050400", log)))


def check_single_link(device, adb, radio, addresses, tone, get_log, wait_for):
    before_stop = len(get_log())
    adb("shell", "am", "force-stop", LAB_APP)
    wait_for("both Faceclaw links to disconnect", lambda: all(
        f"FACECLAW_HCI_RX {side} 04050400" in get_log()[before_stop:] for side in addresses))
    sdk = Path(os.environ.get("ANDROID_HOME", Path.home() / "Android/Sdk"))
    platform = sdk / "platforms/android-35/android.jar"
    remote = "/data/local/tmp/faceclaw-mic-timing.jar"
    with tempfile.TemporaryDirectory(prefix="faceclaw-mic-timing-") as scratch:
        folder = Path(scratch)
        subprocess.run(["javac", "--release", "8", "-cp", platform, "-d", folder,
                        HERE / "MicTimingAndroid.java",
                        HERE / "hardware/stereo/PairAudioReplay.java"], check=True)
        jar = folder / "timing.jar"
        subprocess.run([sdk / "build-tools/36.0.0/d8", "--lib", platform, "--output", jar,
                        *folder.glob("*.class")], check=True)
        adb("push", str(jar), remote)
        adb("shell", "chmod", "0444", remote)
        offset = len(get_log())
        begin = time.time_ns() / 1e6
        try:
            with (folder / "receive.log").open("w+") as output, subprocess.Popen(
                    ["adb", "-s", device, "shell", "-T", f"CLASSPATH={remote}", "app_process",
                     "/system/bin", "MicTimingAndroid", addresses["right"]],
                    stdin=subprocess.PIPE, stdout=output) as process:
                try:
                    def mic_enabled():
                        for value in re.findall(r"FACECLAW_HCI_RX right (02[0-9a-f]+)", get_log()[offset:]):
                            packet = bytes.fromhex(value)
                            if packet[9:14] == b"\x52\x42\x00\xaa\x21" and packet[18:20] == b"\xe0\x20":
                                return True
                        return None
                    wait_for("single-link mic start request", mic_enabled, seconds=15)
                    start_train(radio, tone)
                    status = process.wait(timeout=30)
                finally:
                    if process.poll() is None:
                        process.kill()
                        process.wait()
                output.seek(0)
                response = output.read()
        finally:
            adb("shell", "rm", "-f", remote)
    samples = [base64.b64decode(s) for s in re.findall(r"^audio_group=(.+)$", response, re.M)]
    arrivals = [int(value) / 1e6 for value in re.findall(r"^audio_arrival_ns=(\d+)$", response, re.M)]
    if status != 0 or len(samples) != GROUPS or any(packet != tone + bytes(4) + bytes([seq])
                                                   for seq, packet in enumerate(samples)):
        raise SystemExit(f"Single-link audio control did not complete, received {len(samples)} groups")
    wire = get_log()[offset:]
    if re.findall(r"FACECLAW_HCI_RX (right|left) 043e130100", wire) != ["right"]:
        raise SystemExit("Expected exactly one new right link in the one-link control")
    return begin, time.time_ns() / 1e6, wire, metric(arrivals)


def exercise(device, pcap, adb, radio, addresses, get_log, app_log, wait_for, output):
    tone = encode_lc3_tone()
    set_command(adb, "burst 1 1", app=LAB_APP)
    wait_for("initial stereo frame", lambda: all(f"standalone rendered {side} " in app_log() for side in addresses))
    frequency = int(re.search(r"FACECLAW_HCI_TICK_FREQUENCY (\d+)", get_log())[1])
    results = {}
    for name, active in (("dual_paused", False), ("dual_active", True)):
        app_offset = len(app_log())
        set_command(adb, "mixed-mic-start", app=LAB_APP)
        # Retain a log boundary for decoder records independently of command acknowledgment.
        wait_for("Android mic start", lambda: app_log().count("standalone mixed mic started=true")
                 >= len(results) + 1)
        if active:
            prior = app_log().count("standalone scheduled frame=")
            set_command(adb, "burst 1 30", app=LAB_APP)
            wait_for("active stereo writes", lambda: app_log().count("standalone scheduled frame=") > prior)
        wire_offset = len(get_log())
        begin = time.time_ns() / 1e6
        start_train(radio, tone)
        wait_for("paced LC3 input", lambda: f"FACECLAW_HCI_MIC_IN_TIME right {GROUPS - 1} " in get_log()[wire_offset:])
        time.sleep(0.8)
        end = time.time_ns() / 1e6
        wire = get_log()[wire_offset:]
        decoded = re.findall(r"(\d+\.\d+).*standalone LC3 arm=R counter=(\d+) samples=(\d+) peak=(\d+)",
                             app_log()[app_offset:])
        result = check_wire(wire, frequency, tone)
        result["android_hci"] = phone_hci(pcap, begin, end, tone)
        result["faceclaw_decoder"] = {**metric([float(at) * 1000 for at, *_ in decoded]),
            "counters": [int(counter) for _, counter, _, _ in decoded],
            "valid_tone_groups": sum(int(samples) == 800 and int(peak) >= 1000 for _, _, samples, peak in decoded)}
        results[name] = result
        set_command(adb, "mixed-mic-stop", app=LAB_APP)
        wait_for("Android mic stop", lambda: app_log().count("standalone mixed mic stopped=true") >= len(results))
    (output / "phone-session.log").write_text(app_log())
    begin, end, wire, callbacks = check_single_link(device, adb, radio, addresses, tone, get_log, wait_for)
    # Netsim can flush the final PCAP block after the last Android callback.
    capture = phone_hci(pcap, begin, end, tone)
    deadline = time.monotonic() + 4
    while capture["count"] < GROUPS and time.monotonic() < deadline:
        time.sleep(0.25)
        capture = phone_hci(pcap, begin, end, tone)
    results["single_link"] = {**check_wire(wire, frequency, tone),
                              "android_hci": capture, "android_gatt": callbacks}
    for name, case in results.items():
        expected_stereo = name == "dual_active"
        if (any(bool(count) != expected_stereo for count in case["stereo_gatt_writes"].values())
                or not case["input_sequence_complete"] or case["disconnects"]):
            raise SystemExit(f"{name} did not hold the requested microphone and stereo workload")

    return dict(requested_group_interval_ms=PERIOD_MS, late_threshold_ms=LATE_MS,
                expected_groups=GROUPS, lc3_payload_sha256=hashlib.sha256(tone).hexdigest(), cases=results)
