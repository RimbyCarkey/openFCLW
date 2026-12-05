"""Check one installed G2 temple for an application reply over BLE."""
import argparse
import asyncio
from binascii import crc_hqx
import json
from pathlib import Path
import re
import secrets
import sys

WRITE = "00002760-08c2-11e1-9073-0e8ac72e5401"
NOTIFY = "00002760-08c2-11e1-9073-0e8ac72e5402"


def settings_query(sequence, token):
    """Encode the ordinary SID 0x09 read with a one-byte protobuf token."""
    body = bytes((8, 2, 16, token, 0x22, 2, 8, 1))
    return bytes((0xaa, 0x21, sequence, len(body) + 2, 1, 1, 9, 0x20)) + body + crc_bytes(body)


def crc_bytes(body):
    return crc_hqx(body, 0xffff).to_bytes(2, "little")


def matches_reply(frame, sequence, token):
    if (len(frame) < 16 or frame[:3] != bytes((0xaa, 0x12, sequence))
            or frame[3] + 8 != len(frame) or frame[4:8] != b"\x01\x01\x09\x00"):
        return False
    body = frame[8:-2]
    return (body.startswith(bytes((8, 2, 16, token, 0x22)))
            and body[5] <= len(body) - 6 and frame[-2:] == crc_bytes(body))


def matches_advertisement(address, advertised_address, manufacturer_data, serial):
    return (advertised_address.upper() == address
            and manufacturer_data.get(0x5245) == serial + bytes.fromhex(address.replace(":", ""))[::-1] + b"\x01")


async def check(address, serial, timeout):
    from bleak import BleakClient, BleakScanner
    from bleak.exc import BleakError

    # Active LE discovery can solicit a scan response. It does not connect or pair.
    def selected(device, advertisement):
        return matches_advertisement(address, device.address, advertisement.manufacturer_data, serial)

    print("Scanning for the selected temple. Keep the glasses out of the case.", file=sys.stderr, flush=True)
    try:
        device = await BleakScanner.find_device_by_filter(selected, timeout=timeout)
    except (BleakError, OSError) as error:
        raise RuntimeError("BLE scan could not start or complete.") from error
    if device is None:
        return {"advertisement": False, "application_reply": False, "result": "unobserved"}
    result = {"advertisement": True, "application_reply": False, "result": "advertisement_only"}
    sequence, token = secrets.randbelow(255) + 1, secrets.randbelow(127) + 1
    seen = asyncio.Event()
    query_started = False

    def notification(_sender, value):
        if query_started and matches_reply(value, sequence, token):
            seen.set()

    try:
        async with asyncio.timeout(15):
            async with BleakClient(device, timeout=10) as link:
                await link.start_notify(NOTIFY, notification)
                query_started = True
                await link.write_gatt_char(WRITE, settings_query(sequence, token), response=False)
                await asyncio.wait_for(seen.wait(), timeout=3)
    except (BleakError, TimeoutError, OSError) as error:
        result["link_outcome"] = type(error).__name__
    if seen.is_set():
        result.update(application_reply=True, result="application_running")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path, help="Local manifest for the installed Daily firmware")
    parser.add_argument("--side", choices=("left", "right"), default="left")
    parser.add_argument("--scan-seconds", type=int, default=30)
    args = parser.parse_args()
    if not sys.platform.startswith("linux") or not 1 <= args.scan_seconds <= 90:
        parser.error("This check requires Linux and a scan duration of 1–90 seconds.")
    try:
        manifest = json.loads(args.manifest.read_text())
        address = manifest["addresses"][args.side].upper()
        serial = manifest["serial"].encode("ascii")
        if not re.fullmatch(r"(?:[0-9A-F]{2}:){5}[0-9A-F]{2}", address) or not re.fullmatch(rb"[A-Z0-9]{14}", serial):
            raise ValueError("Invalid installed temple identity in the manifest.")
        result = asyncio.run(check(address, serial, args.scan_seconds))
    except (ImportError, KeyError, ValueError, OSError, RuntimeError) as error:
        parser.exit(2, f"{error}\n")
    print(json.dumps({"side": args.side, **result}))
    return 0 if result["application_reply"] else 1


if __name__ == "__main__":
    sys.exit(main())
