#!/usr/bin/env python3
"""Run pinned Rev 45 audio functions in a CPU-only Renode fixture."""
import argparse
import ctypes
import ctypes.util
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile

REV45_SHA256 = "a71f5d3c3012c59db429645df4f91dcf4d0d28d0818ccb5b479ff6adfcc9246c"
FRAMES = 800
SAMPLE_RATE = 16000
TONE_HZ = 550
STACK_TOP = 0x2001f000
STACK_WINDOW = 8192
STACK_CANARY = 0xa5
PLATFORM = '''cpu: CPU.CortexM @ sysbus
    cpuType: "cortex-m55"
    nvic: nvic
nvic: IRQControllers.NVIC @ sysbus 0xe000e000
    IRQ -> cpu@0
flash: Memory.MappedMemory @ sysbus 0x00400000
    size: 0x00400000
ram: Memory.MappedMemory @ sysbus 0x20000000
    size: 0x00380000
itcm: Memory.MappedMemory @ sysbus 0
    size: 0x00040000
'''


def decode_tone(packet):
    library = ctypes.util.find_library("lc3")
    if not library:
        raise SystemExit("Host liblc3 is required")
    lc3 = ctypes.CDLL(library)
    lc3.lc3_decoder_size.argtypes = (ctypes.c_int, ctypes.c_int)
    lc3.lc3_decoder_size.restype = ctypes.c_uint
    lc3.lc3_setup_decoder.argtypes = (ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_void_p)
    lc3.lc3_setup_decoder.restype = ctypes.c_void_p
    lc3.lc3_decode.argtypes = (ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int,
                              ctypes.c_int, ctypes.c_void_p, ctypes.c_int)
    lc3.lc3_decode.restype = ctypes.c_int
    state = ctypes.create_string_buffer(lc3.lc3_decoder_size(10000, SAMPLE_RATE))
    decoder = lc3.lc3_setup_decoder(10000, SAMPLE_RATE, 0, state)
    if not decoder:
        raise ValueError("LC3 decoder initialization failed")
    samples = []
    for offset in range(0, 200, 40):
        frame = (ctypes.c_int16 * 160)()
        if lc3.lc3_decode(decoder, packet[offset:offset + 40], 40, 0, frame, 1):
            raise ValueError("Stock firmware emitted an invalid LC3 frame")
        samples.extend(frame)
    angle_step = 2 * math.pi * TONE_HZ / SAMPLE_RATE
    real = sum(sample * math.cos(index * angle_step) for index, sample in enumerate(samples))
    imaginary = sum(sample * math.sin(index * angle_step) for index, sample in enumerate(samples))
    energy = sum(sample * sample for sample in samples)
    fraction = 2 * (real * real + imaginary * imaginary) / (len(samples) * energy) if energy else 0
    return max(map(abs, samples)), len(samples), fraction


def run_renode(renode, folder, script):
    (folder / "audio.resc").write_text(script)
    log = subprocess.run(
        [renode, "--disable-gui", "--console", "-p", "-e", f"include @{folder}/audio.resc"],
        env={**os.environ, "XDG_CONFIG_HOME": str(folder.parent / "config")},
        stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=15,
    )
    if log.returncode or "\n0x7ff000" not in log.stdout or "non existing peripheral" in log.stdout:
        raise ValueError(f"Renode did not complete the audio routine\n{log.stdout}")
    return log.stdout


def check_peer_record(renode, folder, payload):
    (folder / "peer.bin").write_bytes(payload)
    script = f'''mach create
machine LoadPlatformDescription @{folder.parent}/cpu.repl
sysbus LoadBinary @{folder.parent}/rev45.bin 0x438000
sysbus LoadBinary @{folder}/peer.bin 0x20010000
sysbus WriteDoubleWord 0x7ff000 0xe7fee7fe
cpu AddHook 0x55959c "from Antmicro.Renode.Peripherals.CPU import RegisterValue; a=cpu.GetRegisterUlong(0); b=cpu.Bus; print 'QUEUE %d %d %d' % (b.ReadDoubleWord(a),b.ReadDoubleWord(a+4),b.ReadDoubleWord(a+8)); cpu.PC=RegisterValue.Create(0x7ff000,32)"
cpu SetRegisterUlong 0 0x10c
cpu SetRegisterUlong 1 0x20010000
cpu SetRegisterUlong 2 {len(payload)}
cpu SetRegisterUlong 13 0x2001f000
cpu SetRegisterUlong 14 0x7ff001
cpu PC 0x56e6ea
emulation RunFor "0.005"
cpu PC
quit
'''
    log = run_renode(renode, folder, script)
    if f"QUEUE 8 1 {payload[0]}" not in log:
        raise ValueError("Peer record did not queue the single control byte")
    return {"input_bytes": len(payload), "queued_type": 8, "queued_bytes": 1, "queued_value": payload[0]}


def run_case(renode, folder, pcm, raw=False):
    (folder / "input.bin").write_bytes(pcm)
    (folder / "stack-init.bin").write_bytes(bytes([STACK_CANARY]) * STACK_WINDOW)
    stack_start = STACK_TOP - STACK_WINDOW
    # Return from IAR data initialization to a monitor hook. The subsequent call
    # keeps the stock DSP and encoder, with the RTOS clock and BLE facade stubbed.
    return_pc = "cpu.PC=RegisterValue.Create(0x7ff000,32)"
    import_register = "from Antmicro.Renode.Peripherals.CPU import RegisterValue"
    enter_dispatch = (
        "cpu.SetRegisterUlong(0,0); cpu.SetRegisterUlong(1,0x20010000); "
        "cpu.SetRegisterUlong(2,3200); cpu.SetRegisterUlong(14,0x7ff001); "
        "cpu.PC=RegisterValue.Create(0x599780,32)"
    )
    setup = (f"{import_register}; from System.IO import File; bus=cpu.Bus; "
             f"bus.WriteBytes(File.ReadAllBytes({str(folder / 'input.bin')!r}),0x20010000,True); "
             f"bus.WriteBytes(File.ReadAllBytes({str(folder / 'stack-init.bin')!r}),{stack_start},True); "
             f"cpu.SetRegisterUlong(13,{STACK_TOP}); ")
    save_stack = (f"File.WriteAllBytes({str(folder / 'stack-end.bin')!r},"
                  f"cpu.Bus.ReadBytes({stack_start},{STACK_WINDOW},True)); ")
    if raw:
        # Register callback for the codec's slot, then enter the same dispatcher.
        setup += ("cpu.SetRegisterUlong(0,42); cpu.SetRegisterUlong(1,0); "
                  "cpu.SetRegisterUlong(2,0x7ff009); cpu.SetRegisterUlong(14,0x7ff00d); "
                  "cpu.PC=RegisterValue.Create(0x599500,32)")
    else:
        # Skip the optional every-40th-packet diagnostics, which need the radio.
        setup += ("bus.WriteByte(0x200784c5,1); "
                  "print 'CONFIG %d %d %d %d' % tuple(bus.ReadDoubleWord(a) "
                  "for a in (0x20101a4c,0x20101a50,0x20101a54,0x20101a5c)); "
                  + enter_dispatch)
    script = f'''mach create
machine LoadPlatformDescription @{folder.parent}/cpu.repl
sysbus LoadBinary @{folder.parent}/rev45.bin 0x438000
sysbus WriteDoubleWord 0xe000ed88 0x00f00000
sysbus WriteDoubleWord 0x7ff000 0xe7fee7fe
cpu AddHook 0x7ff004 "{setup}"
cpu AddHook 0x442880 "{import_register}; cpu.SetRegisterUlong(0,0); cpu.PC=RegisterValue.Create(cpu.GetRegisterUlong(14) & ~1,32)"
cpu AddHook 0x59982c "from System.IO import File; File.WriteAllBytes({str(folder / 'mix.bin')!r},cpu.Bus.ReadBytes(cpu.GetRegisterUlong(0),1600,True)); print 'ENCODER_INPUT %d' % cpu.GetRegisterUlong(1)"
cpu AddHook 0x47f17c "{import_register}; from System.IO import File; File.WriteAllBytes({str(folder / 'packet.bin')!r},cpu.Bus.ReadBytes(cpu.GetRegisterUlong(0),205,True)); {save_stack}print 'NOTIFY %d' % cpu.GetRegisterUlong(1); {return_pc}"
cpu AddHook 0x7ff008 "{import_register}; from System.IO import File; File.WriteAllBytes({str(folder / 'raw.bin')!r},cpu.Bus.ReadBytes(cpu.GetRegisterUlong(1),3200,True)); {save_stack}print 'RAW %d %d' % (cpu.GetRegisterUlong(0),cpu.GetRegisterUlong(2)); {return_pc}"
cpu AddHook 0x7ff00c "{import_register}; print 'REGISTER %d' % cpu.GetRegisterUlong(0); {enter_dispatch}"
cpu SetRegisterUlong 13 0x2007fb00
cpu SetRegisterUlong 14 0x7ff005
cpu PC 0x601ac0
emulation RunFor "0.300"
cpu PC
quit
'''
    log = run_renode(renode, folder, script)
    stack = (folder / "stack-end.bin").read_bytes()
    first_touched = next((i for i, byte in enumerate(stack) if byte != STACK_CANARY), STACK_WINDOW)
    if len(stack) != STACK_WINDOW or first_touched in (0, STACK_WINDOW):
        raise ValueError("Rev 45 stack watermark was empty or reached the end of its scan window")
    stack_touched = STACK_WINDOW - first_touched
    if raw:
        if ("REGISTER 0" not in log or "RAW 0 3200" not in log
                or (folder / "raw.bin").read_bytes() != pcm or (folder / "mix.bin").exists()):
            raise ValueError("Registered PCM callback did not preserve the codec stereo buffer")
        return {"codec_slot": 0, "interleaved_s16_frames": FRAMES, "byte_exact": True, "encoder_called": False,
                "stack_touched_lower_bound_bytes": stack_touched}
    if not all(marker in log for marker in ("CONFIG 10000 16000 1 32000", "ENCODER_INPUT 1600", "NOTIFY 205")):
        raise ValueError(f"Rev 45 did not produce the expected mono LC3 packet\n{log}")
    mono = (folder / "mix.bin").read_bytes()
    expected = b"".join(struct.pack("<h", int(a / 2) + int(b / 2)) for a, b in struct.iter_unpack("<hh", pcm))
    if mono != expected:
        raise ValueError("Stock mono samples did not match truncating each signed channel before adding")
    packet = (folder / "packet.bin").read_bytes()
    ssr, angle, counter = struct.unpack_from("<hhB", packet, 200)
    peak, count, fraction = decode_tone(packet)
    if count != FRAMES or counter != 1 or peak < 1000 or fraction < 0.7:
        raise ValueError("Stock notification did not decode to the expected non-silent group")
    return dict(mono_samples_matching=FRAMES, lc3_bytes=200, notification_bytes=len(packet),
                lc3_payload_sha256=hashlib.sha256(packet[:200]).hexdigest(),
                decoded_samples=count, decoded_peak=peak, tone_energy_fraction=round(fraction, 6),
                ssr=ssr, angle_degrees=angle, stack_touched_lower_bound_bytes=stack_touched)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--renode", required=True, type=Path)
    parser.add_argument("--rev45", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path, help="new sanitized JSON result")
    args = parser.parse_args()
    data = args.rev45.read_bytes()
    if hashlib.sha256(data).hexdigest() != REV45_SHA256:
        raise SystemExit("Expected the pinned application-only Rev 45 image from Trial 160")
    # Check the image really dispatches peer record 0x010c to this entry.
    if struct.unpack_from("<II", data, 0x6c6268 - 0x438000) != (0x010c, 0x56e6eb):
        raise SystemExit("Rev 45 audio peer dispatch table differs")
    wave = [round(12000 * math.sin(2 * math.pi * i * TONE_HZ / SAMPLE_RATE)) for i in range(-2, FRAMES)]
    leading, lagging = wave[2:], wave[:-2]
    quiet = [0] * FRAMES
    cases = {"channel_0_only": (leading, quiet), "channel_1_only": (quiet, leading),
             "channel_0_leads": (leading, lagging), "channel_1_leads": (lagging, leading)}
    dual = b"".join(struct.pack("<hh", a, b) for a, b in zip(leading, lagging))
    with tempfile.TemporaryDirectory(prefix="rev45-mic-") as scratch:
        root = Path(scratch)
        (root / "config").mkdir()
        (root / "cpu.repl").write_text(PLATFORM)
        (root / "rev45.bin").write_bytes(data)
        results = {}
        for name, (left, right) in cases.items():
            folder = root / name
            folder.mkdir()
            pcm = b"".join(struct.pack("<hh", a, b) for a, b in zip(left, right))
            results[name] = run_case(args.renode.resolve(), folder, pcm)
        folder = root / "raw_callback"
        folder.mkdir()
        raw = run_case(args.renode.resolve(), folder, dual, raw=True)
        peer = []
        tail = bytes(range(256)) * 6
        for index, payload in enumerate((b"\x01", b"\x01" + tail, b"\x02" + tail)):
            folder = root / f"peer-{index}"
            folder.mkdir()
            peer.append(check_peer_record(args.renode.resolve(), folder, payload))
    first, second = (results[name]["angle_degrees"] for name in ("channel_0_leads", "channel_1_leads"))
    if first * second >= 0:
        raise SystemExit("Swapping the leading channel did not reverse direction")
    for a, b in (("channel_0_only", "channel_1_only"), ("channel_0_leads", "channel_1_leads")):
        if results[a]["lc3_payload_sha256"] != results[b]["lc3_payload_sha256"]:
            raise SystemExit("Swapping channels changed the mono LC3 payload")
    with args.output.open("x") as out:
        json.dump(dict(scope="Rev 45 CPU-only Renode emulation with injected PCM",
                       rev45_sha256=REV45_SHA256, sample_rate_hz=SAMPLE_RATE,
                       codec_frame_us=10000, codec_target_bitrate_bps=32000,
                       channels_in=2, channels_out=1, tone_hz=TONE_HZ, injected_delay_samples=2,
                       emulated_stack_scan_window_bytes=STACK_WINDOW,
                       stock_codec_dispatch=results, registered_raw_callback=raw,
                       stock_peer_record_010c=peer), out, indent=2)
        out.write("\n")


if __name__ == "__main__":
    main()
