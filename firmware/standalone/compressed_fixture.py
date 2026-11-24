"""Deterministic G2 TPL writes with zlib SYNC_FLUSH record boundaries."""
from binascii import crc_hqx
import random
import struct
import zlib

REVISION = "99623ef7097352da7993ba614161fd6a311e046e"
SOURCES = ("inflate.c", "inftrees.c", "inffast.c", "zutil.c", "adler32.c")


def scenario(acl, connection):
    inputs = [("connected", connection)]
    outcomes = {}
    encoder = zlib.compressobj()

    def append(name, sequence, decoded, reset=False, corrupt=False):
        nonlocal encoder
        if reset:
            encoder = zlib.compressobj()
        body = encoder.compress(decoded) + encoder.flush(zlib.Z_SYNC_FLUSH)
        checksum = crc_hqx(decoded, 0xffff)
        record = struct.pack("<BHH", 5 | (8 if reset else 0), len(body), checksum ^ corrupt) + body
        for offset in range(0, len(record), 9):  # The phone's MTU 23 leaves nine record bytes.
            chunk = record[offset:offset + 9]
            end = offset + len(chunk) == len(record)
            options = 1 | (0x80 if offset == 0 else 0) | (0x40 if end else 0)
            envelope = bytes([options]) + chunk
            tpl = (bytes([0xaa, 0x21, (sequence + offset // 9) % 256, len(chunk) + 3, 1, 1, 0xf0, 0])
                   + envelope + struct.pack("<H", crc_hqx(envelope, 0xffff)))
            inputs.append((name if end else f"{name}_{offset // 9}", acl(0x2040, b"\x52\x42\x00" + tpl)))
        outcomes[name] = sequence, len(decoded), checksum
        return body

    data = b"\x07\x7f" + random.Random(44).randbytes(161)
    append("first", 0xf9, data, reset=True)
    history = append("dictionary", 0x31, data)
    try:
        zlib.decompressobj(-15).decompress(history)
    except zlib.error:
        pass
    else:
        raise ValueError("Dictionary fixture unexpectedly decodes without prior history")
    append("bad_checksum", 0x42, b"\x07\x7f", corrupt=True)
    append("without_reset", 0x66, b"\x1c")
    append("too_large", 0x69, b"\x07\x7f" + bytes(2047), reset=True)
    append("present", 0x77, b"\x1c", reset=True)
    return inputs, outcomes


def validate(records, inputs, outcomes, acl):
    rejected = sent = frames = 0
    wire = b""
    order = ["initial"] + [name for name, _ in inputs]
    if records.keys() != set(order):
        raise ValueError(f"Missing compressed phases: {list(records)}")
    for index, name in enumerate(order):
        if name in ("bad_checksum", "without_reset", "too_large"):
            rejected += 1
        elif name in outcomes:
            sequence, length, checksum = outcomes[name]
            receipt = struct.pack("<BBHBHH", 1, sequence, 0, 1, length, checksum)
            tpl = bytes.fromhex("aa12000b0101f000") + receipt + struct.pack("<H", crc_hqx(receipt, 0xffff))
            wire = acl(0x40, b"\x1b\x45\x00" + tpl)
            sent += 1
        if name == "present":
            frames = 1
        state = records[name]
        if (state["guest"] != [1, index, 0x40 if index else 0, rejected, frames, sent, 0]
                or state["edges"] != index or state["received"] != index or state["sent"] != sent
                or state["irq_pending"] or state["wire_output"] != wire.hex()
                or state["frames"] != frames or state["completions"] != frames
                or state["gpu_completion_at_write"] != frames
                or state["spi_exchanges"] != 2 * (index + sent) or state["iom_commands"] != 2 * (index + sent)
                or state["gpu_fault"] or state["gpu_rejections"] or state["fault_exception"]
                or any(state["architectural_faults"]) or state["halted"] or state["blocked_mmio"]):
            raise ValueError(f"{name} did not match the compressed-record contract: {state}")
