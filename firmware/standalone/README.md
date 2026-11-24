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

| Input path | Parity checks |
| --- | --- |
| Left and right temple touchpads | Source tag, taps, scrolling, hold and release, and tap-then-hold as supported by the reference. |
| Even R1 | Ring press, interpreted gestures, supported raw reports and ring time, wake, and reconnect. |
| Wear OS and Apple Watch | Touchpad, directional and crown input, side controls and supported gestures, text and voice remote actions, and platform-specific routing. |
| Phone controls and mirror | Touch, directional navigation, software keyboard and text entry, and supported phone-side voice and handwriting paths. |
| Bluetooth keyboard and pointer | Pairing, key reports and bindings, modifiers, pointer reports, release, and reconnect on supported platforms. |
| G2 microphone and context events | Wake word, audio stream start/stop, head or wear events used by current behavior, and display wake. |
| Neural Band | Existing Q25 pairing and gestures, wake, explicit app and system menus, and reconnect. |

For each case exercise the existing app entry point and compare the events and resulting action to the pinned reference. Phone-owned inputs continue to use the phone's routing. Glasses-owned paths need corresponding events or controls from the standalone firmware. This table defines coverage for future milestones. The startup smoke test exercises the CPU and SysTick only.
