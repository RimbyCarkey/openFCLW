import clr
import json
clr.AddReference("System.Security.Cryptography")
from System import BitConverter
from System.Diagnostics import Stopwatch
from System.Security.Cryptography import SHA256
from Antmicro.Renode.Core import EmulationManager
from Antmicro.Renode.Time import TimeInterval

machine = monitor.Machine
bus = machine.SystemBus
cpu = machine["sysbus.cpu"]
owner = machine["sysbus.guard"]
gpu = owner.GpuCommandDevice
emulation = EmulationManager.Instance.CurrentEmulation

stage_and_present = []
present = []
reuse_frames = []
epochs = 0
error = ""
wall = Stopwatch.StartNew()
emulation.RunFor(TimeInterval.FromMicroseconds(2000))
with SHA256.Create() as sha:
    for count, expected in enumerate(EXPECTED_HASHES, 1):
        captures = int(gpu.ScreenCaptures)
        # Starting each slice at the same phase gives exactly one publication.
        emulation.RunFor(TimeInterval.FromMicroseconds(INTERVAL_US))
        if (int(bus.ReadDoubleWord(FRAMES)) != count or int(gpu.ScreenCaptures) != count
                or int(gpu.CompletionEvents) != count or int(gpu.IrqAcks) != count
                or int(gpu.Doorbells) != count or int(gpu.ListsConsumed) != count
                or gpu.HasPendingWork or gpu.InterruptPending or captures != count - 1):
            error = "missing, duplicate, or unfinished frame %d" % count
            break
        actual = str(BitConverter.ToString(sha.ComputeHash(gpu.ScreenFrameBytes))).replace("-", "").lower()
        if actual != expected:
            error = "pixel mismatch in frame %d: %s" % (count, actual)
            break
        stage_and_present.append(int(bus.ReadDoubleWord(STAGE_AND_PRESENT)))
        present.append(int(bus.ReadDoubleWord(PRESENT)))
        if int(gpu.Epochs) != epochs:
            epochs = int(gpu.Epochs)
            reuse_frames.append(count)
wall.Stop()

print("FACECLAW_RING " + json.dumps(dict(
    frames=len(present), stage_and_present_us=stage_and_present, present_us=present,
    reuse_frames=reuse_frames, power_cycles=int(owner.GpuRuntimeWakeCycles),
    completions=int(gpu.CompletionEvents), interrupt_acks=int(gpu.IrqAcks),
    gpu_rejections=int(gpu.Rejections), gpu_fault=str(gpu.Fault), halted=bool(cpu.IsHalted),
    blocked_mmio=int(owner.AccessCount), exception=int(bus.ReadDoubleWord(0x2008000c)),
    architectural_faults=[int(bus.ReadDoubleWord(addr)) for addr in (0xe000ed28, 0xe000ed2c)],
    guest_error=int(bus.ReadDoubleWord(ERROR)), error=error, host_elapsed_ms=int(wall.ElapsedMilliseconds),
)))
