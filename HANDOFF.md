# Standalone Faceclaw handoff

Snapshot updated November 23, 2026 after encrypted Android pairing passed on both virtual temples.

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
| Android app startup and reconnect | API 37 Android running the fresh, unchanged custom APK connected to two Blackwall temples through Netsim. Firmware reassembled the actual fragmented prelude, and the app accepted its reply. Both links disconnected and returned to advertising, and the relaunched app repeated the startup exchange. |
| Android settings and leases | The unchanged APK accepted an empty settings response. Per-connection framebuffer acquire and wake release were observed on both temples before and after disconnect, with lease state cleared in between. Host checks covered malformed packets, renewals, release, and expiry. |
| Standalone compressed display | A separate Cortex-M55 target linked pinned open-source zlib and retained the deflate window across records. Blackwall verified a history-dependent record, rejection and reset, and a pixel-exact compressed `PRESENT`. |
| Android-generated display on both virtual temples | The lab APK composed each eye, sent compressed Faceclaw draw bands, and accepted both `PRESENT` acknowledgments. An independent decoder matched every captured pixel before and after disconnect. |
| Successive frames and single-temple recovery | The same Android process rendered two changing stereo frames, recovered automatically after the right link dropped with 96 rows staged, and rendered the original scene again. The left link stayed up. The independent decoder matched all six complete eye captures. |
| Long-running virtual display | The firmware reused the 4,096-word ring at frames 334, 667, and 1,000. All 1,024 completions had matching pixels and acknowledged interrupts. |
| Virtual JBD4010 panel transfer | Packed 576 × 288 L8 content into a 640 × 480 A4 plane and transferred it through Blackwall's MSPI0 queue. All three captures matched, including the blank frame. With DMA completion disabled, the firmware timed out without sending a panel commit. |
| Virtual panel selection and initialization | One binary validated board-selected JBD4010 and Hongshi A6N-G profiles, then sent three exact frames through each. Bad identity, failed setup, unknown mode, and stalled DMA each blocked frame completion. |
| Faceclaw/44 compatibility inventory | All 50 operations match across the two phone pins and g2flash. The lab recognizes its own display capability and preserves the patched firmware classification. The [compatibility inventory](docs/faceclaw-44-compatibility.md) identifies source reuse and remaining dependencies. |
| Long-running Android stereo display | Android delivered 340 consecutive pixel-exact stereo frames. Both command rings wrapped. Blanking, wake, and independent mid-frame recovery on each link passed in the same process. The runbook records timing and memory measurements and links to the independent pixel audit receipt. |
| Independent temple reboot | The right temple restarted with Faceclaw in the foreground and the left restarted with the app in the background. Each restored its BLE session and pixel-exact stereo output while the other link stayed connected. The lifecycle acceptance receipt also covers encrypted bond restoration. |
| Android discovery and pair identity | Normal onboarding discovered matching standalone temples as one selectable pair. Different advertised serials produced incomplete rows and saved neither address. |
| Modeled charging and wake | Android paused display traffic at a modeled 61% charging, rebuilt the session at 62% undocked, and restored stereo output, blanking, and wake. Physical telemetry and sleep remain open. |
| Android pairing initiation | Normal onboarding reached the Android consent UI and sent an SMP Pairing Request to each temple. The opt-in probe ended both exchanges before key exchange. |
| Cordio scheduling | The upstream WSF scheduler, timer, and responder request ran in both guests. Android returned a Secure Connections Pairing Request to each. |
| Cordio random and AES | Each guest consumed controller random bytes and verified an AES-128 result through Cordio. The separate Netsim capability check found both DHKey commands unsupported. |
| Guest-side P-256 and Cordio CMAC | Both guests passed public-point and shared-secret comparisons and rejected an invalid point. The upstream CMAC callback matched the known answer. |
| Encrypted Android pairing | Both virtual temples completed fresh Secure Connections with Android. Faceclaw received authentication acknowledgments after encryption and Android created both OS bonds. |
| Encrypted bond restoration | Both virtual temples restored Android's peer identity and LTK after reset and reconnected with encryption without fresh pairing. This uses test-only retained memory. |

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

To reproduce the patched bootloader and recovery writer, follow runbook milestones 2 and 3 using the pinned upstream patch commit `42e27e9c999a340e8b7af406b83a52dc56fcf926` and Even stock bundle `2.3.2.14`. Clang and llvm-objcopy 21.1.8 with LLD 23.1.5 and Python package `crc==7.1.0` reproduced these artifacts. LLVM 23 compilation of the patch failed its expected-image hash check. Keep proprietary firmware, raw dumps, and device backups in local storage. The repo contains only source, pins, scripts, and selected evidence.

## Forward roadmap

**Resume at milestone 18.** Milestone 17 passed in the Android and Blackwall lab. The table records known remaining work through a recovery-tested standalone release. Update it when testing uncovers new work or changes a dependency. Move completed evidence into the [runbook](RUNBOOK.md) only after the acceptance check passes. Track physical validation separately from virtual results.

Android and both virtual temples passed pairing, bilateral standalone capability agreement, encrypted reconnect after reset, stale-key rejection, and fresh pairing after Android bond removal. The [Milestone 17 acceptance entry](RUNBOOK.md#1710-standalone-session-and-device-lifecycle-acceptance) links the prior session, reboot, settings, battery, and wake evidence. The normal display runner still injects saved addresses. Physical bond storage and real PMIC telemetry remain open for hardware qualification. [OpenCFW dependency pins](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/main/third-party/README.md) · [Pinned Cordio responder source](https://github.com/packetcraft-inc/stacks/tree/3656312d6b73e2a2c1c8b33ee0385bc199dd97e6/ble-host/sources/stack/smp)

| Milestone | Pass condition |
| --- | --- |
| 17. Session and device lifecycle | Verify pairing, agreement between both temples' identities and capabilities, reconnect after either device reboots, and expected handling of stale bonds and interrupted sessions. Validate settings, sleep and wake controls, and battery and charging reporting against the Faceclaw interface. Confirm supported behavior with the phone app running in the foreground and background. |
| 18. Input parity in fixtures | Exercise the ordinary app entry points for temple touch, Neural Band, R1, phone controls, Wear OS and Apple Watch, Bluetooth keyboard and pointer, and glasses audio and context events where supported by the baseline. Match gestures, source tags, actions, wake, release, and reconnect to the pinned reference. Record fixture and physical coverage per device in the [input matrix](firmware/standalone/README.md#input-parity-baseline). |
| 19. Virtual recovery at application scale | Restore a complete known-good application after a corrupted or interrupted update. Verify the entire image by readback, confirm the recovery bootloader bytes are preserved, and boot the restored image. Exercise successful and interrupted recovery with both temple roles. |
| 20. Development-pair recovery | Before a persistent standalone install, establish a known stock baseline and record case and temple compatibility. With separately authorized hardware work, prove case recovery and application readback on one development temple at a time and confirm normal boot on both. Record the stock restoration route and what it restores. |
| 21. Physical standalone bring-up | After milestone 20, boot a temporary standalone image where the recovery interface supports it, then validate a reversible development install separately. Confirm board-mode provisioning, panel power-up and reset, physical orientation, blank and wake, charging, reconnect, and display on each temple before operating both together. |
| 22. Physical input qualification | Start with the Q25 and Neural Band. Verify gestures, wake, and reconnect through real Faceclaw app flows. Add temple touch, microphone and context events, and the other supported accessories as hardware becomes available. Publish which inputs passed on hardware and which have fixture coverage. |
| 23. Power, memory, and stability | Compare the patched and standalone builds under matched use. Measure frame latency, static and peak RAM, idle and display-on power, battery runtime, wake-word standby, and continuous microphone streaming separately. Verify sleep and wake between sessions and record the conditions behind any battery-life claim. |
| 24. Repeatable standalone release | Pin the builds and compatible components. Package a versioned application with checksums, documented install and restore steps, and a compatibility matrix. Demonstrate a complete install, normal use, update, and recovery on both development temples before calling it ready for wider use. |

Milestones 17–19 can proceed independently where dependencies allow. Physical bring-up depends on proven development-pair recovery. All hardware work remains subject to the planned operation being authorized separately.

## Workstation notes

Use the single-process Android runner from milestone 11. A successful run with `--keep-running` retains the workstation lock until the bridge exits. To shut down that session, create `radio/stop` under its output directory and close the read-only Android emulator. The earlier multi-process runs contributed to a workstation memory shortage. The capped reproduction failed inside Renode's redirected console input queue. Holding its input pipe open fixed that failure during the successful run. Use one process for both Android lab temples. If the lab is still running, check memory before starting a separate capped regression and run the regressions sequentially. Keep build artifacts and emulator preferences out of Git. The fresh APK used by the milestone is in the workspace `outputs` directory.

Keep Neural Band paired to the Q25 for first hardware validation. Preserve the existing phone-side routes for touch controls, watches, and text input. Temple touch, R1, the glasses microphone and wake behavior, and the glasses-hosted keyboard bridge need transport or peripheral compatibility. Cover each baseline input with fixtures where physical hardware is unavailable and mark its physical status separately.

## Physical gates and open questions

- No standalone hardware flash or case recovery test has been run. The virtual repair modeled the ROM programming call for one 16-byte fixture. Physical case transport, actual MRAM writes, interrupted restore, and verification on both temples are open.
- The project pair's charging case reported `1.2.57` over USB. The installed temple bootloaders are still unverified. As a future stock baseline, the WebFlasher catalog offers the complete Even `2.3.2.14` bundle over direct Bluetooth. Offline, its package SHA-256 `26b6067665a441b779c47f6b95427b8b4bb5f502aaf527466dadce628aeb00b2` matched the recovery project's pin and the upstream parser accepted its embedded bootloader by CRC and exact SHA-256. The case-USB main-application reinstall omits the bootloader. This establishes a candidate stock install route. Physical installation, readback, and recovery are untested. The verified local copy is in the workspace at `outputs/G2 Stock Firmware/Even G2 Stock 2.3.2.14.bin`, with an adjacent `SHA256SUMS`. [WebFlasher Bluetooth path](https://github.com/AM-Guru/evenRealities-webflasher#direct-bluetooth-update) · [Recovery parser](https://github.com/drdaeman/g2-bootloader-patch/blob/main/tools/g2patch/firmware.py)
- Virtual display blanking means zero pixels in the modeled framebuffer. Panel output, GPU power-off, touch wake, and battery life are separate milestones. Longer-term, compare patched and standalone static RAM, peak heap, stacks, cache, and retained SRAM under the same workloads. Test wake-word standby separately from continuous audio streaming.
- A local Ollama installation has `qwen3.5:2b` and other sizes available on disk. The user permits its use. It has not been needed for milestone checks. Consider it for extracting signals from long non-sensitive logs. Verify any claims against the raw log, and keep acceptance decisions based on explicit emulator observations and hashes.
