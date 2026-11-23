from Antmicro.Renode.Core import EmulationManager
from Antmicro.Renode.Time import TimeInterval

EmulationManager.Instance.CurrentEmulation.RunFor(TimeInterval.FromMicroseconds(10000))

bus = monitor.Machine.SystemBus
report = [bus.ReadDoubleWord(0x20080000 + offset) for offset in (0, 4, 8, 12)]
faults = [bus.ReadDoubleWord(address) for address in (0xe000ed28, 0xe000ed2c)]
print("FACECLAW_BOOT_REPORT " + " ".join("%08x" % value for value in report + faults))
