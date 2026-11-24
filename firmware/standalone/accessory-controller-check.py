#!/usr/bin/env python3
"""Disposable Netsim probe for concurrent peripheral and central links."""
import argparse
from contextlib import ExitStack
import json

from accessory_controller import Controller


def check(port):
    with ExitStack() as stack:
        phone, glasses, accessory = (Controller(stack, port) for _ in range(3))
        glasses.advertise()
        phone.connect(glasses)
        phone_handle = phone.connection(0)
        peripheral_handle = glasses.connection(1)
        accessory.advertise()
        glasses.connect(accessory)
        central_handle = glasses.connection(0)
        accessory_handle = accessory.connection(1)
        assert peripheral_handle != central_handle
        result = dict(glasses_port_peripheral=peripheral_handle, glasses_port_central=central_handle,
                      phone_handle=phone_handle, accessory_handle=accessory_handle)
        return result

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--hci-port", required=True, type=int)
    args = parser.parse_args()
    print(json.dumps(check(args.hci_port), indent=2))
