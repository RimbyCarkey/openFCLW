# Standalone G2 firmware runbook

Record completed milestones here after their acceptance checks pass. Each entry should identify the source revision, the repeat command, the inputs, the result, and the evidence. Keep exploratory results in working notes until a milestone passes.

## 1. Standalone main reset in Blackwall

**Passed November 23, 2026.** Source imported in commit `a8e7acd`. The application supplies its own Cortex-M55 reset vectors, startup code, RAM initialization, SysTick handler, and fault handler. Each of two clean Blackwall boots reported its startup marker, exactly one SysTick interrupt, and zero faults. A second build reproduced the image hash. Disabling the interrupt made the test fail.

From the repository root with the pinned tools installed:

```bash
python3 firmware/standalone/smoke.py --output "$(mktemp -d)/evidence"
```

The 1,192-byte image used 16 bytes of static RAM and reserved 1,024 bytes for the stack. Those values describe the startup image. This test begins at main reset in one virtual temple. [Toolchain setup](TOOLCHAIN.md) · [Boot evidence](evidence/standalone-main-reset.json)

## Acceptance checks for future entries

- **Recovery and boot handoff.** Verify the exact bootloader and application images. In Blackwall, observe reset-to-application handoff and independently exercise recovery to a known-good image. Record physical verification on a development pair as a separate milestone.
- **Display and wake.** Draw a deterministic pattern, compare the pixels, then blank the display, idle, and redraw after modeled input.
- **Input and daily use.** Preserve the [base input matrix](firmware/standalone/README.md#input-parity-baseline). Validate the Neural Band first on hardware and record other accessory results as devices become available.

## 2. Recovery bootloader handoff in Blackwall

**Passed November 23, 2026.** The reviewed 2.3.2.14-based recovery bootloader reached its patched manager, handed off to the standalone application, and the application handled SysTick with zero faults or memory-policy violations. The synthetic B0 trim1 model starts execution at the bootloader vector. The original standalone image reached the application but recorded exception 48 from inherited interrupt state. The revised startup selects its own stack and clears inherited external interrupt enables and pending state before enabling SysTick. [Handoff evidence](evidence/recovery-bootloader-handoff.json)

Build the [pinned recovery patch](https://github.com/drdaeman/g2-bootloader-patch/tree/42e27e9c999a340e8b7af406b83a52dc56fcf926) from the official 2.3.2.14 bundle in a separate local directory. Clang and llvm-objcopy 21.1.8 with LLD 23.1.5 reproduced the reviewed image on this workstation. The upstream build validates its output hash. Keep the resulting bootloader binary local. Use a new output directory for each verification run.

```bash
scratch=$(mktemp -d)
python3 firmware/standalone/smoke.py --output "$scratch/main-reset"
python3 firmware/standalone/recovery-handoff.py \
  --blackwall ../blackwall \
  --renode ../blackwall/.git/local/runtime/renode \
  --bootloader /path/to/bootloader.bin \
  --application "$scratch/main-reset/faceclaw.bin" \
  --output "$scratch/handoff"
```

This verifies the normal application boot path in Blackwall. Case communication, recovery writes, full restore, and power-loss behavior remain separate acceptance checks.

## 3. Restore a broken standalone application in Blackwall

**Passed November 23, 2026.** The test zeroed the first 16 bytes of the standalone application, including its initial stack pointer and reset vector. The silent control reached the recovery worker but never entered Faceclaw and left the application bytes unchanged. In the restore run, the original patched bootloader authenticated the virtual UART peer and ran the upstream recovery writer. The writer restored the 16-byte block, verified it, and returned success. Readback matched the SHA-256 of the complete known-good application and the bootloader bytes matched the original. A fresh Renode process booted from the recovered bytes and recorded one SysTick interrupt with zero faults. [Restore evidence](evidence/recovery-vector-restore.json)

Reuse the pinned bootloader and application builds from milestone 2. In the same pinned bootloader checkout, build `build/recover.bin` with the same tools using `make build/recover.bin CC=clang`. The runner independently pins the writer hash. Run from the firmware repository root:

```bash
scratch=$(mktemp -d)
python3 firmware/standalone/smoke.py --output "$scratch/main-reset"
python3 firmware/standalone/recovery-restore.py \
  --blackwall ../blackwall \
  --renode ../blackwall/.git/local/runtime/renode \
  --bootloader /path/to/bootloader.bin \
  --writer /path/to/recover.bin \
  --application "$scratch/main-reset/faceclaw.bin" \
  --output "$scratch/restore"
```

The three virtual runs check silent failure, UART repair, and a fresh boot. Blackwall uses a bounded model for the silicon MRAM programming call. The pass covers this 16-byte corruption fixture and byte-for-byte readback of the resulting application. Physical case transport, actual MRAM behavior, and interrupted writes require separate validation before persistent development flashes.

## 4. Standalone display, blanking, and wake in Blackwall

**Passed November 23, 2026.** The display test build initializes Blackwall's modeled G2 Nema engine and submits its own drawing commands. It draws two rectangles to a 576 × 288 grayscale frame, blanks it on a one-shot timer, idles, and redraws on a synthetic external interrupt. The runner compares every pixel, checks three GPU completions and one wake interrupt, and verifies that the CPU executed no instructions during the 30 ms quiet interval. The first and post-wake frames are identical. Independent runs reproduced the image and frame hashes. Removing the wake interrupt caused the test to fail. The minimal boot image remained byte-identical and the prior recovery test passed again. [Verification receipt](evidence/display-wake.json) · [First captured frame](evidence/display-first-frame.png)

From the firmware repository root:

```bash
python3 firmware/standalone/display-smoke.py --output "$(mktemp -d)/display"
```

The runner saves the frame captures, raw pixels, Renode log, image hash, and per-phase status. Use `--blackwall` and `--renode` for custom tool paths. The startup and recovery scripts continue to use their existing minimal image.

This is a main-reset test with Blackwall's synthetic power configuration, GPU raster model, and injected interrupt. Blanking means every pixel is zero in the modeled framebuffer. Panel transport, GPU power-off, actual sleep current, and physical touch wake remain unverified.
