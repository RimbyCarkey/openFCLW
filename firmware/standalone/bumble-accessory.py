#!/usr/bin/env python3
"""Disposable BLE R1 peripheral for the live standalone accessory test."""

import argparse
import asyncio
from importlib.metadata import version
import json
from pathlib import Path

from bumble.device import Device, DeviceConfiguration
from bumble.hci import Address
from bumble.pairing import PairingConfig, PairingDelegate
from bumble.transport import open_transport


async def run(port, proof):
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
        temporary = proof.with_suffix(".tmp")
        temporary.write_text(json.dumps(dict(bumble_version=version("bumble"), secure_connections=True,
                                             encrypted=True, ltk_derived=True)))
        temporary.replace(proof)
        await asyncio.Event().wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", type=int)
    parser.add_argument("proof", type=Path)
    options = parser.parse_args()
    asyncio.run(run(options.port, options.proof))
