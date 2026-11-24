#!/usr/bin/env python3
"""Disposable BLE R1 peripheral for the live standalone accessory test."""

import argparse
import asyncio
from importlib.metadata import version
import json
from pathlib import Path

from bumble.att import ATT_Error, ATT_INSUFFICIENT_ENCRYPTION_ERROR, ATT_WRITE_NOT_PERMITTED_ERROR
from bumble.core import UUID
from bumble.gatt import Characteristic, CharacteristicValue, Descriptor, Service
from bumble.device import Device, DeviceConfiguration
from bumble.hci import Address
from bumble.pairing import PairingConfig, PairingDelegate
from bumble.transport import open_transport


def write_receipt(path, data):
    temporary = path.with_suffix(".tmp")
    temporary.write_text(json.dumps(data))
    temporary.replace(path)


def add_ring_service(device):
    authorized = asyncio.Event()
    subscribed = asyncio.Event()
    uuid = "bae800{:02x}-4f05-4503-8e65-3af1f7329d1f".format

    async def authorize(connection, value):
        if not connection.is_encrypted:
            raise ATT_Error(ATT_INSUFFICIENT_ENCRYPTION_ERROR)
        if not subscribed.is_set() or value != bytes.fromhex("00358800"):
            raise ATT_Error(ATT_WRITE_NOT_PERMITTED_ERROR)
        # A conforming R1 answers the legacy authorization command with battery status.
        await device.notify_subscriber(connection, notify, bytes.fromhex("00098b005300"))
        authorized.set()

    write = Characteristic(UUID(uuid(0x10)), Characteristic.Properties.WRITE_WITHOUT_RESPONSE,
                           Characteristic.WRITEABLE | Characteristic.WRITE_REQUIRES_ENCRYPTION,
                           CharacteristicValue(write=authorize))
    notify = Characteristic(UUID(uuid(0x11)), Characteristic.Properties.NOTIFY, 0,
                            descriptors=[Descriptor(UUID("2901"), Descriptor.READABLE, b"R1 reports")])
    trailing = Characteristic(UUID(uuid(0x12)), Characteristic.Properties.READ, Characteristic.READABLE, b"")
    other_service = Service(UUID("180f"), [
        Characteristic(UUID("2a19"), Characteristic.Properties.READ, Characteristic.READABLE, bytes((83,)))
    ])
    device.add_services([other_service, Service(UUID(uuid(1)), [write, notify, trailing])])

    @notify.on(notify.EVENT_SUBSCRIPTION)
    def on_subscribe(connection, enabled, indicated):
        if enabled and connection.is_encrypted:
            subscribed.set()
            # A valid-looking report on the right handle before legacy authorization.
            asyncio.create_task(device.notify_subscriber(connection, notify, bytes.fromhex("00096100020aa7d1070000")))

    return notify, authorized, subscribed


# HID Report Protocol. Report 1 is a keyboard with a modifier byte and six keys.
# Report 2 is a relative pointer with three buttons, X, Y, and wheel.
HID_REPORT_MAP = bytes.fromhex(
    "05010906a1018501050719e029e715002501750195088102750895018101"
    "1900296515002565750895068100c0"
    "05010902a10185020901a10005091901290315002501750195038102750595018101"
    "05010930093109381581257f750895038106c0c0"
)


def add_hid_service(device):
    subscribed = set()
    configured = asyncio.Event()
    read_encrypted = Characteristic.READABLE | Characteristic.READ_REQUIRES_ENCRYPTION

    def report(report_id):
        characteristic = Characteristic(UUID("2a4d"), Characteristic.Properties.NOTIFY, 0,
                                        descriptors=[Descriptor(UUID("2908"), read_encrypted, bytes((report_id, 1)))])

        @characteristic.on(characteristic.EVENT_SUBSCRIPTION)
        def on_subscribe(connection, enabled, indicated):
            if enabled and connection.is_encrypted:
                subscribed.add(report_id)
                if len(subscribed) == 2:
                    configured.set()
            else:
                subscribed.discard(report_id)

        return characteristic

    key, pointer = report(1), report(2)
    device.add_service(Service(UUID("1812"), [
        Characteristic(UUID("2a4b"), Characteristic.Properties.READ, read_encrypted, HID_REPORT_MAP),
        key, pointer,
    ]))
    return key, pointer, configured, subscribed


async def wait_for_file(path):
    while not path.exists():
        await asyncio.sleep(0.05)
    path.unlink()


async def send_hid_reports(device, connection, keyboard, pointer, samples):
    for characteristic, sample in zip((keyboard, keyboard, pointer, pointer), samples, strict=True):
        await device.notify_subscriber(connection, characteristic, bytes.fromhex(sample))
        await asyncio.sleep(0.2)


async def relay_ring_samples(device, connection, notify, directory, disconnect):
    request = directory / "r1-notify.hex"
    while not disconnect.exists():
        if request.exists():
            report = bytes.fromhex(request.read_text())
            request.unlink()
            await device.notify_subscriber(connection, notify, report)
        await asyncio.sleep(0.05)


async def run(port, proof, ring_reports, hid):
    async with await open_transport(f"tcp-client:127.0.0.1:{port}") as transport:
        config = DeviceConfiguration(
            name="Faceclaw Fixture HID" if hid else "EVEN R1_902547",
            address=Address("C4:A3:12:90:25:48" if hid else "C4:A3:12:90:25:47"),
            gap_service_enabled=False, gatt_service_enabled=False,
        )
        device = Device.from_config_with_hci(config, transport.source, transport.sink)
        device.pairing_config_factory = lambda _: PairingConfig(
            sc=True, mitm=False, bonding=True,
            delegate=PairingDelegate(local_initiator_key_distribution=0,
                                     local_responder_key_distribution=0),
        )
        if hid:
            keyboard, pointer, configured, subscribed = add_hid_service(device)
        elif ring_reports:
            notify, authorized, subscribed = add_ring_service(device)
        loop = asyncio.get_running_loop()
        paired = loop.create_future()
        reconnected = loop.create_future()
        connections = 0

        @device.on(device.EVENT_CONNECTION)
        def on_connection(connection):
            nonlocal connections
            connections += 1

            @connection.on(connection.EVENT_CONNECTION_ENCRYPTION_CHANGE)
            def on_encryption():
                if connections > 1 and connection.is_encrypted and not reconnected.done():
                    reconnected.set_result(connection)

            @connection.on(connection.EVENT_PAIRING)
            def on_pairing(keys):
                if not paired.done():
                    paired.set_result((connection, keys))
                elif not reconnected.done():
                    reconnected.set_exception(RuntimeError("Accessory started fresh pairing after reconnect"))

            @connection.on(connection.EVENT_PAIRING_FAILURE)
            def on_failure(reason):
                if not paired.done():
                    paired.set_exception(RuntimeError(f"Pairing failure reason {reason:#x}"))

        await device.power_on()
        # The guest uses legacy HCI scan and connect commands.
        device.host.local_le_features &= ~device.host.local_le_features.LE_EXTENDED_ADVERTISING
        name = config.name.encode("ascii")
        advertising = bytes((len(name) + 1, 9)) + name
        if hid:
            advertising += bytes.fromhex("03031218")
        await device.start_advertising(advertising_data=advertising)
        connection, keys = await asyncio.wait_for(paired, 150 if hid else 40)
        if not (connection.sc and connection.is_encrypted and keys.ltk is not None):
            raise RuntimeError("Expected an encrypted Secure Connections session with an LTK")
        write_receipt(proof, dict(bumble_version=version("bumble"), secure_connections=True,
                                  encrypted=True, ltk_derived=True))
        if not (hid or ring_reports):
            await asyncio.Event().wait()
            return

        disconnect = proof.parent / "accessory-disconnect"
        if hid:
            await asyncio.wait_for(configured.wait(), 45)
            write_receipt(proof.parent / "hid-gatt.json", dict(key_handle=keyboard.handle, pointer_handle=pointer.handle))
            await wait_for_file(proof.parent / "hid-send")
            await send_hid_reports(device, connection, keyboard, pointer,
                                   ("0000510000000000", "0000000000000000", "0105fdff", "00000000"))
            await wait_for_file(disconnect)
            configured.clear()
        else:
            await asyncio.wait_for(authorized.wait(), 20)
            write_receipt(proof.parent / "r1-gatt.json", dict(
                encrypted_cccd=True, glass_role_auth=True, report_handle=notify.handle))
            await relay_ring_samples(device, connection, notify, proof.parent, disconnect)
            disconnect.unlink()
            authorized.clear()
        subscribed.clear()
        await connection.disconnect()
        await device.start_advertising(advertising_data=advertising)

        connection = await asyncio.wait_for(reconnected, 55)
        await asyncio.wait_for((configured if hid else authorized).wait(), 25)
        write_receipt(proof.parent / "accessory-reconnect.json", dict(encrypted=True, resubscribed=True))
        if hid:
            await wait_for_file(proof.parent / "hid-send")
            await send_hid_reports(device, connection, keyboard, pointer,
                                   ("0000520000000000", "0000000000000000", "0202ff01", "00000000"))
        else:
            await relay_ring_samples(device, connection, notify, proof.parent, disconnect)
        await asyncio.Event().wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", type=int)
    parser.add_argument("proof", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--ring-reports", action="store_true")
    mode.add_argument("--hid", action="store_true")
    options = parser.parse_args()
    asyncio.run(run(options.port, options.proof, options.ring_reports, options.hid))
