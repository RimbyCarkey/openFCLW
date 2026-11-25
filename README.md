# Faceclaw G2 standalone firmware

This repository develops a Faceclaw-owned main application for both Even Realities G2 temples. The goal is to preserve base Faceclaw input support and add this project's Neural Band integration. The phone app and stock-based firmware project remain the compatibility reference.

## Milestones

| Milestone | Status and acceptance |
| --- | --- |
| Standalone virtual boot | Passed. Two fresh Blackwall runs reached the startup marker and handled one SysTick interrupt with zero faults. |
| Recovery bootloader handoff | Passed in Blackwall. The pinned patched bootloader handed off to the standalone image, which handled SysTick without faults. |
| Recovery of broken application | Passed in Blackwall. Restored the damaged vector block over modeled UART, verified full-image readback, and booted from the recovered bytes. |
| Display and wake | Passed in Blackwall. Pixel-exact pattern, blank frame, idle, and redraw after one synthetic interrupt. |
| Virtual display transport | Passed in Blackwall. GPIO and SPI delivered an LE connection event and a Faceclaw `PRESENT`. The firmware rendered the expected pixels and sent a valid acknowledgment. |
| Virtual BLE session bring-up | Passed in Blackwall. Cold-started the radio model, advertised the existing Faceclaw service UUID, and exercised ATT discovery, subscription, and an acknowledged display command. |
| Android app startup and reconnect | Passed with the fresh custom APK. Android connected to both virtual temples, accepted the startup prelude, and repeated the exchange after a forced disconnect and app relaunch. |
| Android settings and lease controls | Passed with the custom APK. Android acknowledged settings replies and both temples reapplied their framebuffer and wake controls on reconnect. |
| Standalone compressed display | Passed in Blackwall. The firmware decoded fragmented persistent-zlib records and rendered an acknowledged `PRESENT` from the scripted sender. |
| Android-generated display on both temples | Passed in Blackwall. The lab APK negotiated the flat-display capability. Both temples rendered pixel-exact stereo frames from the app before and after reconnect. |
| Successive frames and single-temple recovery | Passed in Blackwall. A mirror swipe changed both displays on the original connection. The right temple discarded a partial frame and rejoined while the left stayed connected. |
| Long-running virtual display | Passed in Blackwall. Published 1,024 different frames with three command ring reuses and no pixel differences. |
| Virtual JBD4010 panel transfer | Passed in Blackwall. Staged, packed, transferred, and committed three frames, including a blank frame. The stalled-DMA control committed nothing. |
| Virtual panel selection and initialization | Passed in Blackwall. Both supported board settings passed identity and setup checks and produced exact MSPI0 payloads. Invalid settings, identities, and setup responses produced no frames. |
| Faceclaw/44 compatibility inventory | Passed. Mapped all 50 patch operations and tested the lab capability against patched, stock, legacy, and conflicting settings replies. |
| Long-running Android stereo display | Passed in Blackwall. Android delivered 340 exact stereo frames, both command rings wrapped, and each temple recovered from a separate mid-frame disconnect. |
| Session and device lifecycle | Passed in the Android and Blackwall lab. Covers bilateral standalone capabilities, encrypted pairing and reconnect, stale-bond recovery, settings, modeled charging, blanking, and wake. |
| 18. Input parity | Passed at emulator scope. Android received R1 and HID reports over encrypted accessory links before and after reconnect. Paired Apple Watch and iPhone simulators verified gestures, app state, and text in Faceclaw Preview. Direct iOS BLE with the standalone temples remains open. [Acceptance and evidence](RUNBOOK.md#1814-encrypted-accessory-reconnect-and-android-fixture-acceptance) · [Input matrix](firmware/standalone/README.md#input-parity-baseline) |
| Application-scale virtual recovery | Passed. Both temple roles restored the entire 37,068-byte image after corruption and interrupted writes. Full-image readback matched and both roles booted with the original recovery bootloader. |
| 20. Development-pair recovery | Passed on both physical temples. Case recovery verified the application readback and preserved both recovery bootloaders. The pair booted Rev 44 and worked with the Q25. [Acceptance](RUNBOOK.md#207-development-pair-recovery-acceptance) |
| 21. Physical standalone bring-up | In progress. Bilateral pairing, encrypted reconnect, Q25 stereo display after reconnect, and app-driven blank and restore passed. Docked charger telemetry passed. Low-power sleep, hardware wake, and integrated charge behavior remain open. [Latest checkpoint](RUNBOOK.md#2113-restore-stereo-display-after-the-right-reconnects) |

The [forward roadmap](HANDOFF.md#forward-roadmap) tracks open milestones, dependencies, and acceptance checks through a recovery-tested standalone release.

[Build and rerun the Blackwall test](firmware/standalone/README.md) · [Verified boot receipt](evidence/standalone-main-reset.json)
[Set up the pinned emulator and toolchain](TOOLCHAIN.md) · [Physical G2 and Q25 bench source](firmware/standalone/hardware/README.md)
[Milestone runbook](RUNBOOK.md) · [Current handoff](HANDOFF.md)

The initial source was imported from Faceclaw commit `8daa61dc`.
