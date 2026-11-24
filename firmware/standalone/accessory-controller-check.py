#!/usr/bin/env python3
"""Disposable Netsim probe for concurrent peripheral and central links."""
import argparse
from contextlib import ExitStack
import json
import socket
import struct

class Controller:
    def __init__(self, stack, port):
        self.socket = stack.enter_context(socket.create_connection(("127.0.0.1", port), timeout=5))
        self.stream = stack.enter_context(self.socket.makefile("rb"))
        self.pending = []
        self.command(0x0c03)
        self.command(0x0c01, bytes((16, 0, 0, 0, 0, 0, 0, 32)))
        self.command(0x2001, bytes((1, 0, 0, 0, 0, 0, 0, 0)))
        self.address = self.command(0x1009)

    def event(self):
        kind, event, length = self.stream.read(3)
        if kind != 4:
            raise ValueError("Expected an HCI event")
        return event, self.stream.read(length)

    def command(self, opcode, data=b""):
        op = struct.pack("<H", opcode)
        self.socket.sendall(bytes((1,)) + op + bytes((len(data),)) + data)
        while True:
            event, payload = self.event()
            if event == 0x0e and payload[1:3] == op:
                if payload[3]:
                    raise RuntimeError(f"Command {opcode:#06x}: status {payload[3]:#04x}")
                return payload[4:]
            if event == 0x0f and payload[2:4] == op:
                if payload[0]:
                    raise RuntimeError(f"Command {opcode:#06x}: status {payload[0]:#04x}")
                return b""
            self.pending.append((event, payload))

    def advertise(self):
        self.command(0x2006, bytes.fromhex("200020000000000000000000000700"))
        self.command(0x200a, b"\x01")

    def connect(self, peer):
        self.command(0x200d, bytes.fromhex("100010000000") + peer.address
                     + bytes.fromhex("00080018000000c80000000000"))

    def connection(self, expected_role):
        while True:
            event, data = self.pending.pop(0) if self.pending else self.event()
            if event != 0x3e or data[0] != 1:
                continue
            if data[1] or data[4] != expected_role:
                raise RuntimeError(f"Unexpected connection complete {data.hex()}")
            return int.from_bytes(data[2:4], "little")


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
