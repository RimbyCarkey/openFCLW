# Standalone Faceclaw handoff

Snapshot updated November 23, 2026 after virtual BLE session bring-up passed.

## Start here

- Work in the private [standalone firmware repo](https://github.com/OWNER/OPENFCLW) on `main`. The local checkout is `faceclaw-g2-firmware` in the `Project E.D.I.T.H` workspace. Use [RUNBOOK.md](RUNBOOK.md) for milestones that passed and [TOOLCHAIN.md](TOOLCHAIN.md) to reproduce the setup. Use this handoff for current state and open work. Update the runbook once an acceptance check passes.
- The goal is a Faceclaw-owned main application for **both G2 temples**, built independently of Even's stock application. Reuse the radio, audio, touch, and case firmware initially. Version our own application and make compatibility with the phone, bootloader, and peripheral firmware explicit.
- The private phone project is separate and currently working. Its local checkout is `faceclaw-0.9.1-update` on `neural-band`. Keep experimental on-glasses work here. The Q25 and the user's Neural Band are the available physical input path. Base Faceclaw parity is required for all inputs, with physical validation deferred for accessories the user lacks. See the [input matrix](firmware/standalone/README.md#input-parity-baseline).
- Use Blackwall as the primary emulator. g2emu is useful for live stock UI experiments. Its `2.3.2.14` recipe uses stock-specific hooks, and standalone and Faceclaw/44 need their own compatibility work. Do not count g2emu's failure to render /44 as evidence that the firmware cannot boot on the device.

## Last verified state

| Milestone | Result |
| --- | --- |
| `a8e7acd` standalone reset | Own Cortex-M55 vectors and startup. Two deterministic Blackwall main-reset runs with one SysTick interrupt and zero faults. |
| `bb03e4a` recovery bootloader handoff | Pinned patched bootloader starts the standalone image in Blackwall on a synthetic B0 trim1 board. The first attempt exposed inherited pending exception 48 (external IRQ 32). Startup now selects its own stack and clears inherited external interrupts before enabling SysTick. |
| `730445b` virtual recovery | Zeroed the first 16 application bytes. Silent control never entered main. The genuine bootloader and writer communicated over virtual UART, repaired that exact block through Blackwall's bounded MRAM model, and left bootloader bytes unchanged. Whole-image readback matched the known-good hash. A fresh process booted the recovered bytes with zero faults. |
| `5590ee3` display and wake | The optional display target issued its own commands to Blackwall's Nema model. It drew a 576 × 288 pattern, blanked it on a timer, ran zero instructions during a 30 ms quiet interval, and redrew the exact frame after one synthetic IRQ. Removing the IRQ failed the test. The minimal boot binary stayed byte-identical and the recovery test passed again. |
| Virtual display transport | The standalone host received a modeled LE connection event and a Faceclaw `PRESENT` over GPIO117 and IOM6 SPI. It drew the test scene and returned a single-lens acknowledgment accepted by the phone codec. Four invalid requests produced neither a frame nor an acknowledgment. |
| Virtual BLE cold start | The standalone host reset the modeled controller, completed six HCI setup commands, advertised the existing Faceclaw UUID, and processed a central fixture's ATT discovery, MTU exchange, and subscription. Removing the subscription blocked rendering. A controller refusal blocked the session. |

Evidence is in [evidence/](evidence/). The current minimal image SHA-256 is `7626eb420d0bf41fa8c2912fd0dce524ede1cbec4c9467f6611c02777d274f31`. The display variant SHA-256 is `17acededfe12a78ae00be7c914fd84fd596f17b9b9113241e074156ce46f4443`. The display variant uses 167,196 bytes of static RAM, including buffers. That figure is an emulator milestone allocation and gives no measure of RAM reclaimed from Even's framework.

## Rerun on the current workstation

From this checkout:

```bash
scratch=$(mktemp -d)
python3 firmware/standalone/smoke.py --output "$scratch/main"
python3 firmware/standalone/display-smoke.py --output "$scratch/display"
python3 firmware/standalone/transport-smoke.py --output "$scratch/transport"
python3 firmware/standalone/transport-smoke.py --cold-start --output "$scratch/ble"
```

Blackwall is the sibling `../blackwall` at commit `0f6c94fbbb7681b48faecfa8566e692f874e8dd4`. Native Renode 1.17.0 is at `../blackwall/.git/local/runtime/renode`. The guest build uses LLVM 23.1.5. A parallel run once hit a Renode temporary assembly collision. The main-reset and display runners now isolate their Renode temporary directories. Run the older recovery runners sequentially if investigating a similar host error.

The patched bootloader and writer are currently available under `/tmp/g2-revision-check.lmmpP7/boot/build/`. Temporary paths may disappear. For recovery, follow runbook milestones 2 and 3 using the pinned upstream patch commit `42e27e9c999a340e8b7af406b83a52dc56fcf926` and Even stock bundle `2.3.2.14`. Clang and llvm-objcopy 21.1.8 with LLD 23.1.5 and Python package `crc==7.1.0` reproduced these artifacts. LLVM 23 compilation of the patch failed its expected-image hash check. Keep proprietary firmware, raw dumps, and device backups in local storage. The repo contains only source, pins, scripts, and selected evidence.

## Next implementation

Start with **Faceclaw session startup and reconnect in Blackwall**. Compare the phone's `GlassesSessionCore.connectArm`, session negotiation, and `CfwTransport` encoder against the fixture. The passing cold-start target implements one GATT service, a 23-byte ATT MTU, one connection, and one uncompressed command. Bring up the phone's session prelude, then fragmented persistent-zlib records and reconnect with connection-scoped state reset. Test both temples independently before claiming phone-session parity. Pairing, encryption, real EM9305 timing and startup, physical Q25 connectivity, and case recovery remain separate checks. The cold-start target loads our application alone at the main vector. The patched Even recovery bootloader remains a separate tested path with the minimal image. [Pinned Faceclaw profiler](https://github.com/jimrandomh/faceclaw/tree/2e4dd01677783826c582bd539341d579a7332b4e)

Keep Neural Band paired to the Q25 for first hardware validation. Preserve the existing phone-side routes for touch controls, watches, and text input. Temple touch, R1, the glasses microphone and wake behavior, and the glasses-hosted keyboard bridge need transport or peripheral compatibility. Cover each baseline input with fixtures where physical hardware is unavailable and mark its physical status separately.

## Physical gates and open questions

- No standalone hardware flash or case recovery test has been run. The virtual repair modeled the ROM programming call for one 16-byte fixture. Physical case transport, actual MRAM writes, interrupted restore, and verification on both temples are open.
- Project Faceclaw/44 is based on Even stock `2.3.0.24`. The patch tool accepts the exact stock `2.3.2.14` bootloader and specifies case firmware `1.2.57`. We verified the two stock bundles had different bootloader bytes and identical case payloads. The actual resident bootloader and case version on the user's pair are unverified. The Faceclaw revision alone cannot establish compatibility. Prove known-good physical recovery on a development pair before relying on it for persistent standalone tests.
- Virtual display blanking means zero pixels in the modeled framebuffer. Panel output, GPU power-off, touch wake, and battery life are separate milestones. Longer-term, compare patched and standalone static RAM, peak heap, stacks, cache, and retained SRAM under the same workloads. Test wake-word standby separately from continuous audio streaming.
- A local Ollama installation has `qwen3.5:2b` and other sizes available on disk. The user permits its use. It has not been needed for milestone checks. Consider it for extracting signals from long non-sensitive logs. Verify any claims against the raw log, and keep acceptance decisions based on explicit emulator observations and hashes.
