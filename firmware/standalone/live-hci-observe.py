"""Run inside Renode. Forward H4 between the SPI model and localhost Netsim."""
import json
import clr
clr.AddReference("System.Net.Sockets")
from System import Array, Byte
from System.Diagnostics import Stopwatch
from System.Net.Sockets import TcpClient
from System.Threading import Thread


def from_hex(value):
    return [int(value[i:i + 2], 16) for i in range(0, len(value), 2)]


def to_hex(values):
    return "".join("%02x" % value for value in values)


def write_h4(stream, values):
    data = Array[Byte](values)
    stream.Write(data, 0, data.Length)


def packet_length(data):
    if data[0] == 4:
        return 3 + data[2] if len(data) >= 3 else None
    if data[0] == 2:
        return 5 + data[3] + (data[4] << 8) if len(data) >= 5 else None
    raise ValueError("Unexpected controller H4 packet type %d" % data[0])


class HciLink(object):
    def __init__(self, name, machine):
        self.machine = machine
        self.machine = machine
        self.observer = Observation(machine)
        self.name = name
        self.bond_rom = machine["sysbus.bond_rom"] if BOND_MRAM else None
        self.bond_writes = 0
        self.bond_store = (0, 0, 0)
        self.controller = TcpClient("127.0.0.1", LIVE_HCI_PORT)
        self.controller.NoDelay = True
        self.stream = self.controller.GetStream()
        self.stream.ReadTimeout = 2000
        self.inbox = []
        self.buffer = Array.CreateInstance(Byte, 1024)
        self.last_state = None
        self.read_address = False
        self.address = None
        self.handle = 0
        self.capture_id = 0
        self.capture_offset = 0
        self.recording = True
        self.scene_rows = 0
        self.gpu_epochs = 0
        self.reboot_pending = False
        self.last_battery = None
        self.accessory_handle = 0
        self.delay_present_ack = RIGHT_PRESENT_ACK_DELAY_MS if name == "right" else 0
        self.delayed_ack = None
        self.mic_train = None

    def trace(self, tag, value):
        if self.recording:
            print("FACECLAW_HCI_%s %s %s" % (tag, self.name, value))

    def report_stack(self, phase):
        if not STACK_BOUNDS:
            return
        lower, upper = STACK_BOUNDS
        memory = self.observer.bus.ReadBytes(lower, upper - lower, True)
        untouched = 0
        while untouched < len(memory):
            if tuple(int(memory[untouched + i]) for i in range(4)) != (0x5a, 0xa5, 0x5a, 0xa5):
                break
            untouched += 4
        self.trace("STACK", json.dumps({"phase": phase, "available_bytes": upper - lower,
                                         "used_bytes": upper - lower - untouched}, sort_keys=True))

    def receive(self):
        while self.controller.Available > 0 and len(self.inbox) < 65536:
            count = self.stream.Read(self.buffer, 0, min(self.buffer.Length, self.controller.Available))
            if count == 0:
                raise IOError("Controller socket closed")
            self.inbox.extend(int(self.buffer[i]) for i in range(count))
        # SPI may be idle while the guest is still applying a record and
        # owes a controller write. Hold the next RX packet until it can read.
        if (self.inbox and self.observer.peer.CanQueueExternal
                and self.observer.bus.ReadDoubleWord(INGRESS_READY)):
            length = packet_length(self.inbox)
            if length is not None and len(self.inbox) >= length:
                packet = to_hex(self.inbox[:length])
                del self.inbox[:length]
                sensitive = CORDIO_SESSION and (packet.startswith(("040e14011720", "040e0c011820"))
                                                or (packet.startswith("02") and packet[14:20] == "060008"))
                self.trace("RX", packet[:14] + " [crypto bytes omitted]" if sensitive else packet)
                phone_disconnected = (packet.startswith("04050400")
                                      and from_hex(packet)[4:6] == [self.handle & 255, self.handle >> 8])
                if phone_disconnected and self.delayed_ack:
                    self.trace("PRESENT_ACK_DISCARDED", str(self.delayed_ack[1]))
                    self.delayed_ack = None
                if phone_disconnected and SCENE_ROWS:
                    self.trace("DISCONNECTED", json.dumps(
                        {"rows": self.scene_rows, "captures": self.capture_id}, sort_keys=True))
                if self.reboot_pending and phone_disconnected:
                    self.reboot_pending = False
                    self.report_stack("before_reset")
                    self.machine.Reset()
                    self.observer.cpu.VectorTableOffset = 0x438000
                    self.capture_offset = self.capture_id
                    self.last_state = None
                    self.gpu_epochs = 0
                    self.read_address = False
                    self.trace("REBOOT", str(self.handle))
                    return
                if packet.startswith("040e0a01091000"):
                    address = from_hex(packet)[7:]
                    address = ":".join("%02X" % byte for byte in reversed(address))
                    if self.address and self.address != address:
                        raise ValueError("Virtual controller address changed after reset")
                    self.address = address
                    self.trace("ADDRESS", address)
                if not packet.startswith("040e0a01091000") or PAIR_DISCOVERY:
                    self.observer.peer.QueueExternal(packet)

    def update_battery(self):
        path = OUTPUT + "/battery-" + self.name
        if not File.Exists(path):
            return
        sample = int(File.ReadAllText(path).strip(), 16)
        if sample != self.last_battery:
            self.observer.bus.WriteDoubleWord(BATTERY_SAMPLE, sample)
            self.last_battery = sample
            self.trace("BATTERY_FIXTURE", "%05x" % sample)

    def update_accessory_target(self):
        path = OUTPUT + "/accessory-target"
        bus = self.observer.bus
        if not File.Exists(path) or bus.ReadDoubleWord(ACCESSORY_TARGET + 4) or self.accessory_handle:
            return
        wire = File.ReadAllText(path).strip()
        if wire.startswith("ring:"):
            ring_id = from_hex(wire[5:])
            if len(ring_id) != 3:
                raise ValueError("Expected three-byte R1 ID")
            bus.WriteDoubleWord(ACCESSORY_TARGET, sum(byte << (8 * i) for i, byte in enumerate(ring_id)))
            bus.WriteDoubleWord(ACCESSORY_TARGET + 4, 0x40000000)
            File.Delete(path)
            self.trace("ACCESSORY_SCAN", "R1 " + wire[5:])
            return
        address = from_hex(wire)
        if len(address) != 6:
            raise ValueError("Expected a six-byte accessory address")
        bus.WriteDoubleWord(ACCESSORY_TARGET, sum(byte << (8 * i) for i, byte in enumerate(address[:4])))
        bus.WriteDoubleWord(ACCESSORY_TARGET + 4, 0x80000000 | address[4] | (address[5] << 8))
        File.Delete(path)
        self.trace("ACCESSORY_TARGET", wire)

    def update_input_sample(self):
        path = OUTPUT + "/input-sample-" + self.name
        if not File.Exists(path) or self.observer.bus.ReadDoubleWord(INPUT_SAMPLE):
            return
        record = int(File.ReadAllText(path).strip(), 16)
        if not 0x10000 <= record <= 0x6ffff:
            raise ValueError("Input fixture requires a kind and sample")
        File.Delete(path)
        self.observer.bus.WriteDoubleWord(INPUT_SAMPLE, record)
        self.trace("INPUT_SAMPLE", "%05x" % record)

    def read_mic_train(self):
        path = OUTPUT + "/mic-train-" + self.name
        if not File.Exists(path):
            return
        if self.mic_train is not None:
            raise ValueError("Overlapping microphone trains")
        count, interval, wire = File.ReadAllText(path).split()
        count, interval = int(count), int(interval)
        if not (1 <= count <= 200 and 20 <= interval <= 500 and len(wire) == 400):
            raise ValueError("Expected a bounded five-frame LC3 train")
        File.Delete(path)
        now = Stopwatch.GetTimestamp()
        self.mic_train = (count, interval * Stopwatch.Frequency // 1000, wire, 0, now)

    def update_microphone(self):
        path = OUTPUT + "/mic-input-" + self.name
        if self.observer.bus.ReadDoubleWord(MIC_INPUT):
            return
        now = Stopwatch.GetTimestamp()
        if self.mic_train is not None:
            count, interval, wire, index, target = self.mic_train
            if now < target:
                return
            self.trace("MIC_IN_TIME", "%d %d %d" % (index, target, now))
            self.mic_train = ((count, interval, wire, index + 1, target + interval)
                              if index + 1 < count else None)
        elif File.Exists(path):
            wire = File.ReadAllText(path).strip()
            File.Delete(path)
        else:
            return
        audio = from_hex(wire)
        mixed = len(audio) == 200
        if not mixed and (not audio or len(audio) > 40 or len(audio) % 2):
            raise ValueError("Expected aligned PCM or five 40-byte LC3 frames")
        for offset in range(0, len(audio), 4):
            word = sum(byte << (8 * index) for index, byte in enumerate(audio[offset:offset + 4]))
            self.observer.bus.WriteDoubleWord(MIC_INPUT + 4 + offset, word)
        self.observer.bus.WriteDoubleWord(MIC_INPUT, len(audio))
        self.trace("MIC_LC3" if mixed else "MIC_PCM", wire)

    def update_touch_gpio(self):
        path = OUTPUT + "/touch-gpio-" + self.name
        if not File.Exists(path):
            return
        peer = self.machine["sysbus.iom5.iom5_register_probe"]
        gpio = self.observer.gpio
        configured = self.observer.bus.ReadDoubleWord(0x4001006c) == 0x53
        wire = File.ReadAllText(path).strip()
        if wire == "initial":
            if peer.EventFramesCompleted:
                raise ValueError("Initial IOM5 frame was already read")
        else:
            raw = from_hex(wire)
            if len(raw) != 16:
                raise ValueError("Expected a 16-byte IOM5 frame")
            if not peer.TryLoadEventFrame(Array[Byte](raw)):
                return
        if not gpio.TrySetPin27(False, configured) or not gpio.TrySetPin27(True, configured):
            raise ValueError("GPIO27 fixture edge rejected")
        File.Delete(path)
        self.trace("TOUCH_GPIO", wire)

    def update_ring_input(self):
        path = OUTPUT + "/ring-input-" + self.name
        if not File.Exists(path) or self.observer.bus.ReadDoubleWord(RING_INPUT):
            return
        wire = File.ReadAllText(path).strip()
        raw = from_hex(wire)
        if len(raw) != 11 or not any(raw[:4]):
            raise ValueError("Ring input fixture requires one 11-byte record")
        words = [raw[:4], raw[4:7], raw[7:]]
        for index in (1, 2, 0):
            word = sum(byte << (8 * i) for i, byte in enumerate(words[index]))
            self.observer.bus.WriteDoubleWord(RING_INPUT + 4 * index, word)
        File.Delete(path)
        self.trace("RING_INPUT", wire)

    def forward_input_uart(self, peer):
        tx = self.observer.owner.Uarts[0].TxBytes
        if not tx.Count:
            return
        receiver = peer.observer.owner
        count = min(int(tx.Count), 32 - int(receiver.Uarts[0].RxPending))
        if not count:
            return
        data = [int(tx[index]) for index in range(count)]
        if receiver.Uarts[0].TryReceive(Array[Byte](data), receiver.UartPowers[0].Phase == "on"):
            tx.RemoveRange(0, count)
            self.trace("INPUT_UART", "".join("%02x" % byte for byte in data))

    def transmit(self, elapsed_ms):
        if self.delayed_ack and elapsed_ms >= self.delayed_ack[0]:
            _, message_id, packet = self.delayed_ack
            self.delayed_ack = None
            write_h4(self.stream, packet)
            self.trace("PRESENT_ACK_RELEASED", "%d %d" % (message_id, elapsed_ms))
        while True:
            outgoing = str(self.observer.peer.TakeOutbound())
            if not outgoing:
                break
            sensitive = CORDIO_SESSION and outgoing.startswith(("011a2012", "0119201c", "01172020", "01272027"))
            self.trace("TX", outgoing[:8] + " [crypto bytes omitted]" if sensitive else outgoing)
            packet = from_hex(outgoing)
            # H4 ACL, ATT notification, TPL image receipt, ACK for right lens,
            # one decoded byte, CRC16 of PRESENT (0x1c).
            if (self.delay_present_ack and len(packet) == 31 and packet[0] == 2
                    and packet[9:14] == [0x1b, 0x45, 0, 0xaa, 0x12]
                    and packet[18:21] == [0xf0, 0, 1]
                    and packet[24:29] == [2, 1, 0, 0x4d, 0x32]):
                message_id = packet[21]
                release_ms = elapsed_ms + self.delay_present_ack
                self.delayed_ack = (release_ms, message_id, packet)
                self.delay_present_ack = 0
                self.trace("PRESENT_ACK_DELAYED", "%d %d %d" % (message_id, elapsed_ms, release_ms))
            else:
                write_h4(self.stream, packet)
                if len(packet) == 217 and packet[9:12] == [0x1b, 0x4a, 0]:
                    self.trace("MIC_TX_TIME", "%d %d" % (packet[-1], Stopwatch.GetTimestamp()))
        state = self.observer.capture()
        guest = state["guest"]
        self.handle = guest[2]
        if ACCESSORY_HANDLE:
            handle = int(self.observer.bus.ReadDoubleWord(ACCESSORY_HANDLE))
            if handle != self.accessory_handle:
                self.accessory_handle = handle
                self.trace("ACCESSORY_HANDLE", str(handle))
        self.scene_rows = int(self.observer.bus.ReadDoubleWord(SCENE_ROWS)) if SCENE_ROWS else 0
        capture = self.capture_offset + state["frames"]
        if guest[4] and capture > self.capture_id:
            self.capture_id = capture
            filename = "%s-frame-%d.raw" % (self.name, self.capture_id) if self.recording else "%s-live.raw" % self.name
            path = OUTPUT + "/" + filename
            File.WriteAllBytes(path, self.observer.gpu.ScreenFrameBytes)
            self.trace("FRAME", str(self.capture_id))
            self.trace("FRAME_TIME", "%d %d" % (self.capture_id, Stopwatch.GetTimestamp()))
        epochs = int(self.observer.gpu.Epochs)
        if epochs != self.gpu_epochs:
            self.gpu_epochs = epochs
            self.trace("RING_REUSE", str(epochs))
        if guest[0] and not PAIR_DISCOVERY and not self.read_address:
            write_h4(self.stream, [1, 9, 0x10, 0])
            self.read_address = True
        signature = (guest[0], guest[2], guest[4], guest[5], guest[6], state["subscribed"], state["controls"],
                     state.get("cordio"), state.get("crypto"))
        if signature != self.last_state:
            self.trace("STATE", json.dumps(state, sort_keys=True))
            self.last_state = signature
        if state["blocked_mmio"] or state["fault_exception"] or any(state["architectural_faults"]) \
                or state["gpu_fault"] or state["halted"] or guest[6]:
            raise ValueError("Standalone failure during HCI bridge run")


def disconnect(link):
    command = [1, 6, 4, 3, link.handle & 255, link.handle >> 8, 0x13]
    link.trace("CONTROL", to_hex(command))
    write_h4(link.stream, command)


def run_live():
    links = []
    addresses_written = False
    disconnect_sent = False
    midframe_disconnects = set()
    clock = Stopwatch.StartNew()
    try:
        for name, machine in zip(("right", "left"), emulation.Machines):
            links.append(HciLink(name, machine))
        if len(links) != 2:
            raise ValueError("Live HCI requires two virtual temples")

        print("FACECLAW_HCI_TICK_FREQUENCY %d" % Stopwatch.Frequency)
        recording = True
        while ((LIVE_SECONDS == 0 or clock.ElapsedMilliseconds < LIVE_SECONDS * 1000)
               and not File.Exists(OUTPUT + "/stop")):
            if recording and File.Exists(OUTPUT + "/proof-complete"):
                recording = False
                for link in links:
                    link.recording = False
            for link in links:
                if BATTERY_SAMPLE and link.handle:
                    link.update_battery()
                link.receive()
                if MIC_INPUT and link.handle:
                    link.read_mic_train()
                # A queued controller packet owns the SPI peer until the guest drains it.
                if (INPUT_SAMPLE and link.handle and not link.inbox
                        and link.observer.peer.CanQueueExternal):
                    if ACCESSORY_TARGET and link.name == "right":
                        link.update_accessory_target()
                    link.update_input_sample()
                    link.update_ring_input()
                    link.update_microphone()
                    if TOUCH_SYMBOLS:
                        link.update_touch_gpio()
            if INPUT_SAMPLE:
                links[0].forward_input_uart(links[1])
                links[1].forward_input_uart(links[0])
            emulation.RunFor(TimeInterval.FromMilliseconds(2))
            for link in links:
                link.transmit(clock.ElapsedMilliseconds)
                if link.bond_rom is not None and link.bond_rom.Writes != link.bond_writes:
                    link.bond_writes = link.bond_rom.Writes
                    link.trace("BOND_MRAM_WRITES", str(link.bond_writes))
                if BOND_REPORT:
                    fields = ("committed", "failed", "unchanged")
                    store = tuple(int(link.observer.bus.ReadDoubleWord(BOND_REPORT + 4 * i))
                                  for i in range(len(fields)))
                    if store != link.bond_store:
                        link.bond_store = store
                        link.trace("BOND_STORE", json.dumps(dict(zip(fields, store)), sort_keys=True))
            if not addresses_written and all(link.address for link in links):
                File.WriteAllText(OUTPUT + "/addresses.json",
                                  json.dumps({link.name: link.address for link in links}, sort_keys=True))
                addresses_written = True
            if not disconnect_sent and all(link.handle for link in links) and File.Exists(OUTPUT + "/disconnect"):
                for link in links:
                    disconnect(link)
                disconnect_sent = True
            for link in links:
                reboot_marker = OUTPUT + "/reboot-" + link.name
                forget_marker = OUTPUT + "/forget-bond-" + link.name
                if BOND_FIXTURE and File.Exists(forget_marker):
                    File.Delete(forget_marker)
                    link.observer.bus.WriteDoubleWord(BOND_ADDRESS, 0)
                    link.observer.bus.WriteDoubleWord(BOND_ADDRESS + 64, 0)
                    File.WriteAllText(reboot_marker, "")
                if BOND_FIXTURE and not link.handle and File.Exists(reboot_marker):
                    File.Delete(reboot_marker)
                    link.report_stack("before_reset")
                    link.machine.Reset()
                    link.observer.cpu.VectorTableOffset = 0x438000
                    link.last_state = None
                    link.read_address = False
                    link.trace("REBOOT", "idle")
                if link.handle and not link.reboot_pending and File.Exists(reboot_marker):
                    File.Delete(reboot_marker)
                    link.reboot_pending = True
                    disconnect(link)
                if (link.name not in midframe_disconnects and link.handle
                        and 0 < link.scene_rows < 288 and File.Exists(OUTPUT + "/drop-" + link.name)):
                    link.trace("MIDFRAME_DROP", json.dumps(
                        {"rows": link.scene_rows, "captures": link.capture_id}, sort_keys=True))
                    disconnect(link)
                    midframe_disconnects.add(link.name)
            Thread.Sleep(1)
    finally:
        for link in links:
            try:
                link.report_stack("end_of_run")
            finally:
                link.controller.Close()


run_live()
