#!/usr/bin/env python3
"""Exercise two-channel PCM framing and a modeled four-channel LC3 relay."""
import ctypes as c
import ctypes.util
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
RATE = 16000
SAMPLES = 160
FRAME_US = 10000
FRAME_BYTES = 40
TONES = (500, 800, 1200, 1600)
SM = struct.Struct("<2sBBHIBHBBhhH")
PEER = struct.Struct("<BHIBBB")


def signal(frequency, start=0, count=SAMPLES):
    return [round(8000 * math.sin(2 * math.pi * frequency * n / RATE))
            for n in range(start, start + count)]


def require(condition, description):
    if not condition:
        raise ValueError(description)


def check_raw(work):
    class MicStream(c.Structure):
        _fields_ = [("renewed_ms", c.c_uint32), ("frames", c.c_uint32),
                    ("configuration", c.c_uint8 * 9), ("active", c.c_bool)]

    output = work / "mic-stream.so"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC",
                    str(HERE / "mic-stream.c"), "-o", str(output)], check=True)
    mic = c.CDLL(str(output))
    mic.mic_control.argtypes = [c.POINTER(MicStream), c.c_char_p, c.c_size_t, c.c_uint32]
    mic.mic_control.restype = c.c_bool
    mic.mic_frame.argtypes = [c.POINTER(MicStream), c.c_uint32, c.c_char_p, c.c_size_t, c.c_void_p]
    mic.mic_frame.restype = c.c_size_t
    config = bytes.fromhex("4d43010100030100a000000002")
    receipt = {}
    for side, frequencies in zip(("left", "right"), (TONES[:2], TONES[2:])):
        stream = MicStream()
        require(mic.mic_control(c.byref(stream), config, len(config), 12), "PCM arm failed")
        channels = [signal(frequency, count=10) for frequency in frequencies]
        pcm = b"".join(struct.pack("<hh", a, b) for a, b in zip(*channels))
        wire = c.create_string_buffer(SM.size + len(pcm))
        size = mic.mic_frame(c.byref(stream), 13, pcm, len(pcm), wire)
        require(size == len(wire), "PCM output length differs")
        header = SM.unpack_from(wire)
        require(header == (b"SM", 1, 2, 0, 13, 2, 160, 0, 1, 0, 0, len(pcm)),
                "PCM stream metadata differs")
        decoded = list(zip(*struct.iter_unpack("<hh", wire.raw[SM.size:])))
        require(decoded == [tuple(channel) for channel in channels], "PCM channel content differs")
        receipt[side] = {"channels": 2, "samples_per_channel": 10, "byte_exact": True}
    return receipt


class Codec:
    def __init__(self):
        library = ctypes.util.find_library("lc3")
        require(library is not None, "Host liblc3 is required")
        self.lib = c.CDLL(library)
        for mode in ("encoder", "decoder"):
            size = getattr(self.lib, f"lc3_{mode}_size")
            size.argtypes = (c.c_int, c.c_int)
            size.restype = c.c_uint
            setup = getattr(self.lib, f"lc3_setup_{mode}")
            setup.argtypes = (c.c_int, c.c_int, c.c_int, c.c_void_p)
            setup.restype = c.c_void_p
        self.lib.lc3_encode.argtypes = (c.c_void_p, c.c_int, c.c_void_p, c.c_int, c.c_int, c.c_void_p)
        self.lib.lc3_decode.argtypes = (c.c_void_p, c.c_char_p, c.c_int, c.c_int, c.c_void_p, c.c_int)

    def state(self, mode):
        size = getattr(self.lib, f"lc3_{mode}_size")(FRAME_US, RATE)
        memory = c.create_string_buffer(size)
        handle = getattr(self.lib, f"lc3_setup_{mode}")(FRAME_US, RATE, 0, memory)
        require(handle, f"Could not initialize LC3 {mode}")
        return handle, memory

    def encode(self, state, pcm):
        samples = (c.c_int16 * SAMPLES)(*pcm)
        output = c.create_string_buffer(FRAME_BYTES)
        require(self.lib.lc3_encode(state[0], 0, samples, 1, FRAME_BYTES, output) == 0, "LC3 encode failed")
        return output.raw

    def decode(self, state, frame):
        output = (c.c_int16 * SAMPLES)()
        require(self.lib.lc3_decode(state[0], frame, len(frame), 0, output, 1) == 0, "LC3 decode failed")
        return list(output)


def right_relay_packet(sequence, tick, right_channels):
    frame_count = len(right_channels[0])
    header = PEER.pack(0xA5, sequence, tick, frame_count, FRAME_BYTES, 0)
    return header + b"".join(right_channels[0] + right_channels[1])


def left_notifications(sequence, tick, left_channels, right_packet=None):
    count = len(left_channels[0])
    right_present = right_packet is not None
    offset = 0
    if right_present:
        marker, _, right_tick, right_count, width, _ = PEER.unpack_from(right_packet)
        require(marker == 0xA5 and (right_count, width) == (count, FRAME_BYTES)
                and len(right_packet) == PEER.size + 2 * count * width, "Invalid right peer chunk")
        offset = max(-127, min(127, right_tick - tick))
        encoded = right_packet[PEER.size:]
    else:
        encoded = bytes(2 * count * FRAME_BYTES)
    for i, (left0, left1) in enumerate(zip(*left_channels)):
        start = i * FRAME_BYTES
        right0 = encoded[start:start + FRAME_BYTES]
        start += count * FRAME_BYTES
        right1 = encoded[start:start + FRAME_BYTES]
        block = struct.pack("<BBbB", 1, FRAME_BYTES, offset, right_present) + left0 + left1 + right0 + right1
        yield SM.pack(b"SM", 1, 0x46, (sequence + i) & 0xffff, tick + i * 10,
                      4, 160, 0, 0, 0x7fff, offset, len(block)) + block


def recovered_tone(pcm):
    def energy(frequency):
        radians = 2 * math.pi * frequency / RATE
        real = sum(sample * math.cos(radians * i) for i, sample in enumerate(pcm))
        imaginary = sum(sample * math.sin(radians * i) for i, sample in enumerate(pcm))
        return real * real + imaginary * imaginary

    return max(TONES, key=energy)


def check_relay():
    codec = Codec()
    encoders = [codec.state("encoder") for _ in TONES]
    decoders = [codec.state("decoder") for _ in TONES]
    received = [[] for _ in TONES]
    sequence = 0
    for chunk in range(5):
        tick = 1000 + chunk * 50
        encoded = [[codec.encode(state, signal(freq, (sequence + i) * SAMPLES))
                    for i in range(5)] for state, freq in zip(encoders, TONES)]
        peer = right_relay_packet(chunk, tick + 2, encoded[2:])
        for packet in left_notifications(sequence, tick, encoded[:2], peer):
            header = SM.unpack_from(packet)
            require(header == (b"SM", 1, 0x46, sequence, 1000 + sequence * 10, 4,
                               160, 0, 0, 0x7fff, 2, 164), "Unexpected phone-notification metadata")
            require(len(packet) == 185 and packet[SM.size:SM.size + 4] == bytes((1, 40, 2, 1)),
                    "Wrong relay marker, payload size or channel presence")
            for channel, state in enumerate(decoders):
                start = SM.size + 4 + channel * FRAME_BYTES
                received[channel].extend(codec.decode(state, packet[start:start + FRAME_BYTES]))
            sequence += 1
    recovered = [recovered_tone(pcm) for pcm in received]
    require(tuple(recovered) == TONES, "The phone did not recover all four channels in order")
    stereo = [[(a + b) // 2 for a, b in zip(*received[i:i + 2])] for i in (0, 2)]
    require(stereo[0] != stereo[1] and all(map(any, stereo)), "Stereo downmix lost a side")
    missing = list(left_notifications(sequence, 1250, encoded[:2]))
    require(len(missing) == 5 and all(packet[SM.size + 3] == 0 and packet[-80:] == bytes(80)
                                      for packet in missing), "Missing right audio reused stale data")
    return {"phone_link": "left, modeled", "right_to_left_record": "0x010c", "notifications": sequence,
            "notification_bytes": 185, "required_att_mtu": 188, "recovered_channel_tones_hz": recovered,
            "stereo_samples_per_side": len(stereo[0]), "missing_right_flagged": len(missing)}


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="faceclaw-stereo-mic-") as scratch:
        print(json.dumps({"scope": "host fixture with modeled transport", "raw_pcm": check_raw(Path(scratch)),
                          "four_channel_relay": check_relay()}, indent=2))
