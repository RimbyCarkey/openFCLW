# Standalone Faceclaw on G2

The goal is an independently built main firmware for both G2 temples, with the existing Faceclaw input behavior and this fork's Neural Band support. The first milestone is a virtual one-temple boot from the main vector table. Blackwall supplies the Cortex-M55, NVIC, and memory map. The guest supplies the vectors, reset code, RAM initialization, SysTick interrupt handler, and fault handler.

## Build and verify

On the project workstation, run this from the Faceclaw repository:

```sh
python3 firmware/standalone/smoke.py --output "$(mktemp -d)/evidence"
```

The runner pins LLVM/LLD 23.1.5, Renode 1.17.0, and Blackwall commit `0f6c94fbbb7681b48faecfa8566e692f874e8dd4`. The default layout uses a sibling `blackwall` checkout and its locally installed Renode. Use `--blackwall` and `--renode` for alternate locations. The core-only startup uses Arm system registers directly. AmbiqSuite 5.2.0 is the selected SDK baseline for the later Apollo510B peripheral work.

A pass requires two fresh Renode instances to see the startup marker, exactly one interrupt in exception 15, and zero guest and architectural fault status. The output directory contains the flat image, ELF, linker map, boot logs, and a JSON receipt. The flat image is for Blackwall main-reset testing. The runbook documents the separate patched-bootloader, display/wake, and transport targets. [Runbook](../../RUNBOOK.md)

## Input parity baseline

Use upstream [Faceclaw profiler revision `2e4dd016`](https://github.com/jimrandomh/faceclaw/tree/2e4dd01677783826c582bd539341d579a7332b4e) as the compatibility baseline for the project's Faceclaw/44 build. Record implementation, automated validation, and physical validation independently. The Neural Band is the first accessory for physical testing. Use protocol and event fixtures for accessories we do not have.

| Input path | Verified fixtures | Remaining fixture work |
| --- | --- | --- |
| Left and right temple touchpads | Android and Blackwall passed modeled foreground and idle gestures on both source tags, including scrolling, tap-then-hold, and release. Deferred wake CLAIM/READY passed on both phone host pins. | GPIO27/IOM5 input producer and deferred wake fallback in the guest. |
| Even R1 | Android and Blackwall passed modeled right-link raw R1 reports with the original tick, release, and metadata, including a report after reconnect. | R1 peer ingress and left-to-right transport, plus accessory-side wake. |
| Wear OS and Apple Watch | Shared remote protocol, control routing, text actions, and iOS remote state passed in phone host fixtures. The Apple Watch Swift fixture and Wear OS debug build passed. | Paired device adapter delivery, including crown, side controls and voice actions. |
| Phone controls and mirror | Phone gesture, directional and keyboard controls, text, handwriting and voice finalization passed in host fixtures. The Android mirror swipe changed both standalone displays and recovered after an interrupted frame. | Live phone keyboard, text, voice and handwriting actions with standalone connected. |
| Bluetooth keyboard and pointer | Phone host fixtures cover HID reports, modifiers, pointer reports, bindings, gaps, and simulated rediscovery. The pinned keyboard C harness passed pairing-state and encrypted-report checks. | Standalone-hosted HID central adapter, pairing and reconnect, and platform adapter coverage. |
| G2 microphone and context events | Phone host fixtures cover microphone protocol and recorder behavior. Android and Blackwall delivered modeled head-up, head-down, and both wear transitions. | Standalone microphone stream start/stop, wake word and idle display wake fallback. |
| Neural Band | Project host fixtures cover native pinch classification, binding and release, handwriting, connection setup, and motion-stream restart. | Verify wake and menu dispatch with the standalone display session. |

For each case exercise the existing app entry point and compare the events and resulting action to the pinned reference. Phone-owned inputs continue to use the phone's routing. Glasses-owned paths need corresponding events or controls from the standalone firmware. The [phone fixture receipt](../../evidence/input-parity-phone-baseline.json) and the [Android and Blackwall receipt](../../evidence/android-modeled-touch-ring-input.json) record Milestone 18 progress. Physical input coverage for these checks remains open in Milestone 22.
