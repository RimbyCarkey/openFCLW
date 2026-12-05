"""Run the physical-build images through board detection and HCI startup in Renode."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

PLATFORM = """cpu: CPU.CortexM @ sysbus
    cpuType: "cortex-m55"
    nvic: nvic
nvic: IRQControllers.NVIC @ sysbus 0xe000e000
    IRQ -> cpu@0
itcm: Memory.MappedMemory @ sysbus 0
    size: 0x40000
mram: Memory.MappedMemory @ sysbus 0x400000
    size: 0x400000
ram: Memory.MappedMemory @ sysbus 0x20000000
    size: 0x180000
gpio: Memory.MappedMemory @ sysbus 0x40010000
    size: 0x1000
clkgen: Memory.MappedMemory @ sysbus 0x40004000
    size: 0x400
mcuctrl: Memory.MappedMemory @ sysbus 0x40020000
    size: 0x800
stimer: Memory.MappedMemory @ sysbus 0x40008800
    size: 0x400
uart2: Memory.MappedMemory @ sysbus 0x4003b000
    size: 0x400
power: Memory.MappedMemory @ sysbus 0x40021000
    size: 0x1000
iom: Memory.MappedMemory @ sysbus 0x40056000
    size: 0x1000
adc: Python.PythonPeripheral @ sysbus 0x40038000
    size: 0x400
    initable: true
    script: '''
if request.IsInit:
    cfg = slot = fifo = timer = samples = 0
elif request.IsWrite:
    if request.Offset == 0:
        cfg = request.Value
    elif request.Offset == 0x18:
        slot = request.Value
    elif request.Offset == 0x40:
        timer = request.Value
    elif request.Offset == 8:
        assert request.Value == 0x37 and cfg == 0x02171015 and slot == 0x07800301
        assert fifo == 0 and timer == 0x8004001e
        samples = 3 if SAMPLE_WORD else 0
        fifo = SAMPLE_WORD
        print 'ADC_TRIGGER'
    else:
        raise ValueError('Unexpected ADC write')
elif request.IsRead:
    if request.Offset == 0:
        request.Value = cfg
    elif request.Offset == 0x18:
        request.Value = slot
    elif request.Offset == 0x40:
        request.Value = timer
    elif request.Offset in (0x38, 0x3c):
        request.Value = fifo
        if request.Offset == 0x3c:
            assert fifo != 0
            samples -= 1
            fifo = SAMPLE_WORD if samples else 0
            print 'ADC_SAMPLE'
    else:
        raise ValueError('Unexpected ADC read')
    '''
"""
RETURN = ("from Antmicro.Renode.Peripherals.CPU import RegisterValue; "
          "cpu.PC=RegisterValue.Create(cpu.GetRegisterUlong(14) & ~1,32)")
MAILBOX = 0x20010000


def run_case(renode, elf, folder, raw, status):
    listing = subprocess.check_output(["llvm-nm", "-n", elf], text=True)
    symbols = {name: int(address, 16) for address, name in
               re.findall(r"^([0-9a-f]+) \w (\w+)$", listing, re.M)}
    sample = 0 if raw is None else 0x30100000 | raw << 6
    platform = folder / "board.repl"
    platform.write_text(PLATFORM.replace("SAMPLE_WORD", hex(sample)))
    base = 0x438000 if symbols["reset_handler"] >= 0x438000 else 0x1000
    report = symbols["physical_board_adc_report"]
    transport = symbols["transport_report"]
    hooks = []

    def hook(symbol, body):
        hooks.append(f'cpu AddHook {symbols[symbol]:#x} "{body}"')

    # Model only the startup boundary beyond board identification. The guest
    # still builds, validates and advances every HCI command/event itself.
    for function in ("iom_read", "touch_start", "input_peer_start", "cordio_pairing_init", "cordio_crypto_init"):
        if function not in symbols:
            continue
        hook(function, f"print 'PERIPHERAL {function}'; cpu.SetRegisterUlong(0,1); {RETURN}")
    hook("transport_send", "bus=cpu.Bus; a=cpu.GetRegisterUlong(0); n=cpu.GetRegisterUlong(1); "
         "data=tuple(bus.ReadBytes(a,n,True)); print 'HCI_TX %s' % (','.join(str(x) for x in data)); "
         f"bus.WriteDoubleWord({MAILBOX},data[1] | data[2]<<8); cpu.SetRegisterUlong(0,1); {RETURN}")
    hook("read_packet", f"bus=cpu.Bus; cmd=bus.ReadDoubleWord({MAILBOX}); "
         "event=([4,255,1,1] if cmd==0xffff else "
         "[4,14,10,1,9,16,0,1,2,3,4,5,6] if cmd==0x1009 else "
         "[4,14,4,1,cmd&255,cmd>>8,0] if cmd else []); a=cpu.GetRegisterUlong(0); "
         "[(bus.WriteByte(a+i,v)) for i,v in enumerate(event)]; "
         f"bus.WriteDoubleWord({MAILBOX},0); cpu.SetRegisterUlong(0,len(event)); {RETURN}")
    has_case_uart = "physical_case_uart_start" in symbols
    memory = [0x2007763c, report, report + 4, report + 8, report + 12,
              transport, transport + 24, 0x40021004, 0x40010040, 0x4002010c, 0x40004044]
    if has_case_uart:
        memory.append(symbols["case_uart_report"] + 4)
    entries = "\n".join(f"sysbus ReadDoubleWord {address:#x}" for address in memory)
    script = folder / "run.resc"
    script.write_text(f"""mach create
machine LoadPlatformDescription @{platform}
sysbus LoadBinary @{folder / 'image.bin'} {base:#x}
sysbus WriteDoubleWord 0x2007763c 0x200497dc
sysbus WriteDoubleWord 0x40021008 0x2980
sysbus WriteDoubleWord 0x4002010c 1
sysbus WriteDoubleWord 0x40004044 0x400
sysbus WriteDoubleWord 0x40008800 3
sysbus WriteDoubleWord 0x4003b018 0x10
sysbus WriteDoubleWord 0x40010040 0x103
sysbus WriteDoubleWord 0x40010410 0x200000
sysbus WriteDoubleWord {MAILBOX:#x} 0xffff
{chr(10).join(hooks)}
cpu PC {symbols['reset_handler']:#x}
emulation RunFor "0.100"
{entries}
quit
""")
    (folder / "image.bin").write_bytes(elf.with_name("faceclaw.bin").read_bytes())
    run = subprocess.run([renode, "--disable-gui", "--console", "-p", "-e", f"include @{script}"],
                         env={**os.environ, "XDG_CONFIG_HOME": str(folder / "config")},
                         stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, timeout=30)
    log = run.stdout
    millivolts = (raw or 0) * 1190 >> 12
    board = (millivolts << 16) | 0x0501 if status == 5 else 0
    expected = [0x200497dc, status, raw or 0, millivolts, board, 1,
                0 if status == 5 else 1, 0x180 if status == 5 else 0x80, 0x103, 1, 0x400]
    if has_case_uart:
        if status == 5:
            expected[7] |= 1 << 11
        expected.append(board)
    actual = [int(word, 16) for word in re.findall(r"^0x([0-9a-f]+)\s*$", log, re.M | re.I)]
    packets = [bytes(map(int, fields.split(","))) for fields in re.findall(r"HCI_TX ([0-9,]+)", log)]
    try:
        assert run.returncode == 0 and actual == expected, (actual, expected)
        assert log.count("ADC_TRIGGER") == 1
        assert len(packets) >= 7 and packets[-1] == bytes([1, 10, 32, 1, 1])
        parameters = next(p for p in packets if p[:3] == bytes([1, 6, 32]))
        advertisement = next(p for p in packets if p[:3] == bytes([1, 8, 32]))
        assert parameters[8] == (0 if status == 5 else 2)
        if status == 5:
            assert log.count("ADC_SAMPLE") == 3 and "PERIPHERAL iom_read" in log
            assert b"ER" in advertisement
        else:
            assert log.count("ADC_SAMPLE") == (1 if raw is not None else 0) and "PERIPHERAL " not in log
            role = b"L" if elf.parent.name == "left" else b"R"
            assert b"openFCLW " + role + b" board" in advertisement and b"ER" not in advertisement
    except (AssertionError, StopIteration) as error:
        raise RuntimeError(f"{elf.parent.name}, status {status}: {error}\n{log}") from error
    return {"side": elf.parent.name, "adc_status": status, "raw": raw,
            "millivolts": millivolts, "board": f"{board:#010x}", "hci_ready": True,
            "advertising_type": parameters[8], "panel_init_entered": status == 5}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--renode", type=Path, required=True)
    parser.add_argument("--images", type=Path, required=True)
    args = parser.parse_args()
    results = []
    for side, valid in (("left", 572), ("right", 575)):
        for raw, status in ((valid, 5), (1200, 4), (None, 3)):
            with tempfile.TemporaryDirectory(prefix="openfclw-board-") as folder:
                results.append(run_case(args.renode.resolve(), args.images.resolve() / side / "faceclaw.elf",
                                        Path(folder), raw, status))
    print(json.dumps({"stale_sram_word": "0x200497dc", "scope": "Renode Cortex-M55 with modeled ADC and HCI",
                      "scenarios": results}, indent=2))


if __name__ == "__main__":
    main()
