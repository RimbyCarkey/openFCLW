"""Run real Cortex-M55 recovery code against emulated controller and ATT traffic."""
import argparse
import json
import os
from pathlib import Path
import re
import runpy
import struct
import subprocess
import tempfile

from client import package, command

HERE = Path(__file__).resolve().parent
board_fixture = runpy.run_path(str(HERE.parent / "stereo/board-adc-check.py"))
MAILBOX = 0x20010000
DATA = 0x20011000
HANDLE = 0x0040


def check(renode, directory, image, key):
    elf = directory / "faceclaw.elf"
    listing = subprocess.check_output(["llvm-nm", "-n", elf], text=True)
    symbols = {name: int(address, 16) for address, name in
               re.findall(r"^([0-9a-f]+) \w (\w+)$", listing, re.M)}
    steps, replies = [], []
    def event(frame):
        steps.append(bytes(frame))

    def att(request, expected):
        pdu = struct.pack("<HH", len(request), 4) + request
        # Exercise HCI fragmentation and ATT reassembly on the same link.
        for i in range(0, len(pdu), 48):
            fragment = pdu[i:i + 48]
            event(b"\x02" + struct.pack("<HH", HANDLE | (0x1000 if i else 0x2000), len(fragment)) + fragment)
        replies.append(expected)

    def status(state, offset=0):
        att(b"\x0a\x42\x00", b"\x0b" + struct.pack("<BBI", 1, state, offset))

    def write(payload, accepted=True):
        att(b"\x12\x42\x00" + payload, b"\x13" if accepted else b"\x01\x12\x42\x00\x80")

    def connect():
        event([4, 0x3e, 19, 1, 0, HANDLE, 0, 1] + [0] * 14)

    def disconnect():
        event([4, 5, 4, 0, HANDLE, 0, 0x13])

    def transfer(bundle):
        write(command(1, len(bundle)))
        for offset in range(0, len(bundle), 120):
            write(command(2, offset, bundle[offset:offset + 120]))
        status(1, len(bundle))

    bundle = package(image, key)
    connect()
    att(b"\x02\x80\x00", b"\x03\x80\x00")
    status(0)
    write(command(1, len(bundle)))
    write(command(2, 0, bundle[:17]))
    write(command(2, 18, bundle[17:18]), False)
    write(command(3), False)
    status(1, 17)
    disconnect()
    connect()
    status(4)
    transfer(bundle)
    write(command(3))
    status(2)
    altered = bytearray(bundle)
    altered[12] ^= 1
    transfer(altered)
    write(command(3), False)
    status(3)
    transfer(package(image[:1024], key, "L"))
    write(command(3), False)
    status(3)
    write(command(1, len(bundle)))
    write(command(2, 0, bundle[:20]))
    # Fixture event 0 requests an advance of the guest's idle clock.
    event([0])
    status(4)

    with tempfile.TemporaryDirectory(prefix="openfclw-recovery-") as scratch:
        folder = Path(scratch)
        (folder / "board.repl").write_text(board_fixture["PLATFORM"].replace("SAMPLE_WORD", "0"))
        (folder / "firmware.bin").write_bytes(elf.with_name("faceclaw.bin").read_bytes())
        (folder / "steps.bin").write_bytes(b"".join(bytes([len(step)]) + step.ljust(63, b"\0") for step in steps))
        return_pc = board_fixture["RETURN"]
        report = symbols["physical_recovery_ble_report"]
        transport = symbols["transport_report"]
        finish = (f"from System.IO import File; File.WriteAllBytes({str(folder / 'mram.bin')!r},"
                  f"bus.ReadBytes(0x400000,0x400000,True)) if idx=={len(steps)} else None; "
                  f"print 'STAGED %d' % (sum(bus.ReadBytes({symbols['staging']}, {len(bundle)}, True)) "
                  f"if idx=={len(steps)} else -1); ")
        hooks = [
            f'cpu AddHook {symbols["transport_send"]:#x} "bus=cpu.Bus; a=cpu.GetRegisterUlong(0); n=cpu.GetRegisterUlong(1); '
            "data=tuple(bus.ReadBytes(a,n,True)); print 'TX %s' % (','.join(str(x) for x in data)); "
            f'bus.WriteDoubleWord({MAILBOX},(data[1] | data[2]<<8) if data[0]==1 else 0); '
            f'cpu.SetRegisterUlong(0,1); {return_pc}"',
            f'cpu AddHook {symbols["read_packet"]:#x} "bus=cpu.Bus; cmd=bus.ReadDoubleWord({MAILBOX}); '
            f'idx=bus.ReadDoubleWord({MAILBOX+4}); address={DATA}+idx*64; '
            "event=([4,255,1,1] if cmd==0xffff else [4,14,4,1,cmd&255,cmd>>8,0] if cmd else "
            "list(bus.ReadBytes(address+1,bus.ReadByte(address),True))); "
            f'bus.WriteDoubleWord({MAILBOX},0); bus.WriteDoubleWord({MAILBOX+4},idx+1 if not cmd else idx); '
            f'bus.WriteDoubleWord({symbols["lease_tick"]},12) if event==[0] else None; '
            'a=cpu.GetRegisterUlong(0); [(bus.WriteByte(a+i,v)) for i,v in enumerate(event)]; '
            f'cpu.SetRegisterUlong(0,len(event)); {finish}'
            f'cpu.IsHalted=(idx=={len(steps)}); {return_pc}"',
        ]
        reads = "\n".join(f"sysbus ReadDoubleWord {addr:#x}" for addr in
                          [report+4*i for i in range(6)] + [transport, transport+24])
        script = folder / "run.resc"
        script.write_text(f'''mach create
machine LoadPlatformDescription @{folder / "board.repl"}
sysbus LoadBinary @{folder / "firmware.bin"} 0x1000
sysbus LoadBinary @{folder / "steps.bin"} {DATA:#x}
sysbus WriteDoubleWord 0x438000 0x5a179b42
sysbus WriteDoubleWord 0x40021008 0x80
sysbus WriteDoubleWord 0x40010410 0x200000
sysbus WriteDoubleWord {MAILBOX:#x} 0xffff
{chr(10).join(hooks)}
cpu PC {symbols['reset_handler']:#x}
emulation RunFor "4.0"
{reads}
quit
''')
        result = subprocess.run([renode, "--disable-gui", "--console", "-p", "-e", f"include @{script}"],
                                env={**os.environ, "XDG_CONFIG_HOME": str(folder / "config")},
                                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, timeout=90)
        mram = (folder / "mram.bin").read_bytes() if (folder / "mram.bin").exists() else None
    log = result.stdout
    packets = [bytes(map(int, fields.split(","))) for fields in re.findall(r"TX ([0-9,]+)", log)]
    att_replies = [p[9:] for p in packets if p[0] == 2]
    actual = [int(word, 16) for word in re.findall(r"^0x([0-9a-f]+)\s*$", log, re.M | re.I)]
    expected_memory = bytearray(0x400000)
    struct.pack_into("<I", expected_memory, 0x38000, 0x5a179b42)
    if (result.returncode or att_replies != replies or actual != [4, 0, 1, 2, 2, len(image), 1, 0]
            or mram != expected_memory or "STAGED 0" not in log
            or not any(b"openFCLW R OTA" in packet for packet in packets)):
        raise RuntimeError(f"Recovery failed at {len(att_replies)}/{len(replies)} ATT replies, counters={actual}\n"
                           + log[-4500:])
    return {"scope": "Renode Cortex-M55, HCI ingress and controller replies modeled", "image_bytes": len(image),
            "att_replies": len(replies), "signed_images_verified": 1, "rejected_tampered_and_wrong_side": 2,
            "interrupted_disconnect_and_timeout": 2, "premature_commit_and_bad_offset_rejected": True,
            "ram_transfer_cleared": True, "full_mram_unchanged": True}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--renode", type=Path, required=True)
    parser.add_argument("--firmware", type=Path, required=True)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--key", type=Path, required=True)
    args = parser.parse_args()
    result = check(args.renode.resolve(), args.firmware.resolve(), args.image.read_bytes(), args.key)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
