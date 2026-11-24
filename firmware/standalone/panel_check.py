"""Independent pixel reference and transfer acceptance for the JBD4010 fixture."""
import hashlib
import struct
import zlib


def expected_panel(phase):
    # Decode layout per panel pixel rather than the guest's row/byte copy.
    # The virtual profile centers the logical canvas.
    values = bytearray(640 * 480)
    if phase != 1:
        for y in range(96, 384):
            for x in range(32, 608):
                row_pair = (y - 96) // 2
                segment = (x - 31) // 36
                values[y * 640 + x] = (row_pair + segment + phase * 5) % 16
    return values


def preview(packed):
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))

    rows = bytes(level * 17 for byte in packed for level in (byte >> 4, byte & 15))
    scanlines = b"".join(b"\x00" + rows[i:i + 640] for i in range(0, len(rows), 640))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 640, 480, 8, 0, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(scanlines)) + chunk(b"IEND", b""))


def validate(record, destination, stalled, source):
    if (any(record[field] for field in ("gpu_fault", "dma_fault", "blocked_mmio", "halted", "fault_exception"))
            or any(record["architectural_faults"])):
        raise ValueError(f"Panel test encountered a peripheral or CPU fault: {record}")
    if stalled:
        if (record["completed"], record["error"], record["gpu_completions"],
                record["dma_started"], record["dma_descriptors"]) != (0, 3, 1, 1, 6):
            raise ValueError(f"Expected a timed-out first frame: {record}")
        if (not record["dma_active"] or not record["dma_enabled"]
                or any(record[key] for key in ("frames", "pio_commands", "pio_completions",
                                              "consumed_bytes", "irq_status", "dma_completed"))):
            raise ValueError(f"Timed-out DMA triggered a false completion: {record}")
        return

    if (record["completed"], record["gpu_completions"], record["dma_started"], record["dma_completed"],
            record["dma_descriptors"], record["pio_completions"], record["consumed_bytes"]) != (3, 3, 3, 3, 27, 3, 460806):
        raise ValueError(f"Unexpected frame or command counts: {record}")
    if any(record[key] for key in ("dma_active", "dma_enabled", "irq_status", "error")):
        raise ValueError(f"Completed transfer left pending work: {record}")
    if record["pio_commands"] != [{"instruction": 0x97, "control": 0xc1, "payload": ""}] * 3:
        raise ValueError(f"Unexpected panel commit sequence: {record}")
    if len(record["frames"]) != 3:
        raise ValueError("Missing panel captures")

    for phase, frame in enumerate(record["frames"]):
        raw = (destination / f"panel-{phase}.bin").read_bytes()
        values = expected_panel(phase)
        pixels = bytes(16 * values[i] + values[i + 1] for i in range(0, len(values), 2))
        expected = pixels + b"\x00\x00"
        metadata = (frame["source"], frame["size"], frame["destination"], frame["device_configuration"],
                    frame["instruction_configuration"], frame["mixed_mode"], frame["xip_configuration"])
        if metadata != (source, 153602, 0, 0x40161, 0x630062, 5, 0x45ec):
            raise ValueError(f"Unexpected DMA address, format or instruction: {frame}")
        if raw != expected or frame["sha256"] != hashlib.sha256(expected).hexdigest():
            raise ValueError(f"Packed pixel or tail mismatch in frame {phase}")
        (destination / f"panel-{phase}.png").write_bytes(preview(raw[:-2]))
    record["pixels_compared"] = 3 * 640 * 480
    record["zero_tail_bytes_per_frame"] = 2
