namespace Antmicro.Renode.Peripherals.Miscellaneous
{
    using System;
    using System.Collections.Generic;
    using System.Linq;
    using Antmicro.Renode.Core;
    using Antmicro.Renode.Time;

    // A fixture for an initialized or cold-start virtual controller. IOM transaction
    // completion and GPIO149 chip-select release are distinct boundaries.
    public sealed class FaceclawTransportPeer : IBlackwallReceiveSpiPeer, IBlackwallEm9305Reset
    {
        private const int Capacity = 32;
        private const uint ReadyPin = 1u << 21;
        private enum Phase { Idle, Header, Payload, Transferring, AwaitRelease }

        public FaceclawTransportPeer(IMachine machine, bool coldStart = false, int failedOpcode = 0,
            bool externalController = false, bool assembleFixtureAcl = false)
        {
            this.machine = machine;
            this.coldStart = coldStart;
            this.failedOpcode = failedOpcode;
            this.externalController = externalController;
            this.assembleFixtureAcl = assembleFixtureAcl;
        }

        public void Attach(BlackwallGpioOutputLatch output)
        {
            output.OutputWritten += (pin, high) => {
                if (pin == 149) SetChipSelect(high);
                if (coldStart && pin == 93) SetReset(high);
            };
        }

        public void Bind(BlackwallG2StartupFixture owner)
        {
            if (board != null) throw new InvalidOperationException("Peer already bound");
            board = owner;
        }

        public void Queue(string hex)
        {
            if (hex.Length == 0 || hex.Length > Capacity * 2 || hex.Length % 2 != 0)
                throw new ArgumentException("Unsupported radio ingress length");
            var packet = Parse(hex);
            if (coldStart && !Advertising && !Connected)
                throw new InvalidOperationException("Controller is neither advertising nor connected");
            QueuePacket(packet);
            if (coldStart && Advertising && packet.Length == 22 && packet[0] == 4
                && packet[1] == 0x3e && packet[3] == 1 && packet[4] == 0)
            {
                Advertising = false;
                Connected = true;
            }
        }

        public bool CanQueueExternal => externalController && phase == Phase.Idle && csHigh && incoming == null;

        public void QueueWithReadFaults(string hex, int badHeaders, int emptyHeaders, bool readyLost)
        {
            Queue(hex);
            this.badHeaders = badHeaders;
            this.emptyHeaders = emptyHeaders;
            this.readyLost = readyLost;
        }

        public void QueueExternal(string hex)
        {
            if (!CanQueueExternal || hex.Length == 0 || hex.Length > 510 || hex.Length % 2 != 0)
                throw new ArgumentException("External HCI packet exceeds the SPI ingress boundary");
            QueuePacket(Parse(hex));
        }

        public string TakeOutbound() => outbound.Count == 0 ? "" : outbound.Dequeue();

        private static byte[] Parse(string hex) => Enumerable.Range(0, hex.Length / 2)
            .Select(i => Convert.ToByte(hex.Substring(i * 2, 2), 16)).ToArray();

        private void QueuePacket(byte[] packet)
        {
            if (phase != Phase.Idle || !csHigh || incoming != null
                || !board.GpioConfig.Values.TryGetValue(0x400101d4, out var config) || config != 0x93
                || (board.GpioInterrupts.EnableWords[3] & ReadyPin) == 0)
                throw new InvalidOperationException("Radio ingress requires idle CS and configured IRQ");
            if (packet.Length == 0 || packet.Length > (externalController ? 255 : Capacity))
                throw new ArgumentException("Unsupported radio ingress length");
            incoming = packet;
            SetReady(true);
        }

        private ulong Now()
        {
            if (machine.SystemBus.TryGetCurrentCPU(out var cpu)) cpu.SyncTime();
            return machine.ElapsedVirtualTime.TimeElapsed.Ticks / (TimeInterval.TicksPerMillisecond / 1000);
        }

        private void SetReset(bool high)
        {
            if (!high)
            {
                if (ResetAsserted || commands.Count != 0)
                    throw new InvalidOperationException("Unexpected second radio reset");
                ResetAsserted = true;
                resetAt = Now();
                return;
            }
            if (!ResetAsserted || ResetMicroseconds != 0)
                throw new InvalidOperationException("Unexpected radio reset release");
            ResetMicroseconds = Now() - resetAt;
            if (ResetMicroseconds >= 1) QueuePacket(new byte[] {4, 0xff, 1, 1});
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
            if (phase == Phase.Payload && incoming != null && (badHeaders > 0 || emptyHeaders > 0 || readyLost))
            {
                phase = Phase.Idle;
                if (badHeaders > 0) badHeaders--;
                else if (emptyHeaders > 0) emptyHeaders--;
                else
                {
                    incoming = null;
                    readyLost = false;
                    SetReady(false);
                }
                return;
            }
            if (phase != Phase.AwaitRelease)
                throw new InvalidOperationException("CS released before payload completion");
            phase = Phase.Idle;
            if (incoming != null)
            {
                incoming = null;
                Received++;
                SetReady(false);
                return;
            }
            if (coldStart && acl.Count == 0 && (command.Count != 0 || written[0] == 1))
            {
                AcceptCommandChunk();
                return;
            }
            if (externalController || assembleFixtureAcl)
            {
                acl.AddRange(written);
                if (acl.Count < 5 || acl[0] != 2)
                    throw new InvalidOperationException("Invalid outbound HCI ACL header");
                int length = 5 + (acl[3] | acl[4] << 8);
                if (length > 255 || acl.Count > length)
                    throw new InvalidOperationException("Outbound HCI ACL length mismatch");
                if (acl.Count < length) return;
                Outgoing = Hex(acl);
                if (externalController) outbound.Enqueue(Outgoing);
                acl.Clear();
            }
            else if (coldStart && !Connected)
                throw new InvalidOperationException("Host ACL sent without virtual connection");
            else
                Outgoing = Hex(written);
            if (Outgoing.Length == 42 && Outgoing.Substring(14, 6) == "050012")
            {
                LastFastRequest = Outgoing;
                FastRequests++;
            }
            GpuCompletionAtWrite = board.GpuCommandDevice.CompletedId;
            Sent++;
        }

        private void AcceptCommandChunk()
        {
            if (ResetMicroseconds == 0 || (!externalController && commands.Count >= StartupOpcodes.Length))
                throw new InvalidOperationException("HCI setup command out of sequence");
            command.AddRange(written);
            if (command.Count < 4 || command.Count > command[3] + 4)
                throw new InvalidOperationException("HCI command length mismatch");
            if (command.Count < command[3] + 4) return;
            if (externalController)
            {
                outbound.Enqueue(Hex(command));
                command.Clear();
                return;
            }
            int opcode = command[1] | command[2] << 8;
            if (command[0] != 1 || opcode != StartupOpcodes[commands.Count])
                throw new InvalidOperationException("Unexpected HCI setup opcode");
            byte status = opcode == failedOpcode ? (byte)0x0c : (byte)0;
            commands.Add(Hex(command));
            command.Clear();
            Advertising = status == 0 && opcode == 0x200a;
            QueuePacket(new byte[] {4, 0x0e, 4, 1, (byte)opcode, (byte)(opcode >> 8), status});
        }

        public bool TryRead(ulong address, uint configuration, out uint value)
        {
            bool postHeaderLost = !csHigh && phase == Phase.Payload && readyLost && badHeaders == 0 && emptyHeaders == 0;
            value = !postHeaderLost && (incoming != null || !csHigh && phase == Phase.Payload) ? ReadyPin : 0;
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
            if (!externalController) transmitted.Add(value);
            int index = position++;
            if (phase == Phase.Header)
                return index == 0 ? (badHeaders > 0 ? (byte)0x80 : (byte)0xc0)
                    : (byte)(incoming == null ? Capacity : emptyHeaders > 0 ? 0 : incoming.Length);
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
            ResetAsserted = Advertising = Connected = false;
            ResetMicroseconds = resetAt = 0;
            commands.Clear();
            outbound.Clear();
            acl.Clear();
            command.Clear();
            csHigh = false;
            incoming = null;
            badHeaders = emptyHeaders = 0;
            readyLost = false;
            count = position = Finished = Received = Sent = 0;
            GpuCompletionAtWrite = 0;
            Outgoing = "";
            LastFastRequest = "";
            FastRequests = 0;
            written.Clear();
            transmitted.Clear();
        }

        private readonly bool assembleFixtureAcl;
        private int badHeaders, emptyHeaders;
        private bool readyLost;

        private static string Hex(IEnumerable<byte> data) => string.Concat(data.Select(b => b.ToString("x2")));

        public string Commands => string.Join(",", commands);
        public bool ResetAsserted { get; private set; }
        public ulong ResetMicroseconds { get; private set; }
        public bool Advertising { get; private set; }
        public bool Connected { get; private set; }
        public string Transmitted => Hex(transmitted);
        public string Outgoing { get; private set; } = "";
        public string LastFastRequest { get; private set; } = "";
        public int FastRequests { get; private set; }
        public int Finished { get; private set; }
        public int Received { get; private set; }
        public int Sent { get; private set; }
        public uint GpuCompletionAtWrite { get; private set; }
        private static readonly int[] StartupOpcodes = {0x0c03, 0x0c01, 0x2001, 0x2006, 0x2008, 0x200a};
        private readonly IMachine machine;
        private readonly bool coldStart;
        private readonly int failedOpcode;
        private readonly bool externalController;
        private readonly Queue<string> outbound = new Queue<string>();
        private readonly List<byte> acl = new List<byte>();
        private ulong resetAt;
        private readonly List<byte> command = new List<byte>();
        private readonly List<string> commands = new List<string>();
        private readonly List<byte> written = new List<byte>();
        private readonly List<byte> transmitted = new List<byte>();
        private BlackwallG2StartupFixture board;
        private byte[] incoming;
        private Phase phase;
        private bool csHigh;
        private int count, position;
    }
}
