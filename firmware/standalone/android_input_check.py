"""Check modeled field-102 gestures through the Android BLE session."""
from binascii import crc_hqx
import ctypes
import ctypes.util
import hashlib
import json
import math
import re
import subprocess
import time
from xml.etree import ElementTree as xml

from android_long_display_check import APP, COMMAND, frame_id, latest_frames, set_command


def notifications(log):
    for side, data in re.findall(r"FACECLAW_HCI_TX (right|left) (02[0-9a-f]+)", log):
        packet = bytes.fromhex(data)
        if packet[9:14] != bytes.fromhex("1b4500aa12") or packet[18:20] != bytes((9, 1)):
            continue
        body = packet[20:-2]
        if (body[:10] != bytes.fromhex("08031000b20606464301") or len(body) != 13
                or packet[15] != len(body) + 2 or body[-1] != 0
                or int.from_bytes(packet[-2:], "little") != crc_hqx(body, 0xffff)):
            raise SystemExit("Invalid field-102 notification from the standalone guest")
        yield side, body[10], body[11]


def events(log):
    return [(int(kind), int(source)) for kind, source in re.findall(
        r"idle gesture forwarded by CFW: type=(\d+) source=(\d+)", log)]


def check_ring_reports(radio, get_log, app_log, wait_for, *, reconnect=False):
    pattern = (r"standalone ring input type=(\d+) source=(\d+) tick=(\d+) "
               r"raw=(\d+) aux=(\d+) speed=(\d+)")

    def notifications_for(log):
        for side, data in re.findall(r"FACECLAW_HCI_TX (right|left) (02[0-9a-f]+)", log):
            packet = bytes.fromhex(data)
            body = packet[20:-2]
            if packet[18:20] != bytes((0xe0, 1)) or body[13:17] != bytes((82, 73, 1, 1)):
                continue
            if (packet[9:14] != bytes.fromhex("1b4500aa12") or len(body) != 25
                    or packet[15] != len(body) + 2
                    or int.from_bytes(packet[-2:], "little") != crc_hqx(body, 0xffff)):
                raise SystemExit("Invalid raw R1 notification from the standalone guest")
            yield side, body

    def inject(side, report):
        before_wire = len(get_log())
        before_app = len(re.findall(pattern, app_log()))
        target = radio / f"ring-input-{side}"
        pending = target.with_suffix(".tmp")
        pending.write_text(report.hex() + chr(10))
        pending.replace(target)
        wait_for(f"{side} raw R1 input", lambda:
                 f"FACECLAW_HCI_RING_INPUT {side} {report.hex()}" in get_log()[before_wire:])
        return before_wire, before_app

    # This is the input report used by the pinned Blackwall ring wake scenario.
    reference = bytes.fromhex("00096100020aa7e8030000")
    controls = () if reconnect else (("left", bytes((1,)) + reference[1:]),
                                      ("right", bytes((1,)) + reference[1:]))
    for side, report in controls:
        before_wire, before_app = inject(side, report)
        time.sleep(0.6)
        if list(notifications_for(get_log()[before_wire:])) or len(re.findall(pattern, app_log())) != before_app:
            raise SystemExit(f"Unexpected raw notification for {side} report {report.hex()}")

    observed = []
    cases = (("left", 2, 3),)
    if not reconnect:
        cases += tuple(("right", raw, event) for raw, event in ((2, 3), (0, 9), (8, 10), (4, 1),
                                                                 (5, 2), (9, 11), (10, 14), (1, 0), (99, 127)))
    for side, raw, event in cases:
        report = reference[:4] + bytes((raw,)) + reference[5:]
        tick = 1000 if raw == 2 else 0xfffffff0 + len(observed)
        report = report[:7] + tick.to_bytes(4, "little")
        before_wire, before_app = inject(side, report)
        callback = tuple(map(str, (event, 2, tick, raw, report[5], report[6])))
        wait_for(f"Android raw R1 callback {callback}",
                 lambda: callback in re.findall(pattern, app_log())[before_app:])
        body = bytes((8, 2, 0x6a, 21, 0x1a, 19, 8, event, 16, 2, 0xa2, 6, 12, 82, 73, 1, 1))
        body += report[4:7] + bytes(1) + report[7:]
        if (list(notifications_for(get_log()[before_wire:])) != [("right", body)]
                or re.findall(pattern, app_log())[before_app:] != [callback]):
            raise SystemExit(f"Raw R1 metadata duplicated or changed: {report.hex()}")
        if side == "left":
            prefix = bytes((0xa7, 3)) + report
            crc = crc_hqx(prefix, 0xffff).to_bytes(2, "little")
            if f"FACECLAW_HCI_INPUT_UART left {(prefix + crc).hex()}" not in get_log()[before_wire:]:
                raise SystemExit("Left R1 report did not cross the UART0 peer link")
        observed.append(dict(ingress=side, event_type=event, ring_type=raw, ring_tick=tick,
                             ring_aux=report[5], ring_speed=report[6]))
    return observed


def received_wake_control(log, side, operation, nonce):
    fragments = {}
    expected = bytes.fromhex("08011000aa0606464301") + bytes((operation,)) + nonce
    for raw in re.findall(rf"FACECLAW_HCI_RX {side} (02[0-9a-f]+)", log):
        packet = bytes.fromhex(raw)
        header = int.from_bytes(packet[1:3], "little")
        handle = header & 0xfff
        if header & 0x3000 == 0x2000 and len(packet) >= 9:
            length = int.from_bytes(packet[5:7], "little") + 4
            fragments[handle] = (length, packet[5:])
        elif header & 0x3000 == 0x1000 and handle in fragments:
            length, payload = fragments[handle]
            fragments[handle] = (length, payload + packet[5:])
        if handle not in fragments:
            continue
        length, payload = fragments[handle]
        if len(payload) < length:
            continue
        del fragments[handle]
        if (len(payload) == length and payload[2:7] == bytes.fromhex("0400524200")
                and payload[7:9] == bytes.fromhex("aa21") and payload[13:15] == bytes((9, 0x20))
                and payload[15:-2] == expected
                and int.from_bytes(payload[-2:], "little") == crc_hqx(expected, 0xffff)):
            return True
    return False


def has_context_notification(log, sid, payload):
    checksum = crc_hqx(payload, 0xffff).to_bytes(2, "little")
    for wire in re.findall(r"FACECLAW_HCI_TX right (02[0-9a-f]+)", log):
        packet = bytes.fromhex(wire)
        if (packet[9:14] == bytes.fromhex("1b4500aa12") and packet[18:20] == bytes((sid, 1))
                and packet[20:] == payload + checksum):
            return True
    return False


def microphone_sample(radio, get_log, wait_for, side, payload, kind):
    before = len(get_log())
    target = radio / f"mic-input-{side}"
    pending = target.with_suffix(".tmp")
    pending.write_text(payload + "\n")
    pending.replace(target)
    marker = f"FACECLAW_HCI_MIC_{kind} {side} {payload}"
    wait_for(marker, lambda: marker in get_log()[before:])
    return before


def encode_lc3_tone():
    library = ctypes.util.find_library("lc3")
    if not library:
        raise SystemExit("The mixed-microphone fixture needs host liblc3")
    lc3 = ctypes.CDLL(library)
    lc3.lc3_encoder_size.argtypes = [ctypes.c_int, ctypes.c_int]
    lc3.lc3_encoder_size.restype = ctypes.c_uint
    lc3.lc3_setup_encoder.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
    lc3.lc3_setup_encoder.restype = ctypes.c_void_p
    lc3.lc3_encode.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p,
                               ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
    lc3.lc3_encode.restype = ctypes.c_int
    state = ctypes.create_string_buffer(lc3.lc3_encoder_size(10_000, 16_000))
    encoder = lc3.lc3_setup_encoder(10_000, 16_000, 0, state)
    if not encoder:
        raise SystemExit("Could not initialize the fixture LC3 encoder")
    pcm = (ctypes.c_int16 * 160)(*(round(12_000 * math.sin(2 * math.pi * i / 16)) for i in range(160)))
    frame = ctypes.create_string_buffer(40)
    frames = []
    for _ in range(5):
        if lc3.lc3_encode(encoder, 0, pcm, 1, len(frame), frame):
            raise SystemExit("Could not encode the fixture tone")
        frames.append(frame.raw)
    return b"".join(frames)


def check_mixed_microphone(adb, radio, get_log, app_log, wait_for):
    encoded = encode_lc3_tone()
    wire = encoded.hex()

    def control(command, label, marker):
        offset = len(app_log())
        set_command(adb, command)
        wait_for(label, lambda: all(expected in app_log()[offset:] for expected in (label, marker)))

    control("mixed-mic-start", "Got ACK for G2 mic enable", "standalone mixed mic started=true")
    decoded = []
    for counter in range(2):
        offset = len(app_log())
        start = microphone_sample(radio, get_log, wait_for, "right", wire, "LC3")
        marker = rf"standalone LC3 arm=R counter={counter} samples=800 peak=(\d+)"
        result = wait_for(f"Android decoding LC3 sample {counter}", lambda: re.search(marker, app_log()[offset:]))
        if int(result[1]) < 1000:
            raise SystemExit("The decoded LC3 tone amplitude was too low")
        payload = f"1b4a00{wire}00000000{counter:02x}"
        if not any(line.startswith("FACECLAW_HCI_TX right ") and line.endswith(payload)
                   for line in get_log()[start:].splitlines()):
            raise SystemExit("The right temple did not send the exact mixed LC3 packet")
        decoded.append(dict(counter=counter, samples=800, peak=int(result[1])))

    control("mixed-mic-stop", "Got ACK for G2 mic disable", "standalone mixed mic stopped=true")
    offset = len(app_log())
    start = microphone_sample(radio, get_log, wait_for, "right", wire, "LC3")
    time.sleep(0.5)
    if "standalone LC3" in app_log()[offset:] or any(
            line.startswith("FACECLAW_HCI_TX right ") and f"1b4a00{wire}" in line
            for line in get_log()[start:].splitlines()):
        raise SystemExit("Microphone packet emitted after stock disable")
    return dict(stock_start_ack=True, stock_stop_ack=True, sample_rate_hz=16000,
                lc3_payload_sha256=hashlib.sha256(encoded).hexdigest(),
                right_decoded_packets=decoded, sample_suppressed_after_stop=True)


def check_microphone(adb, radio, get_log, app_log, wait_for):
    def status(active, offset):
        return all(f"standalone mic status arm={arm} active={active}" in app_log()[offset:] for arm in ("L", "R"))

    before = len(app_log())
    set_command(adb, "mic-start")
    wait_for("both Android microphone status callbacks", lambda: status(1, before))
    cases = (("right", "R", "0100ff7f00000080"), ("left", "L", "0200030004000500"))
    for side, arm, pcm in cases:
        before = len(app_log())
        wire = microphone_sample(radio, get_log, wait_for, side, pcm, "PCM")
        marker = f"standalone mic pcm arm={arm} bytes={pcm}"
        wait_for(marker, lambda: marker in app_log()[before:])
        prefix = f"FACECLAW_HCI_TX {side}"
        if not any(prefix in line and "1b4a00534d01" in line and line.endswith(pcm)
                   for line in get_log()[wire:].splitlines()):
            raise SystemExit("Microphone sample missed the render characteristic")

    before = len(app_log())
    set_command(adb, "mic-stop")
    wait_for("both Android microphone stop statuses", lambda: status(0, before))
    for side, arm, pcm in cases:
        start = microphone_sample(radio, get_log, wait_for, side, pcm, "PCM")
        time.sleep(0.3)
        if any(f"FACECLAW_HCI_TX {side}" in line and "1b4a00534d01" in line
               for line in get_log()[start:].splitlines()):
            raise SystemExit(f"Microphone packet emitted by {arm} after stop")
    return dict(active_status=True, stopped_status=True, samples_per_temple=1, stopped_samples_suppressed=True)


def first_stereo_frames(radio, wait_for):
    return wait_for("both standalone frame captures", lambda:
                    latest_frames(radio) if all(any(radio.glob(f"{side}-frame-*.raw"))
                                                for side in ("right", "left")) else None)


def changed_stereo_frames(radio, previous, *, blank):
    frames = latest_frames(radio)
    for side, path in frames.items():
        if frame_id(path) <= frame_id(previous[side]):
            return None
        pixels = path.read_bytes()
        if len(pixels) != 576 * 288 or (not any(pixels)) != blank:
            return None
    return frames


def read_panel_text(path):
    width, height, scale = 576, 288, 3
    pixels = path.read_bytes()
    peak = max(pixels)
    palette = bytes(255 - min(255, 255 * value // peak) for value in range(256))
    header = "\n".join(("P5", f"{width * scale} {height * scale}", "255", ""))
    image = bytearray(header.encode())
    for offset in range(0, len(pixels), width):
        row = pixels[offset:offset + width].translate(palette)
        enlarged = bytes(value for value in row for _ in range(scale))
        image.extend(enlarged * scale)
    result = subprocess.run(["tesseract", "stdin", "stdout", "--psm", "11"], input=image,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True, timeout=10)
    return result.stdout.decode()


def send_watch_message(adb, app_log, wait_for, name, sequence):
    offset = len(app_log())
    set_command(adb, name)
    marker = f"standalone watch ack seq={sequence} ok=true jsReady=true"
    wait_for(marker, lambda: marker in app_log()[offset:])


def wait_for_display_text(radio, wait_for, previous, *expected):
    checked = {}

    def matching_frames():
        frames = changed_stereo_frames(radio, previous, blank=False)
        if frames is None:
            return None
        for path in frames.values():
            if path not in checked:
                lines = {line.strip().replace(" ", "") for line in read_panel_text(path).splitlines()}
                checked[path] = set(expected).issubset(lines)
        return frames if all(checked[path] for path in frames.values()) else None

    return wait_for(f"{', '.join(expected)} on both temples", matching_frames)


def check_watch_messages(adb, radio, app_log, wait_for):
    initial = first_stereo_frames(radio, wait_for)
    send_watch_message(adb, app_log, wait_for, "watch-sleep", 1)
    blank = wait_for("right and left blank frames after the watch sleep message",
                     lambda: changed_stereo_frames(radio, initial, blank=True))
    send_watch_message(adb, app_log, wait_for, "watch-wake", 2)
    awake = wait_for("right and left visible frames after the watch wake message",
                     lambda: changed_stereo_frames(radio, blank, blank=False))
    send_watch_message(adb, app_log, wait_for, "watch-crown", 3)

    send_watch_message(adb, app_log, wait_for, "watch-calculator", 4)
    calculator = wait_for("new frames after the watch launch command",
                          lambda: changed_stereo_frames(radio, awake, blank=False))
    send_watch_message(adb, app_log, wait_for, "watch-text", 5)
    typed = wait_for_display_text(radio, wait_for, calculator, "12+34", "46")

    send_watch_message(adb, app_log, wait_for, "watch-sleep-for-side", 7)
    blank = wait_for("blank frames before exercising the watch side button",
                     lambda: changed_stereo_frames(radio, typed, blank=True))
    send_watch_message(adb, app_log, wait_for, "watch-side-back", 6)
    side_wake = wait_for("watch side-button double-click to wake both temples",
                         lambda: changed_stereo_frames(radio, blank, blank=False))
    return dict(android_wear_message_handler=True, sleep_blank_both=True, wake_visible_both=True,
                crown_scroll_acknowledged=True, calculator_text_acknowledged=True,
                calculator_expression="12 + 34", calculator_result="46",
                calculator_text_frames={side: dict(file=path.name, sha256=hashlib.sha256(path.read_bytes()).hexdigest())
                                        for side, path in typed.items()},
                side_button_wake_frames={side: path.name for side, path in side_wake.items()})


def tap_android_control(adb, wait_for, description, matches):
    path = "/data/local/tmp/faceclaw-input-window.xml"

    def locate():
        adb("shell", "uiautomator", "dump", path)
        root = xml.fromstring(adb("shell", "cat", path))
        for node in root.iter("node"):
            if node.get("package") == APP and node.get("enabled") == "true" and matches(node):
                x0, y0, x1, y1 = map(int, re.findall(r"\d+", node.get("bounds", "")))
                if x1 > x0 and y1 > y0:
                    return str((x0 + x1) // 2), str((y0 + y1) // 2)
        return None

    coordinates = wait_for(description, locate)
    adb("shell", "input", "tap", *coordinates)

def check_phone_keyboard(adb, radio, app_log, wait_for):
    send_watch_message(adb, app_log, wait_for, "watch-calculator", 4)
    initial = first_stereo_frames(radio, wait_for)
    tap_android_control(adb, wait_for, "phone keyboard button", lambda node: node.get("content-desc") == "Keyboard input")
    tap_android_control(adb, wait_for, "phone keyboard editor", lambda node: node.get("class") == "android.widget.EditText")
    adb("shell", "input", "text", "13+29")
    draft = wait_for_display_text(radio, wait_for, initial, "13+29")
    tap_android_control(adb, wait_for, "To App button", lambda node: node.get("text", "").casefold() == "to app")
    answer = wait_for_display_text(radio, wait_for, draft, "13+29", "42")
    return dict(phone_keyboard_ui=True, expression="13+29", result="42",
                frames={stage: {side: dict(file=path.name, sha256=hashlib.sha256(path.read_bytes()).hexdigest())
                                for side, path in frames.items()}
                        for stage, frames in (("draft", draft), ("answer", answer))})


def check_neural_band(adb, radio, app_log, wait_for, *, press_before_hold=False, trace_menu_route=False):
    initial = first_stereo_frames(radio, wait_for)
    offset = len(app_log())
    set_command(adb, "watch-sleep")
    wait_for("watch sleep setup acknowledgement",
             lambda: "standalone watch ack seq=1 ok=true jsReady=true" in app_log()[offset:])
    blank = wait_for("blank frames on both temples", lambda: changed_stereo_frames(radio, initial, blank=True))

    set_command(adb, "band-double-tap")
    awake = wait_for("Neural Band double tap to wake both temples",
                     lambda: changed_stereo_frames(radio, blank, blank=False))

    before_hold = awake
    if press_before_hold:
        offset = len(app_log())
        set_command(adb, "band-middle-press")
        wait_for("Neural Band middle press reaching the native listener",
                 lambda: "source=fixture gesture=press finger=1" in app_log()[offset:])
        time.sleep(0.5)
        before_hold = latest_frames(radio)

    set_command(adb, "band-system-menu")
    menu = wait_for("Neural Band hold to draw new menu frames",
                    lambda: changed_stereo_frames(radio, before_hold, blank=False))
    if any(menu[side].read_bytes() == before_hold[side].read_bytes() for side in menu):
        raise SystemExit("Neural Band hold did not change both display images")
    if press_before_hold:
        for side, path in menu.items():
            text = read_panel_text(path)
            if "System" not in text or "Return to Home" not in text:
                raise SystemExit(f"{side}: middle press and hold did not render the System menu")
    set_command(adb, "band-release")
    # Release leaves the system menu open. A second double tap dismisses it.
    time.sleep(0.5)
    set_command(adb, "band-double-tap")
    dismissed = wait_for("Neural Band double tap to dismiss the menu",
                         lambda: changed_stereo_frames(radio, menu, blank=False))
    if any(dismissed[side].read_bytes() != awake[side].read_bytes() for side in dismissed):
        raise SystemExit("Dismissing the menu did not restore both awake images")

    if trace_menu_route:
        normal_route = app_log()
        if ("FaceclawBandRoute band=queued" not in normal_route
                or "FaceclawBandRoute shell=menu-opened" not in normal_route):
            raise SystemExit("The unlocked Band hold did not trace through to the System menu")
        send_watch_message(adb, app_log, wait_for, "watch-lock", 8)
        offset = len(app_log())
        set_command(adb, "band-system-menu")
        locked = wait_for("locked Band hold reaching the controller",
                          lambda: app_log()[offset:] if "FaceclawBandRoute controller=locked" in app_log()[offset:] else None)
        if "FaceclawBandRoute band=queued" not in locked or "FaceclawBandRoute shell=menu-opened" in locked:
            raise SystemExit("The locked hold did not stop at the controller")
        offset = len(app_log())
        set_command(adb, "band-release")
        wait_for("release after the locked Band hold",
                 lambda: "source=fixture gesture=release finger=1" in app_log()[offset:])
        send_watch_message(adb, app_log, wait_for, "watch-unlock", 9)

    frames = {}
    for state, paths in (("sleep", blank), ("wake", awake), ("menu", menu), ("dismissed", dismissed)):
        frames[state] = {}
        for side, path in paths.items():
            pixels = path.read_bytes()
            frames[state][side] = dict(file=path.name, sha256=hashlib.sha256(pixels).hexdigest(),
                                       nonzero_pixels=sum(bool(pixel) for pixel in pixels))
    result = dict(neural_band_native_gesture_callback=True, restored_awake_images=True, frames=frames)
    if press_before_hold:
        result.update(middle_press_before_hold=True, system_menu_text_both_eyes=True)
    if trace_menu_route:
        result["menu_route_unlocked"] = "shell=menu-opened"
        result["menu_route_locked"] = "controller=locked"
    return result


def exercise(adb, radio, get_log, app_log, wait_for, latest_states, process, *, stream_check=False):
    def inject(side, source, subtype, kind=1):
        if process.poll() is not None:
            raise SystemExit("The idle input bridge stopped")
        record = kind << 16 | source << 8 | subtype
        before_wire = len(get_log())
        before_app = len(events(app_log()))
        target = radio / f"input-sample-{side}"
        pending = target.with_suffix(".tmp")
        pending.write_text(f"{record:x}\n")
        pending.replace(target)
        wait_for(f"the {side} fixture record to reach the guest mailbox", lambda:
                 f"FACECLAW_HCI_INPUT_SAMPLE {side} {record:05x}" in get_log()[before_wire:])
        return before_wire, before_app

    def ignored(side, source, subtype):
        before_wire, before_app = inject(side, source, subtype)
        time.sleep(0.6)
        if list(notifications(get_log()[before_wire:])) or len(events(app_log())) != before_app:
            raise SystemExit(f"Unexpected idle notification for {side} source {source} subtype {subtype}")

    def hardware_touch():
        observed = []
        cases = (("right", "initial", 3, 1), ("left", "initial", 3, 3),
                 ("right", "000400003412cdab0180ffff5ac317e9", 0, 1))
        for side, wire, event, source in cases:
            before_app = len(app_log())
            before_wire = len(get_log())
            target = radio / f"touch-gpio-{side}"
            pending = target.with_suffix(".tmp")
            pending.write_text(wire + chr(10))
            pending.replace(target)
            marker = f"standalone sys input type={event} source={source}"
            wait_for(marker, lambda: marker in app_log()[before_app:])
            body = bytes((8, 2, 0x6a, 6, 0x1a, 4, 8, event, 16, source))
            if (f"FACECLAW_HCI_TOUCH_GPIO {side} {wire}" not in get_log()[before_wire:]
                    or not has_context_notification(get_log()[before_wire:], 0xe0, body)):
                raise SystemExit(f"Missing GPIO27/IOM5 notification for event {event}")
            observed.append(dict(ingress=side, event=event, source=source))
        return observed

    def foreground_touch():
        observed = []
        for source, mapped in ((0, 3), (1, 1)):
            for event in (9, 10, 11, 0, 1, 2, 3):
                before = len(app_log())
                wire, _ = inject("right", source, event, kind=4)
                marker = f"standalone sys input type={event} source={mapped}"
                wait_for(marker, lambda: marker in app_log()[before:])
                body = bytes((8, 2, 0x6a, 6, 0x1a, 4, 8, event, 16, mapped))
                if not has_context_notification(get_log()[wire:], 0xe0, body):
                    raise SystemExit(f"Missing foreground touch notification: {marker}")
                observed.append(dict(source=source, event_source=mapped, event_type=event))
        return observed

    def context_events():
        observed = []
        for kind, subtype, sid, body, marker in (
            (2, 0, 0x10, "080310002a0408011000", "wear state OFF_HEAD"),
            (2, 1, 0x10, "080310002a0408011001", "wear state ON_HEAD"),
            (3, 6, 0xe0, "08026a061a04080c1000", "head-up forwarded by CFW while page on screen"),
            (3, 7, 0xe0, "08026a061a04080f1000", "head-down forwarded by CFW"),
        ):
            before_app = len(app_log())
            before_wire, _ = inject("right", 0, subtype, kind)
            wait_for(marker, lambda: marker in app_log()[before_app:])
            payload = bytes.fromhex(body)
            if not has_context_notification(get_log()[before_wire:], sid, payload):
                raise SystemExit(f"Missing expected standalone context notification: {marker}")
            observed.append(marker)
        return observed

    try:
        ignored("right", 0, 0)
        ring_reports = check_ring_reports(radio, get_log, app_log, wait_for)
        hardware = hardware_touch()
        foreground = foreground_touch()
        context = context_events()
        microphone = check_microphone(adb, radio, get_log, app_log, wait_for) if stream_check else None
        if stream_check:
            before = len(app_log())
            wire, _ = inject("right", 0, 1, kind=6)
            wait_for("Android Even AI wake-word callback", lambda:
                     "standalone wake word callback" in app_log()[before:])
            if not has_context_notification(get_log()[wire:], 7, bytes.fromhex("08011a020801")):
                raise SystemExit("Missing wake-word notification on Even AI SID 7")
            (radio / "mic-and-wake-word.json").write_text(json.dumps(
                dict(microphone=microphone, modeled_wake_word_callback=True), indent=2) + chr(10))
        set_command(adb, "arm-idle-touch")

        def armed():
            states = latest_states()
            return (len(states) == 2 and all(state["controls"]["wake_active"] for state in states.values())
                    and "queue shutdown" in app_log())

        wait_for("both guest wake leases and Android's suspended session", armed)
        ignored("left", 1, 0)
        ignored("right", 0, 17)
        ignored("right", 2, 0)
        observed = []
        for source, event_source in ((0, 3), (1, 1), (4, 2)):
            for subtype, code, event_type in ((0, 2, 0), (3, 3, 9), (14, 4, 10)):
                before_wire, before_app = inject("right", source, subtype)
                expected_wire = ("right", code, source)
                expected_event = (event_type, event_source)
                wait_for(f"Android idle event {expected_event}",
                         lambda: expected_event in events(app_log())[before_app:])
                if (list(notifications(get_log()[before_wire:])) != [expected_wire]
                        or events(app_log())[before_app:] != [expected_event]):
                    raise SystemExit(f"Idle input duplicated or changed: {expected_wire}, {expected_event}")
                observed.append(dict(source=source, subtype=subtype, event_source=event_source,
                                     event_type=event_type))

        before = len(app_log())
        wire, _ = inject("right", 0, 6, kind=5)
        pattern = r"claimed deferred dashboard wake nonce=(\d+) \(head-up\)"
        match = wait_for("Android deferred head-up claim", lambda: re.search(pattern, app_log()[before:]))
        nonce = int(match[1])
        nonce_wire = nonce.to_bytes(2, "little")
        wake_body = bytes.fromhex("08031000b2060646430105") + nonce_wire
        if not has_context_notification(get_log()[wire:], 9, wake_body):
            raise SystemExit("Deferred head-up nonce changed before the Android callback")
        for side in ("right", "left"):
            wait_for(f"{side} deferred wake CLAIM write", lambda:
                     received_wake_control(get_log()[wire:], side, 3, nonce_wire))

        if stream_check:
            set_command(adb, "resume-idle-touch")
            for side in ("right", "left"):
                wait_for(f"{side} deferred wake READY write", lambda:
                         received_wake_control(get_log()[wire:], side, 4, nonce_wire))

        return dict(microphone=microphone, modeled_wake_word_callback=stream_check,
                    deferred_wake_ready_verified=stream_check,
                    idle_inputs=observed, ring_reports=ring_reports, context_events=context,
                    foreground_touch=foreground, gpio_iom5_foreground_touch=hardware, deferred_head_up_nonce=nonce,
                    source_roles_preserved=True,
                    ring_callback_metadata_preserved=True, right_link_only=True,
                    suppressed_before_wake_lease=True, unsupported_records_suppressed=True)
    finally:
        adb("shell", "run-as", APP, "rm", "-f", COMMAND)
