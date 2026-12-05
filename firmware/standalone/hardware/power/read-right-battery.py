#!/usr/bin/env python3
"""Capture the first fresh right-temple battery report from the G2 case."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import re
import sys
import time


PRESENCE = re.compile(rb"\bGLS_L:([01]), GLS_R:([01])\b")
RIGHT_BATTERY = re.compile(
    rb"(?:^|\s)R charging:([01]), done:([01]), vol:(\d+)mv, bat:(\d+), cur:(-?\d+)(?:\s|\\|$)"
)


def capture(port, seat_timeout, dock_window, *, clock=time.monotonic):
    # Arm while undocked so a status already in the serial buffer cannot pass.
    port.reset_input_buffer()
    deadline = clock() + 3
    next_query = clock()
    armed = seated = False
    buffer = b""
    while clock() < deadline:
        now = clock()
        if now >= next_query:
            port.write(b"DEA3\n")
            next_query = now + 0.3
        buffer += port.read(min(4096, port.in_waiting or 1))
        lines = buffer.split(b"\n")
        buffer = lines.pop()[-4096:]
        for line in lines:
            seat = PRESENCE.search(line)
            if not armed and seat:
                if seat[2] != b"0":
                    raise RuntimeError("Lift the right temple before arming the capture.")
                armed = True
                deadline = clock() + seat_timeout
                print("Ready. Seat the right temple once. Lift it as soon as told.", file=sys.stderr, flush=True)
                continue
            if not armed:
                continue
            if seat and seat[2] == b"1" and not seated:
                seated = True
                deadline = clock() + dock_window
            reply = RIGHT_BATTERY.search(line)
            if reply:
                charging, complete, millivolts, percent, current = map(int, reply.groups())
                if 0 < millivolts <= 5000 and 0 <= percent <= 100:
                    print("Lift the right temple now.", file=sys.stderr, flush=True)
                    return {
                        "battery_percent": percent, "battery_mv": millivolts,
                        "charging": bool(charging), "charge_complete": bool(complete),
                        "reported_current": current,
                    }
    if armed:
        print("Lift the right temple now if it is seated.", file=sys.stderr, flush=True)
    if seated:
        raise RuntimeError("The case saw the right temple, but no fresh right battery reply arrived.")
    if armed:
        raise RuntimeError("The case did not confirm the right contact before the deadline.")
    raise RuntimeError("No fresh seating telemetry arrived from the case.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default=os.environ.get(
        "FACECLAW_CASE_PORT", "/dev/serial/by-id/usb-1a86_USB_Serial-if00-port0"))
    parser.add_argument("--seat-timeout", type=float, default=20, help="seconds to wait for you to seat the right temple")
    parser.add_argument("--dock-window", type=float, default=3, help="seconds to wait after detecting contact")
    args = parser.parse_args()
    if not (0 < args.seat_timeout <= 60 and 0 < args.dock_window <= 10):
        parser.error("Seat timeout must be 0–60 seconds and dock window 0–10 seconds, both greater than zero.")
    import serial

    bench = Path(__file__).resolve().parents[4] / "build" / "module-console"
    bench.mkdir(parents=True, exist_ok=True)
    try:
        with (bench / "bench.lock").open("a") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            if (bench / "active-ram.json").exists():
                raise RuntimeError("A bench RAM session is active.")
            with serial.Serial(port=None, baudrate=1_000_000, timeout=0.05, write_timeout=0.2) as port:
                port.port = args.port
                port.dtr = True
                port.rts = False
                port.open()
                result = capture(port, args.seat_timeout, args.dock_window)
        print(json.dumps(result))
    except (OSError, RuntimeError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
