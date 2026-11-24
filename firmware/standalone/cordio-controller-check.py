#!/usr/bin/env python3
"""Check ECDH commands on a disposable localhost Netsim controller."""
import argparse
import json
import socket


def check(port):
    with socket.create_connection(("127.0.0.1", port), timeout=4) as controller:
        def receive(size):
            data = bytearray()
            while len(data) < size:
                block = controller.recv(size - len(data))
                if not block:
                    raise ConnectionError("Controller closed the connection")
                data.extend(block)
            return bytes(data)

        def event():
            kind, code, size = receive(3)
            if kind != 4:
                raise ValueError(f"Unexpected H4 packet type {kind:#04x}")
            return code, receive(size)

        def command(opcode, params=b""):
            encoded = opcode.to_bytes(2, "little")
            controller.sendall(b"\x01" + encoded + bytes((len(params),)) + params)
            code, data = event()
            if code == 0x0e and data[1:3] == encoded and len(data) >= 4:
                return data[3]
            if code == 0x0f and data[2:4] == encoded:
                return data[0]
            raise ValueError(f"Unexpected HCI event {code:#04x} for command {opcode:#06x}")

        for opcode, params in (
            (0x0c03, b""),
            (0x0c01, bytes((0, 0, 0, 0, 0, 0, 0, 0x20))),
            (0x2001, bytes((0x80, 1, 0, 0, 0, 0, 0, 0))),
        ):
            if command(opcode, params):
                raise SystemExit(f"Controller rejected setup command {opcode:#06x}")

        result = {"read_public_key_status": command(0x2025)}
        if result["read_public_key_status"]:
            return result
        code, public = event()
        if code != 0x3e or len(public) != 66 or public[:2] != b"\x08\x00":
            raise SystemExit("Controller did not return a P-256 public point")
        # For the generator G, the result dG must equal the local public point.
        x = bytes.fromhex("6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296")
        y = bytes.fromhex("4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5")
        generator = x[::-1] + y[::-1]
        for version, opcode, params in ((1, 0x2026, generator), (2, 0x205e, generator + b"\x00")):
            status = command(opcode, params)
            result[f"generate_dhkey_v{version}_status"] = status
            if status == 0:
                code, shared = event()
                if code != 0x3e or len(shared) != 34 or shared[:2] != b"\x09\x00" or shared[2:] != public[2:34]:
                    raise SystemExit(f"DHKey v{version} disagreed with the P-256 generator-point control")
        return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--hci-port", type=int, required=True)
    args = parser.parse_args()
    print(json.dumps(check(args.hci_port), indent=2, sort_keys=True))
