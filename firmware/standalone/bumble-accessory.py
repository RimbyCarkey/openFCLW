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

    return notify, authorized


async def run(port, proof, ring_reports):
    async with await open_transport(f"tcp-client:127.0.0.1:{port}") as transport:
        config = DeviceConfiguration(
            name="EVEN R1_902547", address=Address("C4:A3:12:90:25:47"),
            gap_service_enabled=False, gatt_service_enabled=False,
        )
        device = Device.from_config_with_hci(config, transport.source, transport.sink)
        device.pairing_config_factory = lambda _: PairingConfig(
            sc=True, mitm=False, bonding=True,
            delegate=PairingDelegate(local_initiator_key_distribution=0,
                                     local_responder_key_distribution=0),
        )
        if ring_reports:
            notify, authorized = add_ring_service(device)
        paired = asyncio.get_running_loop().create_future()

        @device.on(device.EVENT_CONNECTION)
        def on_connection(connection):
            @connection.on(connection.EVENT_PAIRING)
            def on_pairing(keys):
                if not paired.done():
                    paired.set_result((connection, keys))

            @connection.on(connection.EVENT_PAIRING_FAILURE)
            def on_failure(reason):
                if not paired.done():
                    paired.set_exception(RuntimeError(f"Pairing failure reason {reason:#x}"))

        await device.power_on()
        # The guest uses legacy HCI scan and connect commands.
        device.host.local_le_features &= ~device.host.local_le_features.LE_EXTENDED_ADVERTISING
        name = config.name.encode("ascii")
        await device.start_advertising(advertising_data=bytes((len(name) + 1, 9)) + name)
        connection, keys = await asyncio.wait_for(paired, 40)
        if not (connection.sc and connection.is_encrypted and keys.ltk is not None):
            raise RuntimeError("Expected an encrypted Secure Connections session with an LTK")
        write_receipt(proof, dict(bumble_version=version("bumble"), secure_connections=True,
                                  encrypted=True, ltk_derived=True))
        if not ring_reports:
            await asyncio.Event().wait()
            return

        await asyncio.wait_for(authorized.wait(), 20)
        write_receipt(proof.parent / "r1-gatt.json", dict(
            encrypted_cccd=True, glass_role_auth=True, report_handle=notify.handle))
        request = proof.parent / "r1-notify.hex"
        while True:
            if request.exists():
                report = bytes.fromhex(request.read_text())
                request.unlink()
                await device.notify_subscriber(connection, notify, report)
            await asyncio.sleep(0.05)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", type=int)
    parser.add_argument("proof", type=Path)
    parser.add_argument("--ring-reports", action="store_true")
    options = parser.parse_args()
    asyncio.run(run(options.port, options.proof, options.ring_reports))
