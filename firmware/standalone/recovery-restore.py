#!/usr/bin/env python3
"""Verify vector or full-application recovery through Blackwall’s virtual UART."""
import argparse
import ast
import hashlib
import json
import os
from pathlib import Path
import runpy
import struct
import subprocess
import sys
import tempfile
import zlib

from recovery_support import run_renode
from smoke import BLACKWALL_COMMIT, RENODE_VERSION, output, output_env_version

HERE = Path(__file__).resolve().parent
HANDOFF = HERE / "recovery-handoff.py"
MAIN_BASE = 0x438000
BLOCK_BYTES = 256
PAIR_SERIAL = "FC19BLACKWALL1"
MAIN_RESTORE_LIMIT = 3700080  # Pinned Blackwall full-application MRAM range.
handoff = runpy.run_path(str(HANDOFF))

def replace_exact(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Unreviewed Blackwall model anchor: {old}")
    return text.replace(old, new)


def stream_peer(peer, bind_peer, plan, blocks, ack):
    program = bind_peer(peer, {**plan, "mode": "application"})
    program = replace_exact(program, "in ('checksum','recover16')", "in ('checksum','application')")
    program = replace_exact(
        program, " if peer_stage!='recovery':return",
        " if peer_stage!='recovery':return\n"
        " if RECOVERY_INDEX==len(RECOVERY_PLAN['packets'])-1 and stream_index<len(STREAM_BLOCKS):\n"
        "  advance_block(tx);return",
    )
    program = replace_exact(program, "def advance_peer():",
                            "STREAM_BLOCKS=" + blocks + "\nSTREAM_ACK=" + repr(ack) + "\n"
                            + (HERE / "recovery-application-peer.py").read_text() + "\ndef advance_peer():")
    program = replace_exact(program, "  n=len(peer_queue)", "  n=min(len(peer_queue), 32-int(uart.RxPending))")
    program = replace_exact(program, "Array[Byte](peer_queue),", "Array[Byte](peer_queue[:n]),")
    program = replace_exact(program, " advance_recovery(tx)\n",
                            " advance_recovery(tx)\n"
                            " if peer_stage=='recovery' and RECOVERY_CURSOR>=2048:\n"
                            "  uart.TxBytes.RemoveRange(0,RECOVERY_CURSOR)\n"
                            "  RECOVERY_CURSOR=0\n")
    program = replace_exact(program, "global peer_stage,peer_queue,queued_kind,sent_tick,challenge,peer_accepted,held_snapshot",
                            "global peer_stage,peer_queue,queued_kind,sent_tick,challenge,peer_accepted,held_snapshot,RECOVERY_CURSOR")
    return program


def step_peer(peer):
    # Small virtual intervals service the bounded UART FIFO without advancing a
    # stock watchdog by a wall-clock-dependent amount between host frames.
    loop = peer.index("start=int(m.ElapsedVirtualTime")
    return peer[:loop] + """start=int(m.ElapsedVirtualTime.TimeElapsed.Ticks)
def main_hit():
    return any(str(point.Label) == 'main-reset' and int(point.Hits) > 0 for point in observer.Points)

emulation = EmulationManager.Instance.CurrentEmulation
deadline = time.time() + RESTORE_TIMEOUT
while not cpu.IsHalted and not m.IsAborted and time.time() < deadline:
    emulation.RunFor(TimeInterval.FromMicroseconds(1000))
    if cpu.IsHalted or m.IsAborted or (not FRESH_BOOT and main_hit()):
        break
    advance_peer()
    if peer_stage == 'recovery-error' or (PEER_CASE != 'silent' and RECOVERY_COMPLETED):
        break
"""


def application_symbols(application, image, scratch):
    elf = application.with_suffix(".elf")
    check = scratch / "elf-image.bin"
    subprocess.run(["llvm-objcopy", "-O", "binary", elf, check], check=True)
    if check.read_bytes() != image:
        raise ValueError("Transport ELF does not match the supplied application")
    names = ("transport_run", "report", "board_identity")
    symbols = {fields[2]: int(fields[0], 16)
               for line in output("llvm-nm", str(elf)).splitlines()
               if len(fields := line.split()) == 3 and fields[2] in names}
    entry, report, identity = (symbols[name] for name in names)
    if not (MAIN_BASE <= entry < MAIN_BASE + len(image) and 0x20080000 <= report < 0x20082000
            and identity == 0x20082000):
        raise ValueError("Unexpected transport, boot report or board identity address")
    return entry, report


def restore(args, scratch, destination, env):
    root = args.blackwall.resolve()
    fixed = args.application.read_bytes()
    code = args.writer.read_bytes()
    boot = args.bootloader.read_bytes()
    specialize_board = handoff["specialize_board"]
    sys.path.insert(0, str(root / "tools"))
    from verify_b0_ton_profile import bind_b0_ton
    from verify_info1_trim_profile import bind_trim_profile
    from verify_uart2_receive import bind_uart2_receive
    from cpu_retention_staging_model import compose_boot_binding
    from dcache_address_models import bind_dccmvau
    from recovery_power_response import bind as bind_power
    from bounded_main_rom_model import bind as bind_rom
    from sram_payload_policy import bind as bind_sram
    from same_board_recovery_peer import request, reply, block, bind_peer

    model = root / 'models/stock24'
    image = fixed
    report_address = 0x20080000
    if args.application_scale:
        entry, report_address = application_symbols(args.application, image, scratch)
    if args.application_scale or args.faceclaw_revision:
        fixed += b"\xa5" * (-len(fixed) % 16)
    broken = bytes(16) + fixed[16:]
    payload_sha = hashlib.sha256(code).hexdigest()
    if payload_sha != 'f046754b6ecba4dd4e3c8e7aa568a713e0961e7f286e98a6f96f955882408732':
        raise ValueError('Expected the reviewed 264-byte recovery writer')
    target = 0x438000
    header = struct.pack('<HHIII',len(code),0,target,16,zlib.crc32(code))
    fragments = [code[i:i+16] for i in range(0,len(code),16)]
    packets = [request(1,header), *[request(2, bytes([len(frag)]) + frag) for frag in fragments], request(3)]
    plan = dict(mode='recover16', packets=packets,
                responses=[reply(0)]*(len(packets)-2)+[reply(3),reply(2,0,struct.pack('<I',0))],
                block_request=block(4,struct.pack('<H',16)),block_input=block(2,fixed[:16]),
                block_output=block(1,struct.pack('<I',16)),block_ack=block(3),
                expected_crc32=None,payload_sha256=payload_sha)
    peer_tree=ast.parse((root/'tools/run_same_board_uart2.py').read_text())
    peer=next(ast.literal_eval(item.value) for item in peer_tree.body if isinstance(item,ast.Assign) and any(isinstance(t,ast.Name) and t.id=='PEER' for t in item.targets))
    strict=bind_b0_ton(bind_trim_profile((model/'strict.cs').read_text()))
    strict=bind_uart2_receive(strict)
    strict=compose_boot_binding(strict)
    strict=bind_dccmvau(strict)
    strict=bind_sram(strict,(root/'tools/renode-sram-payload-gate.cs').read_text())
    strict=bind_power(strict)
    strict=bind_rom(strict)
    # Limit the modeled ROM write to the same 16 bytes this test damages.
    strict = replace_exact(strict, 'Source,Primask==1,0x438010,16)', 'Source,Primask==1,0x438000,16,true)')
    strict = replace_exact(strict, 'main.WriteDoubleWord(16+i,BitConverter.ToUInt32(Payload,i))',
                           'main.WriteDoubleWord(i,BitConverter.ToUInt32(Payload,i))')
    strict = replace_exact(strict, 'new IntPtr(0x438010),new IntPtr(0x438020)',
                           'new IntPtr(0x438000),new IntPtr(0x438010)')
    if args.application_scale or args.faceclaw_revision:
        rom_source = (HERE / "recovery-application-rom.cs").read_text()
        if args.faceclaw_revision:
            # Use the exact hash-checked Faceclaw application range in both model guards.
            strict = replace_exact(strict, "length==3700064", f"length=={len(fixed) - 16}")
            rom_source = replace_exact(rom_source, "BodyLimit = 3700064;", f"BodyLimit = {len(fixed) - 16};")
        strict += "\n" + rom_source
    board=specialize_board((model/'board.repl').read_text())
    for old,new in [
     ('uart2_adapter: Miscellaneous.BlackwallUartAdapter\n','uart2_adapter: Miscellaneous.BlackwallUartAdapter\n    receiveFifo: true\n'),
     ('retentionStorePc: 0x4956e2','retentionStorePc: 0x41ca00'),('retentionReturnPc: 0x44df60','retentionReturnPc: 0x41a7c0'),('flushReadPc: 0x44e16e','flushReadPc: 0x41a9ce'),
     ('cpu_normal_sleep: Miscellaneous.BlackwallCpuNormalSleep @ none\n','cpu_normal_sleep: Miscellaneous.BlackwallCpuNormalSleep @ none\n    bootRetentionBinding: true\n'),
     ('pointerProbe: Miscellaneous.BlackwallPmicTimedProbe @ iom7 0x6b\n','pointerProbe: Miscellaneous.BlackwallPmicTimedProbe @ iom7 0x6b\n    recoveryReadHoleMock: 0\n'),
     ('iom7_power: Miscellaneous.BlackwallPeripheralPower\n','iom7_power: Miscellaneous.BlackwallPeripheralPower\n    synchronousOffResponse: true\n')]:
        board = replace_exact(board, old, new)
    board+='\nbounded_rom: Memory.MappedMemory @ sysbus 0x0200f000\n    size: 0x1000\nboot_dwt: Miscellaneous.DWT @ sysbus 0xe0001000\n    frequency: 10000000\n'
    reset=struct.unpack_from('<I',fixed,4)[0]&~1
    init=f"""
import json,time,clr
from System import Array,Byte
from System.IO import File
from Antmicro.Renode.Core import EmulationManager
from Antmicro.Renode.Utilities import TypeManager
clr.AddReference(TypeManager.Instance.GetTypeByName('Antmicro.Renode.Peripherals.Miscellaneous.BlackwallMemoryPolicy').Assembly)
from Antmicro.Renode.Peripherals.Miscellaneous import BlackwallMemoryPolicy,BlackwallSystemControl,BlackwallExecutionObserver,BlackwallBoundedMainRom,BlackwallRecoveryMramControl
m=monitor.Machine
cpu=m['sysbus.cpu']
bus=m.SystemBus
g=m['sysbus.guard']
policy=BlackwallMemoryPolicy(m,cpu,m['sysbus.main'],m['sysbus.itcm'],{len(fixed)})
policy.BindBootImage(m['sysbus.boot'],159744)
policy.BindSramPayload(Array[Byte]({list(code)}),0)
g.RecoveryMramControl=BlackwallRecoveryMramControl()
m['sysbus.bounded_rom'].WriteWord(0xf20,0xbe00)
ROM_SETUP
g.Mspi1Config.AttachRetentionPower(g.Mspi1Power)
observer=BlackwallExecutionObserver(cpu,128)
for name,address in [('boot-reset',0x432ca2),('patched-manager',0x4354a8),('patched-worker',0x434e64),('handoff',0x42dfd8),('main-reset',{reset})]:
 observer.AddPoint(name,address)
q=m['sysbus.iom7.pointerProbe']
for initial in ([7,5,10],[7,8,0,60,0],[7,3,1],[7,0,1]):
 q.Write(Array[Byte](initial))
 q.FinishTransmission()
if not q.Timer.Running or not q.Timer.ConfigKnown or not q.Timer.TargetKnown or q.Timer.Target!=0x3c00:
 raise ValueError('Invalid modeled case watchdog state')
"""

    binding = """policy.BindFunctionalRomEntry(main_rom.CheckEntry)
policy.Attach()
control=BlackwallSystemControl(m,cpu,m['sysbus.nvic'],True,True,True)
control.Attach()
control.DataCache.ApprovedMramInvalidation=main_rom.AllowInvalidation
"""

    def run(case, before=broken, offset=0, temple=None, interrupt=-1, fresh_entry=None):
        span = fixed[16:] if offset else fixed[:16]
        role = temple[0].upper() if temple else None
        d = scratch / case
        d.mkdir()
        if role:
            (d / "identity.bin").write_bytes((role + PAIR_SERIAL).encode("ascii"))
            (d / "transfer.bin").write_bytes(span)
            rom = ("from Antmicro.Renode.Peripherals.Miscellaneous import BlackwallApplicationRecoveryRom\n"
                   f"main_rom=BlackwallApplicationRecoveryRom(m,cpu,m['sysbus.main'],g.MemoryStartup,"
                   f"{MAIN_BASE + offset},File.ReadAllBytes('{d}/transfer.bin'),{interrupt})\n")
            extra = ("result['progress']=stream_progress if 'stream_progress' in globals() else []\n"
                     "result['interrupted']=bool(main_rom.Interrupted)\n"
                     f"result['identity']=[int(v) for v in bus.ReadBytes(0x20082000,{1 + len(PAIR_SERIAL)},True)]\n")
        else:
            rom = (f"main_rom=BlackwallBoundedMainRom(m,cpu,m['sysbus.main'],g.MemoryStartup,"
                   f"Array[Byte]({list(fixed[:16])}),0)\n")
            extra = ""
        boot_stop = ""
        if fresh_entry is not None:
            boot_stop = f"main_rom.BootWithIdentity({reset}, {fresh_entry}, File.ReadAllBytes('{d}/identity.bin'))\n"
            extra += ("result['transport_entered']=bool(main_rom.ApplicationEntered)\n"
                      f"result['boot_report']=[int(bus.ReadDoubleWord({report_address}+n)) for n in (0,4,8,12)]\n")
        epilogue=f"""
result=dict(pc=hex(int(cpu.PC.RawValue)),points={{str(p.Label):int(p.Hits) for p in observer.Points}},policy=int(policy.Violations),stage=peer_stage,accepted=peer_accepted,rom_calls=int(main_rom.Calls),rom_bytes=int(main_rom.ProgrammedBytes),rom_violation=bool(main_rom.Violation),rom_failure=str(main_rom.Failure),marker=int(bus.ReadDoubleWord({report_address})),main_hit=main_hit(),faults=[int(bus.ReadDoubleWord(address)) for address in (0xe000ed28,0xe000ed2c)])
result['machine_aborted']=bool(m.IsAborted)
{extra}result['peer_log']=peer_log
boot_offset=0x410000
File.WriteAllBytes('{d}/boot-readback.bin',bus.ReadBytes(boot_offset,{len(boot)},True))
File.WriteAllText('{d}/result.json',json.dumps(result))
File.WriteAllBytes('{d}/readback.bin',bus.ReadBytes(0x438000,{len(fixed)},True))
print('RESTORE '+json.dumps(dict((k,v) for k,v in result.items() if k!='peer_log')))
"""
        silent = case == "silent" or fresh_entry is not None
        peer_case = "silent" if silent else "good-cont"
        program = init.replace("ROM_SETUP", rom + binding + boot_stop)
        wall_timeout = 1500 if args.faceclaw_revision and offset else 145
        program += f"\nPEER_CASE={peer_case!r}\nFRESH_BOOT={fresh_entry is not None}\nRESTORE_TIMEOUT={wall_timeout}\n"
        peer_code = step_peer(peer) if role else peer
        program += peer_code + "\n" + epilogue
        if role and not silent:
            stream_header = struct.pack("<HHIII", len(code), 0, MAIN_BASE + offset, len(span), zlib.crc32(code))
            stream_plan = {**plan, "packets": [request(1, stream_header), *packets[1:]]}
            stream = d / "blocks.jsonl"
            with stream.open("w") as handle:
                for start in range(0, len(span), BLOCK_BYTES):
                    chunk = span[start:start + BLOCK_BYTES]
                    written = start + len(chunk)
                    row = dict(request=block(4, struct.pack("<H", len(chunk))),
                               input=block(2, chunk), output=block(1, struct.pack("<I", written)),
                               written=written)
                    handle.write(json.dumps(row, separators=(",", ":")) + "\n")
            blocks = (len(span) + BLOCK_BYTES - 1) // BLOCK_BYTES
            program = stream_peer(program, bind_peer, stream_plan, f"range({blocks})", block(3))
            program = replace_exact(program, f"STREAM_BLOCKS=range({blocks})\n",
                                    f"STREAM_BLOCKS=range({blocks})\nSTREAM_SOURCE=open({str(stream)!r})\n")
        elif not silent:
            program = bind_peer(program, plan)
        (d / "observe.py").write_text(program)
        (d / "strict.cs").write_text(strict)
        (d / "board.repl").write_text(board)
        (d / "main.bin").write_bytes(before)
        script=f"""include @{d}/strict.cs
mach create "{case}"
machine LoadPlatformDescription @{d}/board.repl
sysbus LoadBinary @{scratch}/itcm.bin 0
sysbus LoadBinary @{scratch}/sram.bin 0x20000000
sysbus LoadBinary @{d}/main.bin 0x438000
sysbus LoadBinary @{scratch}/boot.bin 0x410000
cpu VectorTableOffset 0x410000
logLevel {1 if args.faceclaw_revision else 0}
include @{d}/observe.py
quit
"""
        (d/'run.resc').write_text(script)
        log = destination / f"{case}.log"
        run_renode(args.renode, d / "run.resc", log, env, timeout=wall_timeout + 25)
        if not (d / "result.json").exists():
            raise ValueError(f"Emulation ended without an observation. See {log}")
        result = json.loads((d / "result.json").read_text())
        (destination / f"{case}.json").write_text(json.dumps(result, indent=2) + "\n")
        return result, (d / "readback.bin").read_bytes(), (d / "boot-readback.bin").read_bytes()


    for name, size in (("itcm", 262144), ("sram", 3670016)):
        (scratch / f"{name}.bin").write_bytes(b"\xa5" * size)
    (scratch / "boot.bin").write_bytes(boot)
    if args.faceclaw_revision:
        return restore_faceclaw(args, destination, run, image, fixed, boot, payload_sha)
    if args.application_scale:
        return restore_application(run, image, fixed, boot, payload_sha, entry)
    silent, unchanged, boot_before = run("silent")
    if (silent["main_hit"] or silent["marker"] or silent["accepted"] or silent["rom_calls"]
            or silent["points"].get("patched-worker") != 1 or unchanged != broken or boot_before != boot):
        raise ValueError("Broken image unexpectedly started or changed during the silent control")
    recovered, readback, boot_after = run("good-cont")
    command = recovered["recovery_command"]
    if (not recovered["main_hit"] or recovered["marker"] != 0x46434c57 or not recovered["accepted"]
            or recovered["stage"] != "released" or recovered["rom_violation"] or recovered["rom_calls"] != 1
            or recovered["rom_bytes"] != 16 or readback != fixed or boot_after != boot
            or not all(command[key] for key in ("completed", "input_sent", "output_acked"))):
        raise ValueError("UART recovery failed its completion or byte-for-byte readback checks")
    if any(result["machine_aborted"] or result["policy"] or any(result["faults"])
           for result in (silent, recovered)):
        raise ValueError("The virtual recovery or its control recorded a fault")

    readback_path = destination / "recovered.bin"
    readback_path.write_bytes(readback)
    subprocess.run([sys.executable, HANDOFF, "--blackwall", root, "--renode", args.renode,
                    "--bootloader", args.bootloader, "--application", readback_path,
                    "--output", destination / "fresh-boot"], check=True)
    return {
        "blackwall_commit": BLACKWALL_COMMIT, "bootloader_sha256": handoff["BOOT_SHA"],
        "writer_sha256": payload_sha, "model": "synthetic B0 trim1 and bounded 16-byte MRAM ROM operation",
        "broken_image_sha256": hashlib.sha256(broken).hexdigest(),
        "known_good_sha256": hashlib.sha256(fixed).hexdigest(),
        "readback_sha256": hashlib.sha256(readback).hexdigest(),
        "silent_main_entered": False, "uart_authenticated": True,
        "recovered_bytes": recovered["rom_bytes"], "bootloader_unchanged": True,
        "fresh_boot": json.loads((destination / "fresh-boot/handoff.json").read_text()),
    }



def digest(data):
    return hashlib.sha256(data).hexdigest()


def restore_application(run, image, fixed, boot, payload_sha, entry):
    damaged = bytes(16) + bytes(value ^ 0xff for value in image[16:]) + fixed[len(image):]
    body_size = len(fixed) - 16
    body_calls = (body_size + BLOCK_BYTES - 1) // BLOCK_BYTES
    body_progress = [min(size, body_size) for size in range(BLOCK_BYTES, body_size + BLOCK_BYTES, BLOCK_BYTES)]
    verified = {}
    for temple, cut in (("left", BLOCK_BYTES + 4), ("right", BLOCK_BYTES * 2 + 12)):
        if cut >= body_size:
            raise ValueError("Application image must span both interruption points")
        identity = (temple[0].upper() + PAIR_SERIAL).encode("ascii")

        def observe(phase, before, **options):
            name = f"{temple}-{phase}"
            result, readback, boot_readback = run(name, before, temple=temple, **options)
            if (boot_readback != boot or result["machine_aborted"]
                    or result["policy"] or result["rom_violation"] or any(result["faults"])):
                raise ValueError(f"{name} failed the bootloader or fault checks")
            return result, readback

        def finish(label, initial):
            body, body_readback = observe(f"{label}-body", initial, offset=16)
            if (body_readback != bytes(16) + fixed[16:] or body["main_hit"] or body["interrupted"]
                    or body["marker"] or body["rom_calls"] != body_calls or body["rom_bytes"] != body_size
                    or body["progress"] != body_progress or not body["accepted"]
                    or not body["recovery_command"]["completed"]):
                raise ValueError(f"{temple} {label} body failed complete verified readback")
            vectors, restored = observe(f"{label}-vectors", body_readback)
            if (restored != fixed or vectors["main_hit"] or vectors["interrupted"] or vectors["rom_calls"] != 1
                    or vectors["rom_bytes"] != 16 or vectors["progress"] != [16]
                    or not vectors["accepted"] or not vectors["recovery_command"]["completed"]):
                raise ValueError(f"{temple} {label} vectors failed final image readback")

            fresh, persisted = observe(f"{label}-boot", restored, fresh_entry=entry)
            if (persisted != fixed or not fresh["transport_entered"] or not fresh["main_hit"]
                    or fresh["accepted"] or fresh["rom_calls"]
                    or any(fresh["points"].get(point) != 1 for point in
                           ("boot-reset", "patched-manager", "handoff", "main-reset"))
                    or fresh["boot_report"][0] != 0x46434c57
                    or fresh["boot_report"][3] or bytes(fresh["identity"]) != identity):
                raise ValueError(f"{temple} {label} failed fresh application boot")
            return dict(body_rom_calls=body["rom_calls"], vector_rom_calls=vectors["rom_calls"],
                        body_progress_blocks=len(body["progress"]), sha256=digest(persisted[:len(image)]),
                        boot_points=fresh["points"], boot_report=fresh["boot_report"],
                        transport_entered=fresh["transport_entered"])

        direct = finish("direct", damaged)
        interrupted, partial = observe("interrupted", damaged, offset=16, interrupt=cut)
        if (not interrupted["accepted"] or not interrupted["interrupted"] or interrupted["main_hit"]
                or interrupted["rom_bytes"] != cut or interrupted["marker"] or interrupted["rom_calls"] != cut // BLOCK_BYTES + 1
                or interrupted["progress"] != body_progress[:cut // BLOCK_BYTES]
                or interrupted["recovery_command"]["protocol_completed"]
                or partial != bytes(16) + fixed[16:16 + cut] + damaged[16 + cut:]):
            raise ValueError(f"{temple} did not persist the exact interrupted body prefix")
        restarted = finish("restarted", partial)
        verified[temple] = dict(role=identity.decode(), direct=direct, restarted=restarted,
                                interrupted_body_bytes=cut, interrupted_acknowledged_bytes=interrupted["progress"][-1],
                                interrupted_sha256=digest(partial), vectors_uncommitted_at_cut=True,
                                bootloader_unchanged_in_all_phases=True)
    return dict(blackwall_commit=BLACKWALL_COMMIT, renode=RENODE_VERSION,
                bootloader_commit=handoff["BOOT_COMMIT"], bootloader_sha256=digest(boot),
                bootloader_bytes=len(boot), writer_sha256=payload_sha, application_sha256=digest(image),
                application_bytes=len(image), aligned_transfer_bytes=len(fixed),
                initial_corruption_sha256=digest(damaged), temples=verified)


def restore_faceclaw(args, destination, run, image, fixed, boot, payload_sha):
    # The pinned installer preserves the existing alignment tail in the final MRAM block.
    damaged = bytes(16) + bytes(value ^ 0xff for value in image[16:]) + fixed[len(image):]
    before = damaged
    phases = []
    label = f"rev{args.faceclaw_revision}"
    for name, offset in ((f"{label}-body", 16), (f"{label}-vectors", 0)):
        result, recovered, boot_readback = run(name, before, temple="left", offset=offset)
        expected = bytes(16) + fixed[16:] if offset else fixed
        count = len(fixed) - 16 if offset else 16
        blocks = list(range(BLOCK_BYTES, count, BLOCK_BYTES)) + [count]
        if (boot_readback != boot or recovered != expected or result["machine_aborted"]
                or result["main_hit"] or result["policy"] or result["rom_violation"] or any(result["faults"])
                or result["rom_calls"] != len(blocks) or result["rom_bytes"] != count
                or result["progress"] != blocks or not result["accepted"]
                or not result["recovery_command"]["completed"]):
            raise ValueError(f"{name} failed exact readback, protocol, or fault checks")
        phases.append(dict(bytes=count, rom_calls=len(blocks), bootloader_unchanged=True))
        before = recovered

    recovered_path = destination / f"recovered-{label}.bin"
    recovered_path.write_bytes(before[:len(image)])
    subprocess.run([sys.executable, HANDOFF, f"--faceclaw-{label}", "--blackwall", args.blackwall,
                    "--renode", args.renode, "--bootloader", args.bootloader, "--application", recovered_path,
                    "--output", destination / "fresh-boot"], check=True)
    return dict(application_sha256=digest(before[:len(image)]), application_bytes=len(image),
                aligned_transfer_bytes=len(fixed), alignment_tail_preserved=True, bootloader_sha256=digest(boot),
                bootloader_bytes=len(boot), writer_sha256=payload_sha, restore_phases=phases,
                fresh_boot=json.loads((destination / "fresh-boot/handoff.json").read_text()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("blackwall", "renode", "bootloader", "application", "writer", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group()
    for revision in handoff["FACECLAW_APPLICATION_SHA"]:
        mode.add_argument(f"--faceclaw-rev{revision}", dest="faceclaw_revision",
                          action="store_const", const=revision,
                          help=f"restore the pinned regular Faceclaw/{revision} main")
    mode.add_argument("--application-scale", action="store_true",
                        help="restore the complete transport image and test interrupted recovery on both roles")
    args = parser.parse_args()
    if args.application_scale and not args.application.with_suffix(".elf").is_file():
        parser.error("application-scale recovery requires the matching transport ELF next to the flat binary")
    root = args.blackwall.resolve()
    args.renode = args.renode.resolve()
    if output("git", "-C", str(root), "rev-parse", "HEAD").strip() != BLACKWALL_COMMIT:
        raise SystemExit(f"Expected Blackwall {BLACKWALL_COMMIT}")
    subprocess.run(["git", "-C", root, "diff", "--quiet", "HEAD", "--", "models/stock24", "tools"], check=True)
    boot = args.bootloader.read_bytes()
    if len(boot) != 159744 or hashlib.sha256(boot).hexdigest() != handoff["BOOT_SHA"]:
        raise SystemExit("Expected the reviewed recovery bootloader")
    app = args.application.read_bytes()
    limit = MAIN_RESTORE_LIMIT if args.application_scale else 0x3c0000
    if not 16 <= len(app) <= limit:
        raise SystemExit("Application is outside the modeled main slot")
    stack, reset = struct.unpack_from("<II", app)
    if args.faceclaw_revision:
        if digest(app) != handoff["FACECLAW_APPLICATION_SHA"][args.faceclaw_revision] or (stack, reset) != (0x2007fb00, 0x601a3f):
            raise SystemExit(f"Expected the pinned Faceclaw/{args.faceclaw_revision} main image")
    elif stack != 0x20082000 or not reset & 1 or not 0x438400 <= reset < 0x438000 + len(app):
        raise SystemExit("Invalid standalone application startup vectors")
    destination = args.output.resolve()
    destination.mkdir(parents=True)
    env = dict(os.environ, XDG_CONFIG_HOME=str(destination / "config"))
    if f"Renode v{RENODE_VERSION}" not in output_env_version(args.renode, env):
        raise SystemExit(f"Expected Renode {RENODE_VERSION}")
    with tempfile.TemporaryDirectory(prefix="faceclaw-restore-", dir="/tmp") as temporary:
        scratch = Path(temporary)
        temp = scratch / "renode-temp"
        temp.mkdir()
        env["TMPDIR"] = str(temp)
        receipt = restore(args, scratch, destination, env)
    path = destination / "restore.json"
    path.write_text(json.dumps(receipt, indent=2) + "\n")
    print(path)


if __name__ == "__main__":
    main()
