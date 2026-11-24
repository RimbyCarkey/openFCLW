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
| Panel identification and physical output | Open. Validate detection and initialization, add the A6N-G path, and qualify both physical temples. |
| Input parity | Open. Verify the pinned Faceclaw input matrix. Begin physical accessory testing with the Q25 and Neural Band. |
| Development-pair recovery | Open. Restore a known-good application on both temples before a persistent standalone install. |
| Physical compatibility and power | Open. Validate Neural Band first, then the other input devices as they become available. Measure RAM and battery use under matched workloads. |

[Build and rerun the Blackwall test](firmware/standalone/README.md) · [Verified boot receipt](evidence/standalone-main-reset.json)
[Set up the pinned emulator and toolchain](TOOLCHAIN.md)
[Milestone runbook](RUNBOOK.md) · [Current handoff](HANDOFF.md)

The initial source was imported from Faceclaw commit `8daa61dc`. The completed checks run in Blackwall. Physical bootloader handoff and hardware operation are future milestones.
