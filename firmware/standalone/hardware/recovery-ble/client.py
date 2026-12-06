"""Sign a RAM recovery package or exercise the right-only recovery GATT service."""
import argparse
import asyncio
from contextlib import asynccontextmanager
import json
import os
from pathlib import Path
import struct
import sys

CHARACTERISTIC = "73746964-0429-49a0-9305-20ee2f520011"
NAME = "openFCLW R OTA"
IDLE, RECEIVING, VERIFIED, REJECTED, INTERRUPTED, INSTALLED = range(6)


def make_key(private_path, public_path):
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric import ec

    key = ec.generate_private_key(ec.SECP256R1())
    point = key.public_key().public_bytes(serialization.Encoding.X962,
                                         serialization.PublicFormat.UncompressedPoint)
    with os.fdopen(os.open(private_path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as private:
        private.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                        serialization.NoEncryption()))
    with public_path.open("xb") as public:
        public.write(point[1:])


def package(image, key_path, side="R"):
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec, utils

    if not 8 <= len(image) <= 65536:
        raise ValueError("Expected an image of 8–65536 bytes")
    key = serialization.load_pem_private_key(key_path.read_bytes(), password=None)
    if not isinstance(key, ec.EllipticCurvePrivateKey) or not isinstance(key.curve, ec.SECP256R1):
        raise ValueError("Expected a P-256 signing key")
    message = struct.pack("<4sc3xI", b"OFU1", side.encode("ascii"), len(image)) + image
    r, s = utils.decode_dss_signature(key.sign(message, ec.ECDSA(hashes.SHA256())))
    return message + r.to_bytes(32, "big") + s.to_bytes(32, "big")


def command(op, number=0, payload=b""):
    return bytes([op]) + (struct.pack("<I", number) if op in (1, 2) else b"") + payload


async def exercise(address, bundle, seconds=30, install=False):
    from bleak import BleakClient, BleakScanner
    from bleak.exc import BleakDBusError

    def match(device, data):
        return device.address.upper() == address.upper() and data.local_name == NAME

    async def status(link):
        version, state, offset = struct.unpack("<BBI", await link.read_gatt_char(CHARACTERISTIC))
        if version != 1:
            raise RuntimeError("Unexpected recovery protocol version")
        return state, offset

    async def write(link, request):
        await link.write_gatt_char(CHARACTERISTIC, request, response=True)

    @asynccontextmanager
    async def connected(device):
        link = BleakClient(device, timeout=10)
        await link.connect()
        try:
            yield link
        finally:
            try:
                await link.disconnect()
            except EOFError:
                # BlueZ sometimes closes its D-Bus connection during disconnect.
                # A fresh connection must still prove that the transfer cleared.
                print("BlueZ closed the bus during disconnect.", file=sys.stderr)
            except BleakDBusError as error:
                if error.dbus_error != "org.bluez.Error.NotConnected":
                    raise

    device = await BleakScanner.find_device_by_filter(match, timeout=seconds)
    if device is None:
        raise RuntimeError("Right OTA advertisement was not found")

    # Deliberately disconnect in mid-transfer, then use a fresh connection.
    async with connected(device) as link:
        await write(link, command(1, len(bundle)))
        await write(link, command(2, 0, bundle[:12]))
        if await status(link) != (RECEIVING, 12):
            raise RuntimeError("Wrong progress after first chunk")
        print("Partial write acknowledged.", file=sys.stderr, flush=True)
    device = await BleakScanner.find_device_by_filter(match, timeout=seconds)
    if device is None:
        raise RuntimeError("Right OTA advertisement did not resume after disconnect")
    async with connected(device) as link:
        if await status(link) != (INTERRUPTED, 0):
            raise RuntimeError("Partial package survived disconnect")
        print("Interrupted state confirmed after reconnect.", file=sys.stderr, flush=True)
        await write(link, command(1, len(bundle)))
        # The default ATT MTU works with these write requests on every backend.
        for offset in range(0, len(bundle), 15):
            await write(link, command(2, offset, bundle[offset:offset + 15]))
        if await status(link) != (RECEIVING, len(bundle)):
            raise RuntimeError("Incomplete package")
        await write(link, command(3))
        state, retained = await status(link)
        if state != VERIFIED or retained != (len(bundle) if install else 0):
            raise RuntimeError("The verification result does not match the selected mode")
        if install:
            await write(link, command(5))
            if await status(link) != (INSTALLED, 0):
                raise RuntimeError("The image was not staged for trial boot")
    return {"scope": "right-only BLE RAM recovery", "package_bytes": len(bundle),
            "partial_bytes_before_disconnect": 12, "interrupted_transfer_cleared": True,
            "signed_transfer_verified": True, "persistent_commit": install}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    keygen = sub.add_parser("keygen")
    keygen.add_argument("private", type=Path)
    keygen.add_argument("public", type=Path)
    sign = sub.add_parser("pack")
    sign.add_argument("image", type=Path)
    sign.add_argument("key", type=Path)
    sign.add_argument("output", type=Path)
    test = sub.add_parser("test")
    test.add_argument("address")
    test.add_argument("package", type=Path)
    test.add_argument("--install", action="store_true", help="Expect publication in a provisioned persistent OTA layout")
    args = parser.parse_args()
    if args.action == "keygen":
        make_key(args.private, args.public)
    elif args.action == "pack":
        args.output.write_bytes(package(args.image.read_bytes(), args.key))
    else:
        print(json.dumps(asyncio.run(exercise(args.address, args.package.read_bytes(), install=args.install))))


if __name__ == "__main__":
    main()
