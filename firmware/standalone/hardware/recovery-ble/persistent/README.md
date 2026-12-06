# Persistent BLE OTA layout

This profile is qualified in Renode. It needs a provisioned openFCLW
MRAM layout and a confirmed baseline. The stock loader keeps its fixed
application entry at `0x438000`, where the new supervisor would live.
The proposed ranges below overlap the stock application's address space.
A future hardware installation would require a separate migration and
recovery check. These instructions only provision the emulator.

| MRAM region | Address | Purpose |
| --- | --- | --- |
| Supervisor | `0x438000` through `0x447fff` | Fixed reset entry and layout identifier |
| Slot A | `0x448000` through `0x458fff` | Metadata and up to 64 KiB of ITCM image |
| Slot B | `0x459000` through `0x469fff` | Metadata and up to 64 KiB of ITCM image |

The OTA receiver still checks the signed package in SRAM. A separate
install command publishes the verified image to the spare slot. The
writer checks the layout identifier and an intact, confirmed slot before
calling the Apollo MRAM ROM programmer. It invalidates the spare slot,
writes the image and its SHA-256, and publishes the ready marker last.
The supervisor checks the image digest and vector bounds before copying
the image to ITCM. Each boot recomputes the SHA-256 before trusting a slot.

Before trying a candidate, the supervisor writes its trial marker. An
unconfirmed candidate with any trace of that marker falls back to the
last confirmed image on the next boot. An entirely unwritten trial
marker leaves the candidate eligible. A fully written confirmation
marker makes the candidate the new confirmed image. The managed app
writes it after a successful frame presentation and ACK send. A hang
still needs a reset. This profile has no hardware watchdog policy that
automatically restarts an unresponsive trial.

The install operation is opcode 5 after verification (opcode 3).
Persistent verification reports state 2 and retains the package in SRAM.
Install reports state 5 and clears the staged bytes. The default
RAM-only profile continues to clear the transfer at state 2. Neither
the supervisor nor the updater uses NOR, littlefs, or the stock OTA
flag. Packages use the existing local signing key format. This profile
does not implement an anti-rollback version policy for previously signed
packages. The test profile keeps BLE bonds volatile.

## Reproduce in Renode

Use the same compiler and private test key as the
[BLE staging bench](../README.md). Put the key and previous right ITCM
binary in local paths and use an empty output directory. Build the
receiver and managed right candidate with the qualified normal settings.

```bash
src=firmware/standalone/hardware/recovery-ble
stereo=firmware/standalone/hardware/stereo
python3 "$stereo/build.py" --output "$work/recovery" --zlib-source "$zlib" \
  --cordio-archive "$cordio" --pair-index 128 --no-ambient-live \
  --no-forced-disconnect --right-ble-recovery-key "$public" --right-persistent-ota
python3 "$stereo/build.py" --output "$work/managed" --zlib-source "$zlib" \
  --cordio-archive "$cordio" --pair-index 128 --no-ambient-live \
  --no-forced-disconnect --right-managed-ota-app
for item in persistent/supervisor persistent/slots persistent/mram sha256; do
  clang --target=arm-none-eabi -mcpu=cortex-m55 -mthumb -ffreestanding \
    -fno-builtin -ffunction-sections -fdata-sections -Oz -Wall -Wextra -Werror \
    -c "$src/$item.c" -o "$work/${item##*/}.o"
done
ld.lld --gc-sections -T "$src/persistent/supervisor.ld" -o "$work/supervisor.elf" \
  "$work/supervisor.o" "$work/slots.o" "$work/mram.o" "$work/sha256.o"
llvm-objcopy -O binary "$work/supervisor.elf" "$work/supervisor.bin"
python3 "$src/persistent/check.py" --renode "$renode" \
  --supervisor "$work/supervisor.bin" --recovery "$work/recovery/right/faceclaw.elf" \
  --managed "$work/managed/right/faceclaw.elf" --previous "$previous_itcm" --key "$private"
```

The runner uses a fresh machine and SRAM for each simulated restart.
It executes the ARM updater, supervisor and confirmation routine.
Controller traffic and the Apollo ROM programmer are modeled. A torn
write preserves a specified prefix of bytes from a single ROM program
request. CPU execution stops at that cut, or a fresh boot starts from
a snapshot with the same persistent bytes. Confirmation is invoked by
the fixture after checking the actual image handoff. The full display
and over-the-air acknowledgment path are outside this model.
