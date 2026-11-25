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

| Input path | Verified fixtures | Follow-up coverage |
| --- | --- | --- |
| Left and right temple touchpads | Android and Blackwall passed foreground and idle event fixtures. Both roles passed GPIO27/IOM5 ingress through the live Android callback. Android returned nonce-qualified CLAIM and READY on both links. Local fallback timing passed host checks. | Finish coverage for the complete raw touch gesture matrix, fallback display behavior and production board setup. |
| Even R1 | Android and Blackwall preserved left-origin R1 reports across UART0 and BLE. The right temple discovered and paired with a simulated R1, authorized its legacy GATT channel, and relayed gesture and release notifications to Android. A ring double-tap woke both displays and a release arrived after encrypted reconnect using the in-memory bond. | Cold-boot bond storage and physical R1 verification. |
| Wear OS | Shared remote protocol, control routing and text actions passed in phone host fixtures. Android's Wear message adapter verified sleep, wake, Calculator text and the back button's wake gesture through both virtual displays, and acknowledged crown input. The Wear OS debug build passed. | Paired Wear OS delivery, remaining side controls, and voice actions with standalone connected. |
| Apple Watch and iOS phone | Watch Swift, iOS bridge and Kotlin simulator tests, and watchOS screen checks passed. The paired Watch and iPhone simulators used WatchConnectivity to launch Calculator, deliver gestures and text, and return foreground state to the Watch. | Live iOS BLE with the standalone temples and physical Apple hardware. |
| Phone controls and mirror | Phone gesture, directional and keyboard controls, text, handwriting and voice finalization passed in host fixtures. The Android mirror swipe changed both standalone displays and recovered after an interrupted frame. The Android phone keyboard panel displayed its draft and Calculator's submitted result on both temples. The Android voice button captured modeled G2 audio, displayed the local fixture transcript, and submitted it to Calculator. | Live handwriting actions and remaining directional controls with standalone connected. |
| Bluetooth keyboard and pointer | Faceclaw's Android client scanned and connected through the right temple, configured an encrypted HID-over-GATT peripheral, and decoded a key press and release, pointer buttons, movement, and wheel data. The keyboard client reconfigured both reports after encrypted reconnect using the in-memory bond. The pinned host harness also covered modifier, binding and queue-gap behavior. | Passkey and numeric comparison, cold-boot bond storage, and physical HID device coverage. |
| G2 microphone and context events | Phone host fixtures cover microphone protocol and recorder behavior. Android and Blackwall delivered modeled head and wear transitions. Android passed modeled PCM status, delivery and STOP on both links and received the modeled wake-word event. A separate fixture verified stock mixed-mic start, LC3 decoding, and stop through the right temple. | Microphone peripheral capture and encoding, on-guest keyword detection, and production display wake. |
| Neural Band | Project host fixtures cover native pinch classification, binding and release, handwriting, connection setup, and motion-stream restart. Android replay through the native phone listener woke both standalone displays, opened the system menu and restored the awake images after dismissal. | Verify handwriting through the live display session. Pairing, motion delivery and reconnect on the Q25 belong to Milestone 22. |

The pinned Android app defaults to **Only via glasses** for an R1 used with G2. Its experimental **Direct to phone** mode gives the phone the ring's gesture role and suspends gestures during health sync. Keep the default G2 relay in the Android compatibility checks. [Pinned Android ring settings](https://github.com/OWNER/PRIVATE-COMPANION/blob/8daa61dc7cee3c03c54ce0a91fa02506951e7a06/app/ui/dashboard-settings.ts)

Ordinary voice input on a connected G2 normally starts the mixed LC3 microphone stream through the stock EvenHub audio-control command. The standalone lab exercises both the stock mixed transport and the field-103/104 raw PCM array path. The Android voice dialog fixture verifies capture and submission using a local fixed transcription response. [Pinned Android voice controller](https://github.com/OWNER/PRIVATE-COMPANION/blob/8daa61dc7cee3c03c54ce0a91fa02506951e7a06/App_Resources/Android/src/main/java/com/faceclaw/app/FaceclawVoiceController.kt)

For each case exercise the existing app entry point and compare the events and resulting action to the pinned reference. Phone-owned inputs continue to use the phone's routing. Glasses-owned paths need corresponding events or controls from the standalone firmware. The [phone fixture receipt](../../evidence/input-parity-phone-baseline.json) and the [Android and Blackwall receipt](../../evidence/android-modeled-touch-ring-input.json) record the original Milestone 18 checks. The [fixture runbook](../../RUNBOOK.md#183-gpio-peer-wake-and-microphone-fixtures) links the GPIO, Wear and Neural Band input-session results. Physical input coverage for these checks remains open in Milestone 22.
