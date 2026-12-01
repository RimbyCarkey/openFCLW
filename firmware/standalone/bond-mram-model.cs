// Bounded Apollo510 application-mode ROM model for the bond journal.
namespace Antmicro.Renode.Peripherals.Miscellaneous
{
    using System;
    using Antmicro.Renode.Core;
    using Antmicro.Renode.Peripherals;
    using Antmicro.Renode.Peripherals.Bus;
    using Antmicro.Renode.Peripherals.CPU;

    public sealed class FaceclawBondMramModel : IDoubleWordPeripheral, IKnownSize
    {
        public FaceclawBondMramModel(IMachine machine, CortexM cpu, uint journalStart)
        {
            if ((journalStart & 63) != 0 || journalStart != 0x447f80)
            {
                throw new ArgumentOutOfRangeException(nameof(journalStart));
            }
            this.machine = machine;
            this.cpu = cpu;
            this.journalStart = journalStart;
            cpu.AddHook(0x0200ff20, (c, a) => Program());
        }

        private void Program()
        {
            var bus = machine.SystemBus;
            var source = cpu.GetRegister(2).RawValue;
            var destination = 0x400000UL + 4 * (ulong)cpu.GetRegister(3).RawValue;
            var words = bus.ReadDoubleWord(cpu.GetRegister(13).RawValue);
            var phase = destination & 63;
            if (cpu.GetRegister(0).RawValue != 0x12344321 || cpu.GetRegister(1).RawValue != 1 ||
                cpu.GetRegister(28).RawValue != 1 || (bus.ReadDoubleWord(0x40021018) & 0x80) == 0 ||
                destination < journalStart || destination >= journalStart + 128 ||
                !((phase == 0 && words == 4) || (phase == 16 && words == 12)) ||
                (source & 31) != 0 || source < 0x20080000 || source + words * 4 > 0x20380000)
            {
                throw new CpuAbortException("Invalid bond-store ROM request");
            }

            for (uint i = 0; i < words; ++i)
            {
                bus.WriteDoubleWord(destination + 4 * i, bus.ReadDoubleWord(source + 4 * i));
            }
            Writes++;
            cpu.SetRegister(0, 0);
            cpu.PC = cpu.GetRegister(14).RawValue;
        }

        public uint ReadDoubleWord(long offset) => offset == 0 ? (uint)Writes : 0;
        public void WriteDoubleWord(long offset, uint value) =>
            throw new InvalidOperationException("Bond ROM model registers are read-only");

        public long Size => 4;
        public void Reset() { }
        public int Writes { get; private set; }

        private readonly IMachine machine;
        private readonly CortexM cpu;
        private readonly uint journalStart;
    }
}
