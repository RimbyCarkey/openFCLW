import json
from System.IO import File
from Antmicro.Renode.Core import EmulationManager
from Antmicro.Renode.Time import TimeInterval

machine = monitor.Machine
bus = machine.SystemBus
cpu = machine["sysbus.cpu"]
nvic = machine["sysbus.nvic"]
gpu = machine["sysbus.guard"].GpuCommandDevice
emulation = EmulationManager.Instance.CurrentEmulation


def advance(ms):
    emulation.RunFor(TimeInterval.FromMicroseconds(ms * 1000))


def capture(name):
    path = OUTPUT + "/" + name + ".raw"
    File.WriteAllBytes(path, gpu.ScreenFrameBytes)
    return dict(
        phase=int(bus.ReadDoubleWord(PHASE)),
        wake_interrupts=int(bus.ReadDoubleWord(WAKES)),
        frames=int(gpu.ScreenCaptures),
        completions=int(gpu.CompletionEvents),
        gpu_rejections=int(gpu.Rejections),
        gpu_fault=str(gpu.Fault),
        size=[int(gpu.FrameWidth), int(gpu.FrameHeight)],
        instructions=int(cpu.ExecutedInstructions),
        fault_exception=int(bus.ReadDoubleWord(0x2008000c)),
        architectural_faults=[int(bus.ReadDoubleWord(addr)) for addr in (0xe000ed28, 0xe000ed2c)],
        halted=bool(cpu.IsHalted),
    )


advance(10)
first = capture("first")
advance(150)
blank = capture("blank")
advance(30)
idle = capture("idle")
nvic.OnGPIO(0, True)
advance(10)
nvic.OnGPIO(0, False)
wake = capture("wake")
print("FACECLAW_DISPLAY " + json.dumps(dict(first=first, blank=blank, idle=idle, wake=wake)))
