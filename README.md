# Faceclaw G2 standalone firmware

This repository develops a Faceclaw-owned main application for both Even Realities G2 temples. The goal is to preserve base Faceclaw input support and add this project's Neural Band integration. The phone app and stock-based firmware project remain the compatibility reference.

## Milestones

| Milestone | Status and acceptance |
| --- | --- |
| Standalone virtual boot | Passed. Two fresh Blackwall runs reached the startup marker and handled one SysTick interrupt with zero faults. |
| Recovery bootloader handoff | Passed in Blackwall. The pinned patched bootloader handed off to the standalone image, which handled SysTick without faults. |
| Recovery of broken application | Passed in Blackwall. Restored the damaged vector block over modeled UART, verified full-image readback, and booted from the recovered bytes. |
| Display and wake | Passed in Blackwall. Pixel-exact pattern, blank frame, idle, and redraw after one synthetic interrupt. |
| Transport and input parity | Open. Verify Q25 connection, display acknowledgments, and the pinned Faceclaw input matrix. |
| Development-pair recovery | Open. Restore a known-good application on both temples before a persistent standalone install. |
| Physical compatibility and power | Open. Validate Neural Band first, then the other input devices as they become available. Measure RAM and battery use under matched workloads. |

[Build and rerun the Blackwall test](firmware/standalone/README.md) · [Verified boot receipt](evidence/standalone-main-reset.json)
[Set up the pinned emulator and toolchain](TOOLCHAIN.md)
[Milestone runbook](RUNBOOK.md) · [Current handoff](HANDOFF.md)

The initial source was imported from Faceclaw commit `8daa61dc`. This milestone starts at main reset in Blackwall. Physical bootloader handoff and hardware operation are future milestones.
