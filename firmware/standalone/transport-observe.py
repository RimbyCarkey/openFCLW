import json
from System.IO import File
from Antmicro.Renode.Core import EmulationManager
from Antmicro.Renode.Time import TimeInterval

machine = monitor.Machine
bus = machine.SystemBus
cpu = machine["sysbus.cpu"]
owner = machine["sysbus.guard"]
iom = machine["sysbus.iom6"]
peer = iom.SpiWordTransfer.Peer
gpio = owner.GpioInterrupts
gpu = owner.GpuCommandDevice
emulation = EmulationManager.Instance.CurrentEmulation
peer.Bind(owner)


def capture():
    result = dict(
        guest=[int(bus.ReadDoubleWord(REPORT + 4 * index)) for index in range(7)],
        edges=int(gpio.RisingEdges),
        irq_pending=bool(gpio.Pending117),
        received=int(peer.Received),
        sent=int(peer.Sent),
        spi_exchanges=int(peer.Finished),
        iom_commands=int(iom.Commands),
        wire_output=str(peer.Outgoing),
        gpu_completion_at_write=int(peer.GpuCompletionAtWrite),
        frames=int(gpu.ScreenCaptures),
        completions=int(gpu.CompletionEvents),
        gpu_rejections=int(gpu.Rejections),
        gpu_fault=str(gpu.Fault),
        blocked_mmio=int(owner.AccessCount + iom.AccessCount),
        size=[int(gpu.FrameWidth), int(gpu.FrameHeight)],
        fault_exception=int(bus.ReadDoubleWord(0x2008000c)),
        architectural_faults=[int(bus.ReadDoubleWord(addr)) for addr in (0xe000ed28, 0xe000ed2c)],
        halted=bool(cpu.IsHalted),
    )
    if COLD_START:
        result.update(
            reset_us=int(peer.ResetMicroseconds),
            hci_setup=str(peer.Commands).split(",") if peer.Commands else [],
            advertising=bool(peer.Advertising),
            connected=bool(peer.Connected),
            startup_step=int(bus.ReadDoubleWord(STARTUP_STEP)),
            subscribed=bool(bus.ReadByte(SUBSCRIBED)),
        )
    return result


def run():
    records = {}
    emulation.RunFor(TimeInterval.FromMilliseconds(10))
    records["initial"] = capture()
    for name, wire in INPUTS:
        if records["initial"]["guest"][0] != 1 or cpu.IsHalted:
            break
        peer.Queue(wire)
        emulation.RunFor(TimeInterval.FromMilliseconds(10))
        records[name] = capture()
    if gpu.ScreenCaptures:
        File.WriteAllBytes(OUTPUT + "/present.raw", gpu.ScreenFrameBytes)
    return records


print("FACECLAW_TRANSPORT " + json.dumps(run()))
