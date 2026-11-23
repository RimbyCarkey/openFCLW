#!/usr/bin/env python3
"""Recover one damaged application vector block through Blackwall's virtual UART."""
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

from smoke import BLACKWALL_COMMIT, RENODE_VERSION, output, output_env_version

HERE = Path(__file__).resolve().parent
HANDOFF = HERE / "recovery-handoff.py"
handoff = runpy.run_path(str(HANDOFF))

def replace_exact(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Unreviewed Blackwall model anchor: {old}")
    return text.replace(old, new)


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
main_rom=BlackwallBoundedMainRom(m,cpu,m['sysbus.main'],g.MemoryStartup,Array[Byte]({list(fixed[:16])}),0)
policy.BindFunctionalRomEntry(main_rom.CheckEntry)
policy.Attach()
control=BlackwallSystemControl(m,cpu,m['sysbus.nvic'],True,True,True)
control.Attach()
control.DataCache.ApprovedMramInvalidation=main_rom.AllowInvalidation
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

    def run(case):
        d = scratch / case
        d.mkdir(exist_ok=True)
        epilogue=f"""
result=dict(pc=hex(int(cpu.PC.RawValue)),points={{str(p.Label):int(p.Hits) for p in observer.Points}},policy=int(policy.Violations),stage=peer_stage,accepted=peer_accepted,rom_calls=int(main_rom.Calls),rom_bytes=int(main_rom.ProgrammedBytes),rom_violation=bool(main_rom.Violation),rom_failure=str(main_rom.Failure),marker=int(bus.ReadDoubleWord(0x20080000)),main_hit=main_hit(),faults=[int(bus.ReadDoubleWord(address)) for address in (0xe000ed28,0xe000ed2c)])
result['machine_aborted']=bool(m.IsAborted)
result['peer_log']=peer_log
boot_offset=0x410000
File.WriteAllBytes('{d}/boot-readback.bin',bus.ReadBytes(boot_offset,{len(boot)},True))
File.WriteAllText('{d}/result.json',json.dumps(result))
File.WriteAllBytes('{d}/readback.bin',bus.ReadBytes(0x438000,{len(fixed)},True))
print('RESTORE '+json.dumps(dict((k,v) for k,v in result.items() if k!='peer_log')))
"""
        program=init+'\nPEER_CASE='+repr(case)+'\n'+peer+'\n'+epilogue
        if case!='silent':
            program=bind_peer(program,plan)
        (d/'observe.py').write_text(program)
        (d/'strict.cs').write_text(strict)
        (d/'board.repl').write_text(board)
        (d/'main.bin').write_bytes(broken)
        script=f"""include @{d}/strict.cs
mach create "{case}"
machine LoadPlatformDescription @{d}/board.repl
sysbus LoadBinary @{scratch}/itcm.bin 0
sysbus LoadBinary @{scratch}/sram.bin 0x20000000
sysbus LoadBinary @{d}/main.bin 0x438000
sysbus LoadBinary @{scratch}/boot.bin 0x410000
cpu VectorTableOffset 0x410000
include @{d}/observe.py
quit
"""
        (d/'run.resc').write_text(script)
        log = destination / f"{case}.log"
        with log.open("w") as handle:
            subprocess.run([args.renode, "--disable-gui", "--console", "-p", "-e", f"include @{d}/run.resc"],
                           env=env, stdin=subprocess.DEVNULL, stdout=handle, stderr=subprocess.STDOUT,
                           timeout=170, check=True)
        if not (d / "result.json").exists():
            raise ValueError(f"Emulation ended without an observation. See {log}")
        result = json.loads((d / "result.json").read_text())
        (destination / f"{case}.json").write_text(json.dumps(result, indent=2) + "\n")
        return result, (d / "readback.bin").read_bytes(), (d / "boot-readback.bin").read_bytes()


    for name, size in (("itcm", 262144), ("sram", 3670016)):
        (scratch / f"{name}.bin").write_bytes(b"\xa5" * size)
    (scratch / "boot.bin").write_bytes(boot)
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("blackwall", "renode", "bootloader", "application", "writer", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args()
    root = args.blackwall.resolve()
    args.renode = args.renode.resolve()
    if output("git", "-C", str(root), "rev-parse", "HEAD").strip() != BLACKWALL_COMMIT:
        raise SystemExit(f"Expected Blackwall {BLACKWALL_COMMIT}")
    subprocess.run(["git", "-C", root, "diff", "--quiet", "HEAD", "--", "models/stock24", "tools"], check=True)
    boot = args.bootloader.read_bytes()
    if len(boot) != 159744 or hashlib.sha256(boot).hexdigest() != handoff["BOOT_SHA"]:
        raise SystemExit("Expected the reviewed recovery bootloader")
    app = args.application.read_bytes()
    if not 16 <= len(app) <= 0x3c0000:
        raise SystemExit("Application is outside the modeled main slot")
    stack, reset = struct.unpack_from("<II", app)
    if stack != 0x20082000 or not reset & 1 or not 0x438400 <= reset < 0x438000 + len(app):
        raise SystemExit("Invalid standalone application startup vectors")
    destination = args.output.resolve()
    destination.mkdir(parents=True)
    env = dict(os.environ, XDG_CONFIG_HOME=str(destination / "config"))
    if f"Renode v{RENODE_VERSION}" not in output_env_version(args.renode, env):
        raise SystemExit(f"Expected Renode {RENODE_VERSION}")
    with tempfile.TemporaryDirectory(prefix="faceclaw-restore-", dir="/tmp") as temporary:
        receipt = restore(args, Path(temporary), destination, env)
    path = destination / "restore.json"
    path.write_text(json.dumps(receipt, indent=2) + "\n")
    print(path)


if __name__ == "__main__":
    main()
