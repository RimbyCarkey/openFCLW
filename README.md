# openFCLW

openFCLW is the standalone Faceclaw firmware project for both temples of the Even Realities G2 glasses. It boots through the existing patched recovery bootloader and runs its own display, Bluetooth, and input code. The goal is to keep every input supported by Faceclaw, including our fork’s Neural Band integration, and give Faceclaw direct control over how the glasses manage power, resources, and, bluetooth. Including freeing up space used by the stock firmware in the faceclaw patched firmware. Companion app and stock-based firmware

This repo is organized around documented progress and llm control/co-work. Ideally anyone should be able to point their LLM here and it will be able to continue right where I left off while also already being able to follow the developmental structure and documentation that this project requires to stay organized.

## [22/24 milestones](HANDOFF.md#forward-roadmap) passed · 1 in progress

Milestone 18 passed at emulator scope. **21 · Physical standalone bring-up** passed on the development pair. [Phone-side forget and re-pair](RUNBOOK.md#2181-verify-mram-bond-replacement-after-an-installed-upgrade) also passed after the installed upgrade, with encrypted stereo recovery across both temple reboots. **22 · Physical input qualification** passed at the [agreed scope](RUNBOOK.md#accept-milestone-22-physical-input-qualification), including manual mono voice input and connected touch wake. Spoken wake is deferred. [23 · Power, memory, and stability](RUNBOOK.md#231-establish-the-offline-resource-and-recovery-baseline) is in progress. The recovery-tested release remains planned for milestone 24.

## What works today

- On a real development pair, the standalone application booted from flash on both temples. The Q25 paired in Lab Mode, drew stereo Home and restored it after a physical look-up. [Application-only install and resource limits](RUNBOOK.md#2168-install-the-standalone-development-application-through-the-case)
- Both temples reported charger state through a dock cycle and woke from normal CPU sleep on a timer. The wearer confirmed stereo display wake from a Neural Band double-tap. Integrated charging, deeper sleep, and proximity-triggered wake remain open. [Hardware power results](RUNBOOK.md#2121-auto-pair-on-the-q25-and-repeat-worn-display-wake)
- Simulated Neural Band gestures woke the virtual displays, opened the system menu, and restored the previous image. On the physical Q25, a Neural Band index double-tap restored both displays before and after Band reconnect. The middle-finger hold reached the app, but the system menu did not appear. [Input coverage](firmware/standalone/README.md#input-parity-baseline) · [Physical Band results](RUNBOOK.md#221-test-live-neural-band-input-before-and-after-reconnect)

The Mac bench runner chained two RAM-only trials and verified normal boot after readback. Both trials reproduced a first-frame ACK timeout while docked. Later frames reached both temples. The integrated panel driver cleared the edge static in both lenses during a local RAM stereo test. Android running in the emulator then bonded both physical temples and completed the first prelude. The app still timed out before accepting the first stereo frame. [Panel validation](RUNBOOK.md#2138-integrate-startup-black-into-the-standalone-stereo-driver) · [Bluetooth trace](RUNBOOK.md#2140-pair-the-physical-temples-one-at-a-time-in-emulated-android) · [Known issues](BUGS.md)

## Help diagnose

Start with the [G2 diagnosis brief](docs/public-diagnostics.md) for the silent left temple, the dark right lens, and the evidence that would narrow each fault.

## Start here

| If you want to… | Open… |
| --- | --- |
| Pick up where development left off | [Next checkpoint](HANDOFF.md#next-checkpoint) and [agent instructions](AGENTS.md) |
| See what passed and how to repeat it | [Milestone runbook](RUNBOOK.md) |
| Compare documented build configurations | [Interactive module map](docs/module-map.html) opened in a browser |
| See what the module map and bench console should support | [Module console plan](docs/module-console-plan.md) |
| Build and run the first boot test | [Toolchain setup](TOOLCHAIN.md) and [firmware guide](firmware/standalone/README.md) |
| Reproduce the physical tests with the case and Q25 | [Hardware bench guide](firmware/standalone/hardware/README.md) |
| See known issues | [Bug list](BUGS.md) |

## Credits and license

- **The project contributors** for the standalone firmware, Neural Band integration, and testing on the development glasses and Q25.
- **Jim Randomh and the Faceclaw contributors** for the original app, the stock-based G2 patches, and the compatibility reference. The initial source was imported from the Neural Band fork at commit `8daa61dc`. [Faceclaw](https://github.com/jimrandomh/faceclaw) · [g2flash](https://github.com/jimrandomh/g2flash)
- **drdaeman** for the G2 recovery bootloader patch and case recovery tools. [g2-bootloader-patch](https://github.com/drdaeman/g2-bootloader-patch)
- **The Blackwall and Renode contributors** for the G2 hardware model and emulator used to test firmware before running it on the glasses. [Blackwall](https://github.com/hmmhmmhm/blackwall) · [Renode](https://github.com/renode/renode)
- **The Even Realities OpenCFW and WebFlasher contributors** for the G2 hardware references and case tooling. [OpenCFW](https://github.com/kalanihelekunihi/evenRealities-openCFW) · [Even Realities WebFlasher](https://github.com/AM-Guru/evenRealities-webflasher)
- **The Packetcraft Cordio and Glassly contributors** for the Bluetooth host stack used in standalone testing and the Neural Band transport used by the companion app. [Cordio](https://github.com/packetcraft-inc/stacks) · [Glassly](https://github.com/tetramo-labs/glassly)

This repository includes the [GNU GPL version 3 license](LICENSE).
