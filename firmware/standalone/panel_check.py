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


def expected_pio(profile):
    if profile == "unknown":
        return [], []
    if profile.startswith("hongshi"):
        if profile == "hongshi-bad-id":
            return [], [(0, 0x7906, 0x10421, "00")]
        writes = [
            "7a5500", "78be84", "7a7e02", "7aa540", "78f13f", "78e2ff",
            "78f7fc", "78780a", "787c12", "78b780", "78b080", "78f028",
        ]
        reads = [(0, 0x7906, 0x10421, "01"),
                 (0, 0x79f0, 0x10421, "00" if profile.endswith("bad-init") else "28")]
        return [(0, 0x30081, payload) for payload in writes], reads

    reads = [(0x9f, 0, 0x40441, "00000000" if profile == "bad-id" else "12345678")]
    if profile in ("bad-id", "hardware-pio-unknown-id"):
        return [], reads
    reads += [(0x05, 0, 0x10441, "5a"),
              (0x35, 0, 0x10441, "00" if profile == "bad-init" else "01")]
    writes = [(0x66, 0xc1, ""), (0x99, 0xc1, ""), (0x06, 0xc1, ""), (0x01, 0x100c1, "10")]
    if profile == "normal":
        writes += [(0x97, 0xc1, "")] * 3
    return writes, reads


def validate(record, destination, profile, source):
    hongshi = profile.startswith("hongshi")
    variant = 0 if profile == "unknown" else 2 if hongshi else 1
    if record["variant"] != variant:
        raise ValueError(f"Unexpected panel selection: {record}")
    if (any(record[field] for field in ("gpu_fault", "dma_fault", "blocked_mmio", "halted", "fault_exception"))
            or any(record["architectural_faults"])):
        raise ValueError(f"Panel test encountered a peripheral or CPU fault: {record}")
    writes, reads = expected_pio(profile)
    commands = [(entry["instruction"], entry["control"], entry["payload"])
                for entry in record["pio_commands"]]
    replies = [(entry["instruction"], entry["address"], entry["control"], entry["payload"])
               for entry in record["pio_replies"]]
    if commands != writes or replies != reads or record["pio_completions"] != len(writes):
        raise ValueError(f"Unexpected MSPI initialization or commit commands: {record}")

    if profile == "stalled":
        expected = (0, 3, 1, 1, 6, True)
    elif profile not in ("normal", "hongshi"):
        expected = (0, 1, 0, 0, 0, False)
    else:
        expected = None
    if expected is not None:
        actual = (record["completed"], record["error"], record["gpu_completions"],
                  record["dma_started"], record["dma_descriptors"], record["dma_active"])
        if (actual != expected or record["dma_enabled"] != record["dma_active"]
                or any(record[key] for key in ("frames", "consumed_bytes", "irq_status", "dma_completed"))):
            raise ValueError(f"Failed panel setup or timeout triggered a frame: {record}")
        return

    if (record["completed"], record["gpu_completions"], record["dma_started"], record["dma_completed"],
            record["dma_descriptors"], record["consumed_bytes"]) != (3, 3, 3, 3, 27, 460806):
        raise ValueError(f"Unexpected frame or command counts: {record}")
    if any(record[key] for key in ("dma_active", "dma_enabled", "irq_status", "error")):
        raise ValueError(f"Completed transfer left pending work: {record}")
    if len(record["frames"]) != 3:
        raise ValueError("Missing panel captures")

    for phase, frame in enumerate(record["frames"]):
        raw = (destination / f"panel-{phase}.bin").read_bytes()
        values = expected_panel(phase)
        pixels = bytes(16 * values[i] + values[i + 1] for i in range(0, len(values), 2))
        expected = pixels + b"\x00\x00"
        metadata = (frame["source"], frame["size"], frame["destination"], frame["device_configuration"],
                    frame["instruction_configuration"], frame["mixed_mode"], frame["xip_configuration"])
        transfer = (0x32002c00, 0x60061, 0, 5, 0x054c) if hongshi else (0, 0x40161, 0x630062, 5, 0x45ec)
        if metadata != (source, 153602, *transfer):
            raise ValueError(f"Unexpected DMA address, format or instruction: {frame}")
        if raw != expected or frame["sha256"] != hashlib.sha256(expected).hexdigest():
            raise ValueError(f"Packed pixel or tail mismatch in frame {phase}")
        (destination / f"panel-{phase}.png").write_bytes(preview(raw[:-2]))
    record["pixels_compared"] = 3 * 640 * 480
    record["zero_tail_bytes_per_frame"] = 2


def validate_hardware_pio(record, destination, *, offset_sweep, startup_black=False):
    if (record["completed"], record["variant"], record["gpu_completions"]) != (3, 1, 3):
        raise ValueError("The hardware PIO driver did not complete three JBD4010 frames")
    if (any(record[key] for key in ("error", "fault_exception", "blocked_mmio", "halted", "gpu_fault",
                                    "pio_uncommitted_rows", "dma_completed"))
            or any(record["architectural_faults"])):
        raise ValueError("The PIO capture encountered a fault or left rows uncommitted")
    offsets = [entry["payload"] for entry in record["pio_commands"] if entry["instruction"] == 0xc0]
    expected_offsets = ["0000", "0014", "1800", "1814"] if offset_sweep else []
    if offsets != expected_offsets + ["0c0a"]:
        raise ValueError("The PIO capture did not apply the expected panel offsets")
    record["panel_offsets_wire_hex"] = offsets
    planes = record.pop("pio_planes")
    if len(planes) != 3 + startup_black:
        raise ValueError("Unexpected number of committed sets of PIO rows")
    if startup_black:
        commands = record["pio_commands"]
        commit = planes[0]["commit_index"]
        if ([entry["instruction"] for entry in commands[:commit + 2]]
                != [0x66, 0x99, 0x06, 0x01, 0x97, 0xa9]):
            raise ValueError("The startup black plane did not commit before the first offset")
    row_addresses = [(row << 18) | 0xff for row in range(480)]
    captures = []
    for phase, plane in enumerate(planes):
        raw = (destination / plane["file"]).read_bytes()
        if plane["addresses"] != row_addresses or len(raw) != 480 * 322:
            raise ValueError(f"PIO phase {phase} did not address all 480 rows in order")
        if any(raw[end - 2:end] != b"\0\0" for end in range(322, len(raw) + 1, 322)):
            raise ValueError(f"PIO phase {phase} had a nonzero row tail")
        packed = b"".join(raw[start:start + 320] for start in range(0, len(raw), 322))
        viewing_phase = phase - startup_black
        pixels = expected_panel(viewing_phase) if viewing_phase >= 0 else bytes(640 * 480)
        expected = bytes(16 * pixels[i] + pixels[i + 1] for i in range(0, len(pixels), 2))
        if packed != expected:
            raise ValueError(f"PIO phase {phase} differs from the independent pixel reference")
        captures.append(packed)
        (destination / f"panel-pio-{phase}.png").write_bytes(preview(packed))
    if startup_black:
        record["startup_black_rows"] = 480
        record["startup_black_sha256"] = hashlib.sha256(captures.pop(0)).hexdigest()
    record["rows_verified_per_frame"] = 480
    record["packed_plane_sha256"] = [hashlib.sha256(packed).hexdigest() for packed in captures]
    record["black_plane_nonzero_bytes"] = sum(map(bool, captures[1]))
    return captures


def model_stale_edge_rows(captures, destination, rows):
    """Visualize an explicit stale-scanout hypothesis downstream of verified bus bytes."""
    import random

    edge_bytes = rows * 320
    result = {}
    for eye, seed in (("left", 17), ("right", 29)):
        randomizer = random.Random(seed)
        top, bottom = [bytes(randomizer.randrange(5) * 16 + randomizer.randrange(5)
                             for _ in range(edge_bytes)) for _ in range(2)]
        for phase, packed in enumerate(captures):
            scanout = top + packed[edge_bytes:-edge_bytes] + bottom
            (destination / f"hypothetical-{eye}-{phase}.png").write_bytes(preview(scanout))
        result[eye] = hashlib.sha256(top + bottom).hexdigest()
    return dict(model="assumed retained scanout rows downstream of SPI", rows_per_edge=rows,
                different_edge_hash_per_eye=result)
