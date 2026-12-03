import json
from System.IO import File
from Antmicro.Renode.Core import EmulationManager
from Antmicro.Renode.Time import TimeInterval

emulation = EmulationManager.Instance.CurrentEmulation


class Observation(object):
    def __init__(self, machine):
        self.bus = machine.SystemBus
        self.cpu = machine["sysbus.cpu"]
        self.owner = machine["sysbus.guard"]
        self.iom = machine["sysbus.iom6"]
        self.peer = self.iom.SpiWordTransfer.Peer
        self.gpio = self.owner.GpioInterrupts
        self.gpu = self.owner.GpuCommandDevice
        self.peer.Bind(self.owner)

    def capture(self):
        result = dict(
            guest=[int(self.bus.ReadDoubleWord(REPORT + 4 * index)) for index in range(7)],
            edges=int(self.gpio.RisingEdges),
            irq_pending=bool(self.gpio.Pending117),
            received=int(self.peer.Received),
            sent=int(self.peer.Sent),
            spi_exchanges=int(self.peer.Finished),
            iom_commands=int(self.iom.Commands),
            wire_output="" if CORDIO_SESSION else str(self.peer.Outgoing),
            gpu_completion_at_write=int(self.peer.GpuCompletionAtWrite),
            frames=int(self.gpu.ScreenCaptures),
            completions=int(self.gpu.CompletionEvents),
            gpu_rejections=int(self.gpu.Rejections),
            gpu_fault=str(self.gpu.Fault),
            blocked_mmio=int(self.owner.AccessCount + self.iom.AccessCount),
            size=[int(self.gpu.FrameWidth), int(self.gpu.FrameHeight)],
            fault_exception=int(self.bus.ReadDoubleWord(BOOT_REPORT + 12)),
            architectural_faults=[int(self.bus.ReadDoubleWord(addr)) for addr in (0xe000ed28, 0xe000ed2c)],
            halted=bool(self.cpu.IsHalted),
        )
        if COLD_START:
            result.update(
                reset_us=int(self.peer.ResetMicroseconds),
                hci_setup=str(self.peer.Commands).split(",") if self.peer.Commands else [],
                advertising=bool(self.peer.Advertising),
                connected=bool(self.peer.Connected),
                startup_step=int(self.bus.ReadDoubleWord(STARTUP_STEP)),
                subscribed=bool(self.bus.ReadByte(SUBSCRIBED)),
            )
        if FAST_LINK_REQUEST:
            result.update(fast_requests=int(self.peer.FastRequests), fast_request=str(self.peer.LastFastRequest))
        if LIVE_HCI_PORT:
            names = ("settings_reads", "framebuffer_acquires", "framebuffer_releases",
                     "wake_acquires", "wake_releases", "framebuffer_active", "wake_active")
            result["controls"] = {name: int(self.bus.ReadDoubleWord(CONTROL_STATE + 4 * index))
                                  for index, name in enumerate(names)}
        if CORDIO_REPORT:
            names = ("timer_callbacks", "queued_requests", "sent_requests", "finished_requests", "pairing_timeouts")
            result["cordio"] = {name: int(self.bus.ReadDoubleWord(CORDIO_REPORT + 4 * index))
                                for index, name in enumerate(names)}
        if CRYPTO_REPORT:
            names = ("random_completions", "random_received", "aes_verified", "cmac_verified", "p256_verified")
            result["crypto"] = {name: int(self.bus.ReadDoubleWord(CRYPTO_REPORT + 4 * index))
                                for index, name in enumerate(names)}
        return result


def run():
    observation = Observation(monitor.Machine)
    records = {}
    emulation.RunFor(TimeInterval.FromMilliseconds(10))
    records["initial"] = observation.capture()
    for name, wire in INPUTS:
        if records["initial"]["guest"][0] != 1 or observation.cpu.IsHalted:
            break
        if HCI_READ_RETRY and name == "ready_lost":
            observation.peer.QueueWithReadFaults(wire, 0, 0, True)
        elif HCI_READ_RETRY and name == "connected":
            observation.peer.QueueWithReadFaults(wire, 1, 1, False)
        else:
            observation.peer.Queue(wire)
        emulation.RunFor(TimeInterval.FromMilliseconds(10))
        records[name] = observation.capture()
    if observation.gpu.ScreenCaptures:
        File.WriteAllBytes(OUTPUT + "/present.raw", observation.gpu.ScreenFrameBytes)
    return records


if not LIVE_HCI_PORT:
    print("FACECLAW_TRANSPORT " + json.dumps(run()))

if TOUCH_SYMBOLS and not LIVE_HCI_PORT:
    from System import Array, Byte

    machine = monitor.Machine
    touch_bus = machine.SystemBus
    touch_gpio = machine["sysbus.guard"].GpioInterrupts
    touch_peer = machine["sysbus.iom5.iom5_register_probe"]

    def frame_bytes(hex_text):
        return Array[Byte]([int(hex_text[i:i + 2], 16) for i in range(0, len(hex_text), 2)])

    cases = []
    for sample in (None, "020200003412cdab0180ffff5ac317e9",
                   "030800003412cdab0180ffff5ac317e9", "011002003412cdab0180ffff5ac317e9"):
        if sample is not None and not touch_peer.TryLoadEventFrame(frame_bytes(sample)):
            raise ValueError("IOM5 touch peer is still busy")
        configured = touch_bus.ReadDoubleWord(0x4001006c) == 0x53
        if not touch_gpio.TrySetPin27(False, configured):
            raise ValueError("GPIO27 falling edge rejected")
        emulation.RunFor(TimeInterval.FromMilliseconds(1))
        if not touch_gpio.TrySetPin27(True, configured):
            raise ValueError("GPIO27 release rejected")
        cases.append([int(touch_bus.ReadDoubleWord(TOUCH_SYMBOLS[name])) for name in
                      ("touch_frames_read", "touch_invalid_frames", "touch_last_result")]
                     + [int(touch_gpio.FallingEdges), int(touch_peer.EventReadChunks),
                        int(touch_peer.EventFrameReloads), bool(touch_gpio.Pending27)])
    print("FACECLAW_TOUCH " + json.dumps(cases))
