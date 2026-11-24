namespace Antmicro.Renode.Peripherals.Miscellaneous
{
    using System;
    using System.Collections.Generic;
    using System.Linq;

    // A fixture for one already-initialized controller. IOM transaction
    // completion and GPIO149 chip-select release are distinct boundaries.
    public sealed class FaceclawTransportPeer : IBlackwallReceiveSpiPeer, IBlackwallEm9305Reset
    {
        private const int Capacity = 32;
        private const uint ReadyPin = 1u << 21;
        private enum Phase { Idle, Header, Payload, Transferring, AwaitRelease }

        public void Attach(BlackwallGpioOutputLatch output)
        {
            output.OutputWritten += (pin, high) => {
                if (pin == 149) SetChipSelect(high);
            };
        }

        public void Bind(BlackwallG2StartupFixture owner)
        {
            if (board != null) throw new InvalidOperationException("Peer already bound");
            board = owner;
        }

        public void Queue(string hex)
        {
            if (phase != Phase.Idle || !csHigh || incoming != null
                || !board.GpioConfig.Values.TryGetValue(0x400101d4, out var config) || config != 0x93
                || (board.GpioInterrupts.EnableWords[3] & ReadyPin) == 0)
                throw new InvalidOperationException("Radio ingress requires idle CS and configured IRQ");
            if (hex.Length < 2 || hex.Length > Capacity * 2 || hex.Length % 2 != 0)
                throw new ArgumentException("Unsupported radio ingress length");
            incoming = Enumerable.Range(0, hex.Length / 2)
                .Select(i => Convert.ToByte(hex.Substring(i * 2, 2), 16)).ToArray();
            SetReady(true);
        }

        private void SetReady(bool high)
        {
            if (!board.GpioInterrupts.TrySetPin117(high, true))
                throw new InvalidOperationException("Radio peer requires GPIO117");
        }

        private void SetChipSelect(bool high)
        {
            csHigh = high;
            if (!high || phase == Phase.Idle) return;
            if (phase != Phase.AwaitRelease)
                throw new InvalidOperationException("CS released before payload completion");
            if (incoming != null)
            {
                incoming = null;
                Received++;
                SetReady(false);
            }
            else
            {
                Outgoing = Hex(written);
                GpuCompletionAtWrite = board.GpuCommandDevice.CompletedId;
                Sent++;
            }
            phase = Phase.Idle;
        }

        public bool TryRead(ulong address, uint configuration, out uint value)
        {
            value = (incoming != null || !csHigh && phase == Phase.Payload) ? ReadyPin : 0;
            return address == 0x40010410 && configuration == 0x93;
        }

        public bool CanBegin(int length) => !csHigh && (phase == Phase.Idle && length == 2
            || phase == Phase.Payload && incoming == null && length > 0 && length <= Capacity);

        public void BeginTransaction(int length)
        {
            if (!CanBegin(length)) throw new InvalidOperationException("Unexpected SPI write");
            if (phase == Phase.Payload) written.Clear();
            Begin(length, phase == Phase.Idle ? Phase.Header : Phase.Transferring);
        }

        public bool CanReceive(int length) => !csHigh && phase == Phase.Payload
            && incoming != null && length == incoming.Length;

        public void BeginReceive(int length)
        {
            if (!CanReceive(length)) throw new InvalidOperationException("Unexpected SPI read");
            Begin(length, Phase.Transferring);
        }

        private void Begin(int length, Phase next)
        {
            position = 0;
            count = length;
            phase = next;
        }

        public bool CanExchange(uint word, int length)
        {
            if (csHigh || length < 1 || length > 4 || position + length > count) return false;
            if (phase == Phase.Header)
                return Enumerable.Range(0, length).All(i => (byte)(word >> (8 * i))
                    == (position + i == 0 ? incoming == null ? 0x42 : 0x81 : 0));
            return phase == Phase.Transferring && (incoming == null || word == 0);
        }

        public byte Transmit(byte value)
        {
            transmitted.Add(value);
            int index = position++;
            if (phase == Phase.Header)
                return index == 0 ? (byte)0xc0 : (byte)(incoming == null ? Capacity : incoming.Length);
            if (incoming != null) return incoming[index];
            written.Add(value);
            return 0;
        }

        public void FinishTransmission()
        {
            if (position != count || (phase != Phase.Header && phase != Phase.Transferring))
                throw new InvalidOperationException("Incomplete SPI exchange");
            phase = phase == Phase.Header ? Phase.Payload : Phase.AwaitRelease;
            Finished++;
        }

        public void AbortTransaction() => throw new InvalidOperationException("Unexpected SPI abort");

        public void Reset()
        {
            phase = Phase.Idle;
            csHigh = false;
            incoming = null;
            count = position = Finished = Received = Sent = 0;
            GpuCompletionAtWrite = 0;
            Outgoing = "";
            written.Clear();
            transmitted.Clear();
        }

        private static string Hex(IEnumerable<byte> data) => string.Concat(data.Select(b => b.ToString("x2")));

        public string Transmitted => Hex(transmitted);
        public string Outgoing { get; private set; } = "";
        public int Finished { get; private set; }
        public int Received { get; private set; }
        public int Sent { get; private set; }
        public uint GpuCompletionAtWrite { get; private set; }
        private readonly List<byte> written = new List<byte>();
        private readonly List<byte> transmitted = new List<byte>();
        private BlackwallG2StartupFixture board;
        private byte[] incoming;
        private Phase phase;
        private bool csHigh;
        private int count, position;
    }
}
