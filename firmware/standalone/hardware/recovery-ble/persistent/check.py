"""Power-cut qualification for the persistent OTA layout, using Renode and a ROM writer model."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from client import command, package

fixture = runpy.run_path(str(HERE.parents[1] / "stereo/board-adc-check.py"))
RETURN = fixture["RETURN"]
SLOT = 0x448000
STRIDE = 0x11000
IMAGE = 0x1000
SPAN = STRIDE * 2
ITCM = 0x1000
ROM = 0x0200ff20
MAIL = 0x20010000
INPUT = 0x20011000
HANDOFF = 0x20078000


def symbols(elf):
    return {name: int(address, 16) for address, name in re.findall(
        r"^([0-9a-f]+) \w (\w+)$", subprocess.check_output(["llvm-nm", "-n", elf], text=True), re.M)}


def payload(elf):
    return elf.with_suffix(".bin").read_bytes()


def run(renode, work, name, script):
    resc = work / f"{name}.resc"
    resc.write_text(script)
    process = subprocess.run([renode, "--disable-gui", "--console", "-p", "-e", f"include @{resc}"],
                             env={**os.environ, "XDG_CONFIG_HOME": str(work / "config")},
                             stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             text=True, timeout=45)
    log = process.stdout
    if process.returncode or "Traceback" in log or "Could not tokenize" in log or "There was an error" in log:
        raise RuntimeError(f"{name}: {log[-5000:]}")
    return log


def seed(image, generation):
    slot = bytearray(STRIDE)
    struct.pack_into("<4I", slot, 0, 0x474d494f, generation, len(image), ~len(image) & 0xffffffff)
    slot[16:48] = hashlib.sha256(image).digest()
    for offset, magic in ((48, 0x59444152), (64, 0x44495254), (80, 0x464e4f43)):
        struct.pack_into("<4I", slot, offset, magic, generation, ~magic & 0xffffffff, ~generation & 0xffffffff)
    slot[IMAGE:IMAGE + len(image)] = image
    return slot


def rom_hook(work, mode, limit=0):
    """Model one Apollo ROM write, optionally tearing the final program unit."""
    model = (
        "from System.IO import File; bus=cpu.Bus; "
        "key=cpu.GetRegisterUlong(0); operation=cpu.GetRegisterUlong(1); "
        "src=cpu.GetRegisterUlong(2); address=0x400000+4*cpu.GetRegisterUlong(3); "
        "length=4*bus.ReadDoubleWord(cpu.GetRegisterUlong(13)); "
        f"assert key==0x12344321 and operation==1 and {SLOT}<=address and address+length<={SLOT+SPAN}; "
        "assert 0<length<=256 and length%16==0 and address%16==0; "
        "write=bus.ReadBytes(src,length,True); "
        "print 'PROGRAM %x %d' % (address,length); "
    )
    if mode == "snapshots":
        # Save candidate slot contents with exactly half the current ROM write applied.
        # The new machine boots from these bytes as an independent cold-power event.
        model += (
            "[bus.WriteByte(address+i,write[i]) for i in range(length//2)]; "
            f"File.WriteAllBytes({str(work / 'cut')!r}+'-%x.bin'%address,bus.ReadBytes({SLOT},{SPAN},True)); "
            "[bus.WriteByte(address+i,write[i]) for i in range(length//2,length)]; "
        )
    else:
        model += f"[bus.WriteByte(address+i,write[i]) for i in range({'length' if mode == 'normal' else f'min({limit},length)'})]; "
        if mode == "cut":
            model += f"File.WriteAllBytes({str(work / 'interrupted.bin')!r},bus.ReadBytes({SLOT},{SPAN},True)); cpu.IsHalted=True; "
    model += f"cpu.SetRegisterUlong(0,0); {RETURN}"
    return f'cpu AddHook {ROM:#x} "{model}"'


def base_script(work, supervisor, storage, provisioned=True):
    return f'''mach create
machine LoadPlatformDescription @{work / 'board.repl'}
sysbus LoadBinary @{storage} {SLOT:#x}
sysbus LoadBinary @{supervisor} 0x438000
{'sysbus WriteDoubleWord 0x438800 0' if not provisioned else ''}
sysbus WriteDoubleWord 0x40021018 0x80
'''


def perform_ble_install(renode, work, recovery, supervisor, storage, bundle, provisioned=True, commit=True):
    syms = symbols(recovery)
    frames = [bytes([4, 0x3e, 19, 1, 0, 0x40, 0, 1] + [0] * 14)]
    expected = []

    def request(att, reply):
        data = struct.pack("<HH", len(att), 4) + att
        for i in range(0, len(data), 48):
            fragment = data[i:i+48]
            frames.append(b"\x02" + struct.pack("<HH", 0x40 | (0x1000 if i else 0x2000), len(fragment)) + fragment)
        expected.append(reply)

    def write(data, accepted=True):
        request(b"\x12\x42\x00" + data, b"\x13" if accepted else b"\x01\x12\x42\x00\x80")

    write(command(1, len(bundle)))
    for offset in range(0, len(bundle), 120):
        write(command(2, offset, bundle[offset:offset + 120]))
    write(command(5), False)
    write(command(3))
    request(b"\x0a\x42\x00", b"\x0b" + struct.pack("<BBI", 1, 2, len(bundle)))
    if commit:
        write(command(5), provisioned)
        request(b"\x0a\x42\x00", bytes([0x0b, 1, 5 if provisioned else 3, 0, 0, 0, 0]))
    (work / "events.bin").write_bytes(b"".join(bytes([len(f)]) + f.ljust(63, b"\0") for f in frames))

    script = base_script(work, supervisor, storage, provisioned) + f'''sysbus LoadBinary @{recovery.with_suffix('.bin')} {ITCM:#x}
sysbus LoadBinary @{work / 'events.bin'} {INPUT:#x}
sysbus WriteDoubleWord 0x40021008 0x80
sysbus WriteDoubleWord 0x40010410 0x200000
sysbus WriteDoubleWord {MAIL:#x} 0xffff
{rom_hook(work, 'snapshots')}
cpu AddHook {syms['transport_send']:#x} "bus=cpu.Bus; a=cpu.GetRegisterUlong(0); n=cpu.GetRegisterUlong(1); data=tuple(bus.ReadBytes(a,n,True)); print 'TX %s' % (','.join(str(x) for x in data)); bus.WriteDoubleWord({MAIL},(data[1] | data[2]<<8) if data[0]==1 else 0); cpu.SetRegisterUlong(0,1); {RETURN}"
cpu AddHook {syms['read_packet']:#x} "from System.IO import File; bus=cpu.Bus; cmd=bus.ReadDoubleWord({MAIL}); idx=bus.ReadDoubleWord({MAIL+4}); address={INPUT}+idx*64; event=([4,255,1,1] if cmd==0xffff else [4,14,4,1,cmd&255,cmd>>8,0] if cmd else list(bus.ReadBytes(address+1,bus.ReadByte(address),True))); bus.WriteDoubleWord({MAIL},0); bus.WriteDoubleWord({MAIL+4},idx+1 if not cmd else idx); a=cpu.GetRegisterUlong(0); [(bus.WriteByte(a+i,v)) for i,v in enumerate(event)]; cpu.SetRegisterUlong(0,len(event)); File.WriteAllBytes('{work / 'after-install.bin'}',bus.ReadBytes({SLOT},{SPAN},True)) if idx=={len(frames)} else None; cpu.IsHalted=(idx=={len(frames)}); {RETURN}"
cpu PC {syms['reset_handler']:#x}
emulation RunFor "4.0"
quit
'''
    log = run(renode, work, "install", script)
    replies = [bytes(map(int, fields.split(","))) for fields in re.findall(r"TX ([0-9,]+)", log)]
    if [p[9:] for p in replies if p[0] == 2] != expected or not (work / "after-install.bin").exists():
        raise RuntimeError(f"BLE install failed:\n{log[-3500:]}")
    writes = [(int(addr, 16), int(size)) for addr, size in re.findall(r"PROGRAM ([0-9a-f]+) (\d+)", log)]
    return writes


def boot(renode, work, name, supervisor, storage, old, new, expect, cut=None):
    result_path, report_path = work / "boot-slots.bin", work / "handoff.bin"
    image_path = work / "boot-image.bin"
    result_path.unlink(missing_ok=True)
    if cut is not None:
        (work / "interrupted.bin").unlink(missing_ok=True)
    entries = sorted({struct.unpack_from("<I", image, 4)[0] & ~1 for image in (old, new)})
    expected = old if expect == "old" else new
    entry_hooks = "\n".join(
        f'cpu AddHook {pc:#x} "from System.IO import File; bus=cpu.Bus; '
        f"File.WriteAllBytes('{result_path}',bus.ReadBytes({SLOT},{SPAN},True)); "
        f"File.WriteAllBytes('{report_path}',bus.ReadBytes({HANDOFF},12,True)); "
        f"File.WriteAllBytes('{image_path}',bus.ReadBytes({ITCM},{len(expected)},True)); "
        f'cpu.IsHalted=True"'
        for pc in entries)
    reset, = struct.unpack_from("<I", supervisor.read_bytes(), 4)
    script = base_script(work, supervisor, storage) + f"""{rom_hook(work, 'normal' if cut is None else 'cut', cut or 0)}
{entry_hooks}
cpu PC {reset & ~1:#x}
emulation RunFor "0.25"
quit
"""
    run(renode, work, name, script)
    if cut is not None:
        if result_path.exists() or not (work / "interrupted.bin").exists():
            raise RuntimeError(f"{name}: did not cut power before application entry")
        return (work / "interrupted.bin").read_bytes()
    if not result_path.exists() or image_path.read_bytes() != expected:
        raise RuntimeError(f"{name}: supervisor did not hand off to {expect}")
    return result_path.read_bytes()


def confirm(renode, work, supervisor, storage, managed, cut=None):
    syms = symbols(managed)
    result = work / "confirmed.bin"
    result.unlink(missing_ok=True)
    (work / "interrupted.bin").unlink(missing_ok=True)
    script = base_script(work, supervisor, storage) + f"""sysbus LoadBinary @{managed.with_suffix('.bin')} {ITCM:#x}
sysbus LoadBinary @{work / 'handoff.bin'} {HANDOFF:#x}
sysbus WriteDoubleWord 0x400 0xe7fee7fe
{rom_hook(work, 'normal' if cut is None else 'cut', cut or 0)}
cpu AddHook 0x400 "from System.IO import File; assert cpu.GetRegisterUlong(0)==1; File.WriteAllBytes('{result}',cpu.Bus.ReadBytes({SLOT},{SPAN},True)); cpu.IsHalted=True"
cpu SetRegisterUlong 13 0x2007cc00
cpu SetRegisterUlong 14 0x401
cpu PC {syms['ota_confirm_running']:#x}
emulation RunFor "0.25"
quit
"""
    run(renode, work, "confirm", script)
    if cut is not None:
        return (work / "interrupted.bin").read_bytes()
    return result.read_bytes()


def check(renode, recovery, supervisor, previous, managed, key):
    old, new = previous.read_bytes(), payload(managed)
    assert old != new and len(new) <= 65536
    with tempfile.TemporaryDirectory(prefix="openfclw-ota-") as scratch:
        work = Path(scratch)
        for name, elf in (("recovery", recovery), ("managed", managed)):
            (work / f"{name}.elf").write_bytes(elf.read_bytes())
            (work / f"{name}.bin").write_bytes(payload(elf))
        (work / "supervisor.bin").write_bytes(supervisor.read_bytes())
        recovery, managed, supervisor = (work / "recovery.elf", work / "managed.elf", work / "supervisor.bin")
        board = fixture["PLATFORM"].replace("SAMPLE_WORD", "0")
        (work / "board.repl").write_text(board + '''
rom: Memory.MappedMemory @ sysbus 0x02000000
    size: 0x10000
mramctrl: Memory.MappedMemory @ sysbus 0x40014000
    size: 0x1000
''')
        seed_path = work / "seed.bin"
        original = seed(old, 2) + seed(old, 1)
        seed_path.write_bytes(original)
        bundle = package(new, key)
        assert not perform_ble_install(renode, work, recovery, supervisor, seed_path, bundle, False)
        assert (work / "after-install.bin").read_bytes() == original
        assert not perform_ble_install(renode, work, recovery, supervisor, seed_path, bundle, commit=False)
        assert (work / "after-install.bin").read_bytes() == original
        writes = perform_ble_install(renode, work, recovery, supervisor, seed_path, bundle)
        completed = work / "after-install.bin"
        assert completed.read_bytes()[:STRIDE] == original[:STRIDE]
        assert writes[-1] == (SLOT + STRIDE + 48, 16)
        data_writes = [address for address, _ in writes if address >= SLOT + STRIDE + IMAGE]
        # Check the three marker clears, representative body writes, metadata/digest and final publication.
        cuts = sorted({address for address, _ in writes if address < SLOT + STRIDE + IMAGE} |
                      {data_writes[0], data_writes[len(data_writes)//2], data_writes[-1]})
        for address in cuts:
            boot(renode, work, f"power-cut-{address:x}", supervisor, work / f"cut-{address:x}.bin",
                 old, new, "old")
        point = work / "point.bin"
        for prefix, expected in ((0, "new"), (8, "old"), (16, "old")):
            point.write_bytes(boot(renode, work, f"cut-tried-{prefix}", supervisor, completed,
                                   old, new, "new", prefix))
            boot(renode, work, f"after-tried-{prefix}", supervisor, point, old, new, expected)
        trial = boot(renode, work, "first-trial", supervisor, completed, old, new, "new")
        trial_path = work / "trial.bin"
        trial_path.write_bytes(trial)
        boot(renode, work, "unconfirmed-reboot", supervisor, trial_path, old, new, "old")
        # Recreate the trial handoff in SRAM for each confirmation experiment.
        for prefix, expected in ((8, "old"), (16, "new"), (None, "new")):
            boot(renode, work, "handoff-for-confirm", supervisor, completed, old, new, "new")
            point.write_bytes(confirm(renode, work, supervisor, trial_path, managed, prefix))
            boot(renode, work, f"after-confirm-{prefix}", supervisor, point, old, new, expected)
        confirmed = point.read_bytes()
        damaged = bytearray(completed.read_bytes())
        damaged[STRIDE + IMAGE + 12] ^= 1
        point.write_bytes(damaged)
        boot(renode, work, "corrupt-candidate", supervisor, point, old, new, "old")
        point.write_bytes(confirmed)
        second = perform_ble_install(renode, work, recovery, supervisor, point, package(old, key))
        assert second[-1] == (SLOT + 48, 16)
        assert completed.read_bytes()[STRIDE:] == confirmed[STRIDE:]
        point.write_bytes(boot(renode, work, "trial-into-slot-a", supervisor, completed, old, new, "old"))
        boot(renode, work, "rollback-to-slot-b", supervisor, point, old, new, "new")
    return {
        "scope": "Renode Cortex-M55, HCI events and Apollo MRAM ROM programming modeled",
        "image_bytes": len(new), "program_calls": len(writes),
        "unprovisioned_install_wrote_nothing": True, "verification_without_install_wrote_nothing": True, "confirmed_slot_unchanged_during_install": True,
        "selected_partial_install_snapshots": len(cuts),
        "application_entry_after_verified_install": "new",
        "next_boot_without_confirmation": "old",
        "power_cut_during_trial_marker": {"0_bytes": "candidate eligible", "8_bytes": "old", "16_bytes": "old"},
        "power_cut_during_confirmation": {"8_bytes": "old", "16_bytes": "new"},
        "successful_confirmation_followed_by_reboot": "new",
        "damaged_candidate": "old", "subsequent_install_and_rollback_used_opposite_slots": True,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("renode", "recovery", "supervisor", "previous", "managed", "key"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(check(*(value.resolve() for value in vars(args).values())), indent=2))


if __name__ == "__main__":
    main()
