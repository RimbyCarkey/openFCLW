"""Drive the app's phone mirror and verify an in-flight, single-temple disconnect."""
import hashlib
import json
import re
from xml.etree import ElementTree as xml


def samples(radio, app_log, minimum_serial, minimum_captures):
    acked = {side: set() for side in ("right", "left")}
    for side, number in re.findall(r"standalone rendered (right|left) frame=(\d+)", app_log):
        acked[side].add(int(number))
    serials = sorted(n for n in acked["right"] & acked["left"] if n > minimum_serial)
    expected = {(side, int(number)): checksum for side, checksum, number in re.findall(
        r"standalone expected (right|left) ([0-9a-f]{8}) frame=(\d+)", app_log)}
    for serial in serials:
        result = {}
        for side in acked:
            candidates = sorted(radio.glob(f"{side}-frame-*.raw"),
                                key=lambda path: int(path.stem.rsplit("-", 1)[1]))
            for index, candidate in enumerate(candidates, 1):
                if index <= minimum_captures.get(side, 0):
                    continue
                data = candidate.read_bytes()
                if len(data) != 576 * 288 or not any(data):
                    continue
                digest = 0x811c9dc5
                for value in data:
                    digest = ((digest ^ value) * 0x01000193) & 0xffffffff
                if f"{digest:08x}" == expected.get((side, serial)):
                    result[side] = {"sha256": hashlib.sha256(data).hexdigest(), "capture": index,
                                    "nonzero_pixels": sum(bool(value) for value in data)}
                    break
        if result.keys() == acked.keys():
            return {"serial": serial, "eyes": result}
    return None


def mirror_swipe(adb, recover=False):
    path = "/data/local/tmp/faceclaw-mirror-window.xml"
    adb("shell", "uiautomator", "dump", path)
    tree = xml.fromstring(adb("shell", "cat", path))
    images = []
    for node in tree.iter("node"):
        if node.get("package") != "com.faceclaw.app" or node.get("class") != "android.widget.ImageView":
            continue
        x0, y0, x1, y1 = (int(value) for value in re.findall(r"\d+", node.get("bounds", "")))
        images.append(((x1 - x0) * (y1 - y0), x0, y0, x1, y1))
    if not images or max(images)[0] < 10000:
        raise SystemExit("Could not locate Faceclaw's phone mirror")
    _, x0, y0, x1, y1 = max(images)
    x = (x0 + x1) // 2
    top = y0 + (y1 - y0) // 4
    bottom = y1 - (y1 - y0) // 4
    first, last = (top, bottom) if recover else (bottom, top)
    adb("shell", "input", "swipe", str(x), str(first), str(x), str(last), "250")


def exercise(adb, radio, get_log, current_app_log, wait_for, latest_states):
    pid_before = adb("shell", "pidof", "com.faceclaw.app").strip()
    first = wait_for("first nonblank frame on both temples", lambda: samples(radio, current_app_log(), 0, {}))
    first_counts = {side: eye["capture"] for side, eye in first["eyes"].items()}

    def later_than(reference, counts, distinct=True):
        frame = samples(radio, current_app_log(), reference["serial"], counts)
        if frame and (not distinct or any(
            eye["sha256"] != reference["eyes"][side]["sha256"] for side, eye in frame["eyes"].items()
        )):
            return frame
        return None

    mirror_swipe(adb)
    second = wait_for("changed frame after a mirror swipe", lambda: later_than(first, first_counts))
    second_counts = {side: eye["capture"] for side, eye in second["eyes"].items()}
    connected = {side: get_log().count(f"FACECLAW_HCI_RX {side} 043e130100") for side in second_counts}
    if connected != {"right": 1, "left": 1}:
        raise SystemExit(f"First and changed frames did not share the original connections: {connected}")
    first_handles = {side: state["guest"][2] for side, state in latest_states().items()}

    (radio / "drop-right").touch()
    mirror_swipe(adb, recover=True)

    def dropped():
        match = re.search(r"FACECLAW_HCI_DISCONNECTED right (.+)", get_log())
        if not match:
            return None
        record = json.loads(match[1])
        if not 0 < record["rows"] < 288 or record["captures"] != int(
                sorted(radio.glob("right-frame-*.raw"), key=lambda path: int(path.stem.rsplit("-", 1)[1]))
                [second_counts["right"] - 1].stem.rsplit("-", 1)[1]):
            raise SystemExit(f"Right link did not drop with an unpublished partial frame: {record}")
        return record

    partial = wait_for("right temple to disconnect during a partial frame", dropped)

    def reconnected():
        log = get_log()
        app = current_app_log()
        states = latest_states()
        return (app.count("FaceclawComm: session ready") >= 2
                and log.count("FACECLAW_HCI_RX right 043e130100") == 2
                and log.count("FACECLAW_HCI_RX left 043e130100") == 1
                and all(state["controls"]["framebuffer_acquires"] >= 2 for state in states.values())
                and states["right"]["guest"][2] not in (0, first_handles["right"])
                and states["left"]["guest"][2] == first_handles["left"])

    wait_for("automatic reconnect with the left link retained", reconnected)
    recovery = wait_for("a complete stereo frame after reconnect", lambda: later_than(second, second_counts, False))
    if adb("shell", "pidof", "com.faceclaw.app").strip() != pid_before:
        raise SystemExit("Faceclaw restarted during the automatic reconnect proof")
    return {"initial": first, "changed": second, "recovered": recovery, "interrupted_right": partial}
