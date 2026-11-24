// Application-scale specialization of Blackwall's bounded ROM model.
namespace Antmicro.Renode.Peripherals.Miscellaneous
{
    using System;
    using Antmicro.Renode.Core;
    using Antmicro.Renode.Peripherals.CPU;
    using Antmicro.Renode.Peripherals.Memory;

    public sealed class BlackwallApplicationRecoveryRom
    {
        public BlackwallApplicationRecoveryRom(IMachine machine, CortexM cpu, MappedMemory main,
            BlackwallMemoryStartup power, uint destination, byte[] expected, int interruptAfterBytes)
        {
            if(expected.Length == 0 || (expected.Length & 15) != 0 ||
                (destination == MainBase ? expected.Length != 16 :
                    destination != MainBase + 16 || expected.Length > BodyLimit) ||
                interruptAfterBytes < -1 || interruptAfterBytes >= expected.Length ||
                (interruptAfterBytes >= 0 && (interruptAfterBytes & 3) != 0))
            {
                throw new ArgumentException("Expected an aligned application-body or vector transfer");
            }

            this.machine = machine;
            this.cpu = cpu;
            this.main = main;
            this.power = power;
            this.destination = destination;
            this.expected = expected;
            this.interruptAfterBytes = interruptAfterBytes;
            cpu.AddHook(0x0200ff20, (c, a) => Program());
        }

        public void CheckEntry(uint instructions)
        {
            var bus = machine.SystemBus;
            var wordOffset = cpu.GetRegister(3).RawValue;
            var source = cpu.GetRegister(2).RawValue;
            var words = bus.ReadDoubleWord(cpu.GetRegister(13).RawValue);
            var expectedCount = Math.Min(256, expected.Length - ProgrammedBytes);
            var address = destination + (uint)ProgrammedBytes;
            var scope = destination == MainBase ? 16u : BodyLimit;
            if(instructions != 0 || pending != null || expectedCount == 0 ||
                wordOffset != (address - 0x400000) / 4 || words != expectedCount / 4 ||
                !BlackwallMramRangeContract.ValidProgramRequest(cpu.GetRegister(0).RawValue,
                    cpu.GetRegister(1).RawValue, wordOffset, words, source,
                    cpu.GetRegister(28).RawValue == 1, destination, scope, true))
            {
                Fail("ROM ABI, sequence or range");
            }
            if((power.Registers[0x40021018].Value & 0x80) == 0)
            {
                Fail("ROM power unready");
            }

            pending = bus.ReadBytes(source, expectedCount, true);
            for(var i = 0; i < expectedCount; ++i)
            {
                if(pending[i] != expected[ProgrammedBytes + i])
                {
                    Fail("ROM input differs from the approved image");
                }
            }
        }

        private void Program()
        {
            if(pending == null || Violation)
            {
                Fail("Unvalidated ROM execution");
            }

            Calls++;
            var start = destination + ProgrammedBytes;
            for(var i = 0; i < pending.Length; i += 4)
            {
                if(ProgrammedBytes == interruptAfterBytes)
                {
                    Interrupted = true;
                    cpu.IsHalted = true;
                    return;
                }

                main.WriteDoubleWord(destination - MainBase + ProgrammedBytes, BitConverter.ToUInt32(pending, i));
                ProgrammedBytes += 4;
            }

            cpu.OrderTranslationBlocksInvalidation(new IntPtr(start), new IntPtr(start + pending.Length));
            lastStart = (ulong)start;
            lastEnd = destination + (ulong)ProgrammedBytes;
            pending = null;
            cpu.SetRegister(0, 0);
            cpu.PC = cpu.GetRegister(14).RawValue;
        }

        public void BootWithIdentity(uint reset, uint entry, byte[] identity)
        {
            // The stock loader clears scratch SRAM. Provision the modeled
            // role at the same application boundary on both fresh guests.
            cpu.AddHook(reset, (c, a) => machine.SystemBus.WriteBytes(identity, 0x20082000));
            cpu.AddHook(entry, (c, a) =>
            {
                ApplicationEntered = true;
                cpu.IsHalted = true;
            });
        }

        public bool ApplicationEntered { get; private set; }

        public bool AllowInvalidation(ulong line)
        {
            return !Violation && lastEnd != 0 && line >= (lastStart & ~31UL) && line < lastEnd;
        }

        private void Fail(string reason)
        {
            Violation = true;
            Failure = reason;
            throw new CpuAbortException(reason);
        }

        public int Calls { get; private set; }
        public int ProgrammedBytes { get; private set; }
        public bool Interrupted { get; private set; }
        public bool Violation { get; private set; }
        public string Failure { get; private set; } = "none";
        private const uint MainBase = 0x438000;
        private const uint BodyLimit = 3700064;
        private readonly IMachine machine;
        private readonly CortexM cpu;
        private readonly MappedMemory main;
        private readonly BlackwallMemoryStartup power;
        private readonly uint destination;
        private readonly byte[] expected;
        private readonly int interruptAfterBytes;
        private byte[] pending;
        private ulong lastStart;
        private ulong lastEnd;
    }
}
