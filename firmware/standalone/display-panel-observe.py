import clr
import json
clr.AddReference("System")
from System import Convert
from System.IO import File
from Antmicro.Renode.Core import EmulationManager
from Antmicro.Renode.Time import TimeInterval

machine = monitor.Machine
bus = machine.SystemBus
cpu = machine["sysbus.cpu"]
guard = machine["sysbus.guard"]
gpu = guard.GpuCommandDevice
config = guard.Mspi0Config
dma = config.QueueDma
pio = config.Pio
irq = config.Interrupts
emulation = EmulationManager.Instance.CurrentEmulation
bus.WriteDoubleWord(MODE, MODE_VALUE)
emulation.RunFor(TimeInterval.FromMilliseconds(700))

frames = []
for number, frame in enumerate(dma.Frames):
    File.WriteAllBytes(OUTPUT + "/panel-%d.bin" % number, Convert.FromHexString(frame.PayloadHex))
    frames.append(dict(
        source=int(frame.Source), size=int(frame.Length), destination=int(frame.DeviceAddress),
        device_configuration=int(frame.Configuration), instruction_configuration=int(frame.InstructionConfiguration),
        mixed_mode=int(frame.PioMixed), xip_configuration=int(frame.XipConfiguration),
        sha256=str(frame.PayloadSha256),
    ))
commands = [dict(instruction=int(frame.Instruction), control=int(frame.Control),
                 payload=str(frame.PayloadHex)) for frame in pio.Frames]
replies = [dict(instruction=int(frame.Instruction), address=int(frame.Address),
                control=int(frame.Control), payload=str(frame.PayloadHex)) for frame in pio.ReceiveFrames]
print("FACECLAW_PANEL " + json.dumps(dict(
    board_mode=MODE_VALUE, variant=int(bus.ReadDoubleWord(VARIANT)),
    completed=int(bus.ReadDoubleWord(FRAMES)), error=int(bus.ReadDoubleWord(ERROR)),
    gpu_completions=int(gpu.CompletionEvents), gpu_fault=str(gpu.Fault),
    blocked_mmio=int(guard.AccessCount), halted=bool(cpu.IsHalted),
    fault_exception=int(bus.ReadDoubleWord(0x2008000c)),
    architectural_faults=[int(bus.ReadDoubleWord(addr)) for addr in (0xe000ed28, 0xe000ed2c)],
    dma_active=bool(dma.DmaActive), dma_enabled=bool(dma.Enabled), dma_fault=str(dma.Fault),
    dma_started=int(dma.Starts), dma_completed=int(dma.Completions), dma_descriptors=int(dma.Descriptors),
    consumed_bytes=int(dma.BytesConsumed), irq_status=int(irq.Status),
    frames=frames, pio_commands=commands, pio_completions=int(pio.Completions), pio_replies=replies,
)))
