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

## 5. Display transport in Blackwall

**Passed November 23, 2026.** A virtual controller delivered a successful LE Connection Complete event on handle `0x0040`, then a single uncompressed Faceclaw `PRESENT` carried in HCI ACL, L2CAP, and an ATT Write Command. GPIO117 raised IRQ59 and the standalone guest read the event and packets through the pinned Blackwall IOM6 model with EM9305-style SPI headers. The firmware rejected requests sent before connection, for the wrong connection handle, with a corrupt TPL CRC, or with a corrupt decoded-record CRC. Each rejection produced zero frames and zero acknowledgments.

The valid command rendered the existing 576 × 288 test pattern. The runner compared every pixel and confirmed that the GPU completed before the virtual controller received the ATT notification. The notification contained one Faceclaw acknowledgment with the expected stream, lens, decoded size, and CRC. There were six GPIO edges, fourteen SPI transfers, zero blocked MMIO accesses, and zero CPU or GPU faults. Two fresh runs produced the same firmware image, raw frame, and observations. Main reset and display/wake binaries matched their earlier hashes, and virtual UART recovery passed again. [Transport evidence](evidence/transport-present.json) · [Expected frame](evidence/display-first-frame.png)

```bash
python3 firmware/standalone/transport-smoke.py --output "$(mktemp -d)/transport"
```

The runner saves the image, input and output bytes, JSON receipt, Renode log, and frame. It uses one virtual temple and swaps in a bounded SPI peer at the pinned Blackwall board's EM9305 interfaces. The controller starts ready, with fixed ATT handles and notification delivery. Controller initialization, advertising, GATT discovery, pairing, encryption, notification subscription, compressed records, both-temple coordination, and physical BLE remain unverified. The `PRESENT` uses a preconfigured test scene.

The unchanged Kotlin codec from the private phone repository at `8daa61dc7cee3c03c54ce0a91fa02506951e7a06` independently generated the exact uncompressed `PRESENT` packet and accepted the captured acknowledgment. To repeat that cross-check with Kotlin/JVM 2.4.20 and Java 17 or later, run from the standalone repo:

```bash
phone=../faceclaw-0.9.1-update
codec=native/kotlin/shared/src/commonMain/kotlin/com/faceclaw/app/g2protocol
scratch=$(mktemp -d)
for name in CfwTransport ProtocolPlatform CfwMessageType; do
  git -C "$phone" show "8daa61dc7cee3c03c54ce0a91fa02506951e7a06:$codec/$name.kt" > "$scratch/$name.kt"
done
kotlinc "$scratch"/*.kt firmware/standalone/transport-codec-check.kt -include-runtime -d "$scratch/check.jar"
python3 - "$scratch/check.jar" <<'PY'
import json
import subprocess
import sys
from pathlib import Path

receipt = json.loads(Path("evidence/transport-present.json").read_text())
subprocess.run(["java", "-jar", sys.argv[1], receipt["inputs"]["present"],
                receipt["phases"]["present"]["wire_output"]], check=True)
PY
```

## 6. BLE cold start and GATT subscription in Blackwall

**Passed November 23, 2026.** Starting at the standalone main reset vector, the firmware held GPIO93 low for one modeled millisecond and released it. The controller fixture raised GPIO117 and returned its active-state event over IOM6. The guest issued HCI Reset, set both event masks, configured connectable advertising, sent the existing Faceclaw service UUID in the advertising data, and enabled advertising. A successful LE connection event transitioned the model from advertising to connected. [Bluetooth HCI specification](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v6.3/out/en/host-controller-interface/host-controller-interface-functional-specification.html)

The central fixture requested MTU 512 as the Q25 app does. The guest offered 23 and the fixture discovered the primary service, the existing write and notify UUIDs, and the notification descriptor. The guest rejected an invalid subscription value and ignored `PRESENT` before subscribing and after unsubscribing. After resubscribing, the same command rendered the pixel-exact test scene and sent a single acknowledgment accepted by the unchanged Kotlin codec from milestone 5. Two fresh runs reproduced the image and receipt byte for byte. There were 22 GPIO edges, 82 SPI transfers, and zero CPU or GPU faults. The refusal control returned an HCI error on advertising enable and observed zero connection, frame, or notification activity. [Positive receipt](evidence/ble-cold-start.json) · [Advertising refusal receipt](evidence/ble-advertising-refused.json)

```bash
scratch=$(mktemp -d)
python3 firmware/standalone/transport-smoke.py --cold-start --output "$scratch/session"
python3 firmware/standalone/transport-smoke.py --cold-start --fail-advertising --output "$scratch/refused"
```

Main reset, display/wake, and the previous transport smoke test reproduced their earlier image hashes. Virtual UART recovery of the minimal image also passed again.

Each cold-start run loads only our Cortex-M55 application image. Blackwall supplies the controller and central behavior, including the controller's command replies and the central's ATT requests. The patched Even bootloader is used in the separate recovery checks in milestones 2 and 3. The cold-start proof uses a single virtual temple and a bounded ATT exchange. It leaves actual controller firmware, physical timing, over-the-air pairing and encryption, the Q25 session prelude, compression, reconnect, and accessory input for later checks.

## 7. Real Android app prelude and reconnect against both virtual temples

**Passed November 23, 2026.** Built the unchanged custom app at `8daa61dc7cee3c03c54ce0a91fa02506951e7a06` and installed it on the disposable Android API 37 emulator. Both Blackwall temples ran inside one Renode process and forwarded HCI to the emulator's localhost Netsim port. Android discovered both protocol and render notification characteristics and subscribed. The right temple assembled the prelude split across HCI ACL packets, validated its CRC, and sent the acknowledgment. The actual app logged acceptance and `session ready`. Each link was then explicitly disconnected at the virtual controller. Both standalone guests received the disconnection event, cleared their connection state, and advertised again. Relaunching the same app established both links, repeated the subscriptions, and reached `session ready` again. [Verification receipt](evidence/android-prelude-reconnect.json) · [Android emulator networking](https://developer.android.com/studio/run/emulator-networking-advanced?authuser=22)

Start the disposable emulator in a separate shell with its HCI socket. Installed emulator 37.2.12 expects the argument after `-netsim-args` as a separate token.

```bash
emulator -avd Medium_Phone_API_37.0 -port 5580 -read-only -no-snapshot-load \
  -no-snapshot-save -no-window -no-audio -netsim-args "--hci-port 18893" -gpu swiftshader_indirect
```

Build the debug APK from the pinned phone checkout with `bash build.sh --device emulator-5580` using the project's SDK, NDK 28.2, and JDK 21. Run the following from the standalone repository with an existing debug install of Faceclaw on the disposable emulator. The runner backs up and verifies preferences, installs the fresh build, temporarily configures the virtual pair, and restores the preferences when it finishes.

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk ../faceclaw-0.9.1-update/platforms/android/app/build/outputs/apk/debug/app-debug.apk \
  --output "$(mktemp -d)/android"
```

Use one Renode process for both temples. The harness takes a workstation lock and caps Renode's managed heap. A capped diagnostic run with console input redirected from EOF exhausted that heap in Renode's console input queue. Keeping the input pipe open eliminated that failure in the repeat. The controller-forced disconnect and relaunch verify reopening from clean guest connection state. Background automatic reconnection, bonding, the settings response, lease handling, and compressed display frames from the actual app remain open.

## 8. Android settings and display lease controls

**Passed November 23, 2026.** The same unchanged Android APK accepted the settings read acknowledgment on both sessions. The firmware checks the envelope, CRC, and request magic, and answers with an empty settings group. Both temples observed framebuffer acquire and wake release in each session. A forced disconnect cleared both lease states, and reconnect acquired a new framebuffer lease on each temple. The live firmware gates presentation on that lease and blanks a visible test frame when the lease ends. The Android test observed the controls and reconnect state. The host test verified both acquire and release operations, renewal, the 90-tick expiry boundary, timer wrap, and malformed packets. Android did not provide an on-device expiry or blanking measurement. [Android receipt](evidence/android-settings-leases.json)

Rerun the Android command from milestone 7. The current runner also requires the real app's settings ACK and the reported guest lease states on both sessions. Run the standalone control test with a host compiler:

```bash
scratch=$(mktemp -d)
clang -Wall -Wextra -Werror -fsanitize=address,undefined \
  firmware/standalone/session-controls.c firmware/standalone/session-controls-test.c \
  -o "$scratch/session-controls-test"
ASAN_OPTIONS=detect_leaks=0 "$scratch/session-controls-test"
```

The empty settings response leaves battery measurement and firmware capability negotiation open. Wake claim and wake ready, physical power transitions, and automatic background reconnect remain unverified.

## 9. Persistent zlib records and compressed display in Blackwall

**Passed November 23, 2026.** The Cortex-M55 target linked a freestanding inflater from zlib 1.4. A scripted virtual sender fragmented compressed records at the original MTU-23 packet size. The receiver validated packet CRCs and sequence order, decoded the first diagnostics record, then decoded a second record that required the first record's compression history. A bad decoded CRC invalidated the context. A subsequent record without a context reset, and a separate record exceeding the 2 KiB decoded limit, produced no acknowledgment. A fresh compressed `PRESENT` reset the inflater, rendered the expected 576 × 288 pixels, and returned an acknowledgment with the decoded size and checksum. Two runs reproduced the receipt byte for byte. [Compressed display receipt](evidence/compressed-display.json)

```bash
scratch=$(mktemp -d)
git clone --branch v1.4 --depth 1 https://github.com/madler/zlib.git "$scratch/zlib"
python3 firmware/standalone/transport-smoke.py --zlib-source "$scratch/zlib" --output "$scratch/compressed"
```

The runner checks zlib commit `99623ef7097352da7993ba614161fd6a311e046e` and records the host zlib version that generated the fixture. The standalone inflater has a 44 KiB allocation arena, accepts up to 2 KiB on the wire and 2 KiB decoded, and uses no Even application code. The total static allocation was 216,460 bytes including the display buffers. This target uses one virtual temple and a prepared test scene. Connecting the same decoder to the Android session, negotiating standalone capabilities, and applying real app scene commands remain open. [Pinned zlib source](https://github.com/madler/zlib/tree/99623ef7097352da7993ba614161fd6a311e046e)

## 10. Android-generated stereo display and reconnect in Blackwall

**Passed November 23, 2026.** The lab APK negotiated standalone flat-display version 1 through settings field 132. It composed the app's settings scene independently for each eye and sent a centered 576 × 288 region from the G2 canvas. Each temple received real Faceclaw `DRAW` bands and `PRESENT` using the app's persistent-zlib transport and acknowledged its own records. The standalone guest decoded each band's RLE into an L8 surface and published it through Blackwall's Nema model. The app checked acknowledgments from both temples. An independent audit reassembled each eye's HCI and TPL records and compared all 663,552 pixels across four captures. The left and right hashes differed from each other and were reproduced after both virtual links disconnected and the app relaunched. [Display receipt](evidence/android-flat-display.json)

The app uses 20-byte display writes in this Netsim profile. Earlier larger writes stalled when controller fragmentation interleaved incoming ACL packets. After reducing those writes, a separate SPI conflict surfaced while the guest processed a band and was about to send an ACK. The live bridge now waits until the guest can accept another packet. Both temples ran in a single memory-bounded Renode process.

Apply the lab patch to a disposable phone checkout at `8daa61dc7cee3c03c54ce0a91fa02506951e7a06`. Build a debug APK using the phone repo's dependencies and the SDK setup from milestone 7. The standalone capability and the lab patch leave the existing Q25 phone branch and its APK outside this change.

```bash
phone=/path/to/disposable-phone-checkout
zlib=/path/to/zlib-v1.4
patch="$PWD/firmware/standalone/android-flat-display.patch"
git -C "$phone" apply --check --unidiff-zero "$patch"
git -C "$phone" apply --unidiff-zero "$patch"
(cd "$phone" && bash build.sh --device emulator-5580)
lab="$(mktemp -d)/android"
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$phone/platforms/android/app/build/outputs/apk/debug/app-debug.apk" \
  --zlib-source "$zlib" --output "$lab"
python3 firmware/standalone/flat-display-audit.py "$lab/radio"
```

Use the read-only Android emulator and Netsim port setup from milestone 7. The initial isolated build reused the unchanged SSH AAR and native llama library from the pinned phone build. The lab sends the first nonblank frame per connection. The capability does not advertise the patched firmware revision. Continuous frame updates, arbitrary retained scene commands, and physical panel transfer are separate checks.

OpenCFW at `9c54a6b8a06e9ceaf279af62fe88ebe6652ed785` supplied the reference for the application render area and the distinction between L8 rendering and physical A4 panel output. Its MSPI0 and panel-variant work is a reference for the later physical transfer milestone. [OpenCFW hardware notes](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/docs/hardware/g2-glasses.md) · [OpenCFW licensing notice](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/NOTICE)

## 11. Successive stereo frames and mid-frame recovery in Blackwall

**Passed November 23, 2026.** An Android mirror swipe changed the image in both virtual temples over their original BLE connections. The reverse swipe began another frame. The bridge requested a right-only HCI disconnect after 32 staged rows. The disconnect arrived at 96 of 288 rows, with the right temple still at two committed app frames. The app retried automatically in the same process. The right temple rejoined on a new handle, the left retained its original handle, and both framebuffer leases were acquired again. Both temples rendered the intended frame after reconnect. The independent HCI decoder compared 995,328 pixels across six eye captures with zero differences. [Display and recovery receipt](evidence/android-sustained-display.json)

The lab queues one stereo frame at a time, waits for both present acknowledgments, and limits each update to 96 protocol messages. Each temple stages a full image in a second L8 buffer and exposes it on its own successful `PRESENT`. Disconnect and lease loss invalidate pending rows. The linked firmware uses 398,044 bytes of static RAM per temple, including both 576 × 288 surfaces.

Follow milestone 10's disposable phone build from the same pinned commit, using `android-sustained-display.patch` in place of `android-flat-display.patch`. Boot the read-only AVD with its Netsim HCI port before starting the runner.

```bash
phone=/path/to/disposable-phone-checkout
zlib=/path/to/zlib-v1.4
lab="$(mktemp -d)/android"
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$phone/platforms/android/app/build/outputs/apk/debug/app-debug.apk" \
  --zlib-source "$zlib" --sustained --output "$lab"
python3 firmware/standalone/flat-display-audit.py "$lab/radio"
```

Add `--keep-running` to leave the two virtual temples in one Renode process and keep the disposable Android app connected. On success, the bridge stops writing the detailed proof trace and only keeps the latest live capture per temple. To stop the retained bridge, create `"$lab/radio/stop"`. Close the read-only Android emulator to discard its temporary settings.

This test covered three complete stereo updates. See milestone 12 for ring reuse on a single temple and milestone 16 for a longer stereo run and left-side loss. Synchronized presentation and physical panel output remain open.

## 12. Nema ring reuse and long-run virtual display

**Passed November 23, 2026.** One standalone guest rendered 1,024 distinct 576 × 288 L8 scenes. Blackwall compared the SHA-256 of each complete GPU capture against independently generated pixels. All 169,869,312 pixels matched. Every frame had exactly one GPU completion and one acknowledged interrupt. The run recorded zero faults, blocked accesses, or pending submissions at the capture boundaries. [Ring reuse receipt](evidence/display-ring-reuse.json)

The pinned Nema model requires increasing write pointers within a power epoch. At the last usable slot, the firmware waits for completion before reusing command or surface memory. Before the next publication, it powers the GPU domain down, reinitializes it, and starts again at the beginning of the same ring. The firmware reused the ring at frames 334, 667, and 1,000. The app-facing path sends its present acknowledgment only after completion.

The guest supplied three RLE bands per frame at a fixed 125 ms cadence. Measured with Blackwall's virtual SysTick, staging plus present took 66.429 ms at the median and 66.512 ms at worst. Present alone took 20 µs normally and 103 µs at each reuse. These figures describe the 10 MIPS virtual CPU and the synthetic workload. The benchmark leaves Android composition, BLE transfer, and panel timing outside its measurement.

```bash
python3 firmware/standalone/display-smoke.py --ring-frames 1024 \
  --output "$(mktemp -d)/ring-reuse"
```

The runner uses one temporary Renode process with a 768 MiB managed-heap limit by default. It leaves the existing Android lab session available.

## 13. Packed JBD4010 panel transfer in Blackwall

**Passed November 23, 2026.** The standalone guest rendered two distinct test patterns with a blank frame between them. It packed each 576 × 288 L8 image into a centered region of a 640 × 480 A4 plane and sent it through Blackwall's MSPI0 queue using the JBD4010 profile. The guest waited for DMA and queue completion before sending the matching `0x97` commit. Three captures matched an independent reference across all 921,600 pixels, their black margins, and the two zero tail bytes per transfer. The run transferred 460,806 bytes with zero faults or pending work. With DMA completion suppressed, the same guest timed out on the first frame and sent no commit. [Transfer receipt](evidence/jbd4010-panel-transfer.json)

OpenCFW supplied the panel dimensions, quad write instruction, and serial commit sequence. Blackwall's stock buffer and queue research supplied the high-nibble-first layout and DMA descriptor contract. Placement at (32, 96) is the lab's centering choice. The fixture begins with a selected, ready JBD4010 and verifies logical MSPI0 transactions. Panel detection, initialization, physical bus timing, optical output, and the Hongshi A6N-G path remain open. [OpenCFW JBD4010 reconstruction](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/drivers/display/uled-panels/jbd4010/jbd4010_panel.c) · [Blackwall packed buffer evidence](https://github.com/hmmhmmhm/blackwall/blob/0f6c94fbbb7681b48faecfa8566e692f874e8dd4/docs/hardware/cpu-memory/mspi0-rx-identity-pixel-buffer-contract.md)

```bash
scratch=$(mktemp -d)
python3 firmware/standalone/display-smoke.py --panel normal --output "$scratch/panel"
python3 firmware/standalone/display-smoke.py --panel stalled --output "$scratch/stalled"
```

The normal run saves the raw DMA payload and a grayscale preview for each frame. Both profiles run the same standalone binary against the pinned model. The stalled profile changes only the model's DMA completion setting.

## 14. Panel selection and initialization in Blackwall

**Passed November 23, 2026.** The same standalone binary accepted two board settings. Mode `0x00` selects the JBD4010 lab profile. It checks that the diagnostic identity is plausible, sends the four setup commands seen in the stock trace, and checks both status replies. Mode `0x06` selects the Hongshi A6N-G, verifies bank-0 chip ID `0x06 = 0x01`, sends the documented register writes, and checks the final `0xF0` readback. The runner compared the PIO commands and replies and the variant-specific DMA metadata. The JBD4010 path sends a separate `0x97` commit after each transfer. The Hongshi path sends the write with address word `0x32002C00` and completes with the DMA queue. [Panel selection and transfer receipt](evidence/panel-selection.json)

Both variants rendered two patterns and a blank frame. The independent reference matched all **1,843,200 pixels** across the six captures and all tail bytes. Six controls exercised an unknown board mode, an invalid identity on each variant, a failed initialization check on each variant, and stalled DMA after valid JBD4010 initialization. Every control produced zero completed frames and no commit.

The runner supplies the board mode and slave responses as fixtures. It adds only the two addressed Hongshi PIO replies to the pinned Blackwall MSPI model. The guest performs the reads, writes, queue submissions, and timeouts. This verifies the logical initialization and transfer paths. It leaves retail board-mode discovery, actual panel identities, physical GPIO and power sequencing, command spacing, optical output, and hardware startup open. The lab allowlists board modes `0x00` and `0x06`. [OpenCFW panel reference](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/docs/hardware/g2-glasses.md)

```bash
scratch=$(mktemp -d)
for profile in normal hongshi unknown bad-id hongshi-bad-id bad-init hongshi-bad-init stalled; do
    python3 firmware/standalone/display-smoke.py --panel "$profile" --output "$scratch/$profile"
done
```

The current JBD4010 runner includes identification and setup before the transfer check from milestone 13. The earlier ready-panel fixture can be reproduced from commit `336cf4c`.

## 15. Faceclaw/44 compatibility inventory

**Passed November 23, 2026.** The upstream profiler and private phone manifests exactly match the pinned g2flash source. All 50 operations are mapped to source and standalone dependencies. Applying them offline to the official 2.3.0.24 package reproduced the published Faceclaw/44 SHA-256. The inventory also identifies features compiled inside the single injected extension and the stock interfaces required to reuse them. [Compatibility inventory](docs/faceclaw-44-compatibility.md) · [Verification receipt](evidence/faceclaw-44-compatibility.json)

The Android lab now accepts flat-display version 1 only when the acknowledged settings include a settings group and carry neither a patched extension nor a reported stock version. The host checks compiled the real standalone settings serializer and the pinned phone parser with the patch applied. Four firmware ACKs and twelve settings scenarios passed. All seven unchanged onboarding tests passed. The lab APK built successfully and the live Android check passed in milestone 16. Production standalone onboarding is still open.

Run with the three pinned repositories, the original Even 2.3.0.24 package, Kotlin/JVM with Java 17 or later, TypeScript, and Node 26. The stock package is an input and the checked patched image is assembled in memory. [Official base package](https://cdn.evenreal.co/firmware/1dbdf37b03a1169c384945e94d671371.bin)

```bash
phone=../faceclaw-0.9.1-update
upstream=/path/to/upstream-faceclaw
g2flash=/path/to/g2flash
stock=/path/to/1dbdf37b03a1169c384945e94d671371.bin
python3 firmware/standalone/compatibility-check.py --phone "$phone" \
  --upstream "$upstream" --g2flash "$g2flash" --stock "$stock" \
  --tsc "$phone/node_modules/.bin/tsc" --output "$(mktemp -d)/compatibility.json"
```

## 16. Long-running Android stereo display in Blackwall

**Passed November 23, 2026.** The Android app negotiated the standalone capability from milestone 15 and submitted 340 changing stereo frames through its compositor and BLE connection to both virtual temples. Both links stayed connected throughout the burst, and both Nema command rings wrapped once. Android allowed one stereo frame in flight, and the peak was 20 display messages per frame across both eyes. The independent HCI decoder matched all 114,628,608 pixels across 345 left-eye and 346 right-eye captures, including setup, blanking, wake, and recovery. [Benchmark and recovery receipt](evidence/android-long-stereo-display.json)

The app blanked both images to zero and restored the last scene pixel for pixel. The controller then disconnected each temple separately during a frame. The right link dropped at 256 of 288 rows and the left at 32 of 288 rows. The interrupted temple published no partial image. In both tests the other link stayed up, both framebuffer leases were acquired again, and the same Android process received both acknowledgments for the recovered scene.

The burst took 119.0 seconds at 2.857 stereo frames per second. The 95th-percentile time from app submission to both acknowledgments was 342 ms. The 95th-percentile absolute skew between the two host framebuffer captures was 127.554 ms. Peak sampled Android app PSS was 475 MiB, Renode peak RSS was 490 MiB with both temples in one process, and the workstation's lowest observed available memory was 10.95 GiB. These timings cover the Android emulator, Netsim, and Blackwall framebuffer capture. Physical panel timing and a matched patched-build baseline remain open.

Use the read-only AVD, Netsim port, and disposable phone checkout from milestones 7 and 10. Apply the following patch by itself at phone commit `8daa61dc7cee3c03c54ce0a91fa02506951e7a06`. It includes the settings check from milestone 15. The benchmark injects synthetic rectangles through the ordinary compositor and uses app-private controls for the workload. The runner disables inactivity blanking, background suspension on screen-off, and popups in the disposable profile so the only display transitions in the check come from its explicit blank and wake commands.

```bash
phone=/path/to/disposable-phone-checkout
zlib=/path/to/zlib-at-99623ef7097352da7993ba614161fd6a311e046e
patch="$PWD/firmware/standalone/android-long-display.patch"
git -C "$phone" apply --check --unidiff-zero "$patch"
git -C "$phone" apply --unidiff-zero "$patch"
(cd "$phone" && bash build.sh --device emulator-5580)
lab="$(mktemp -d)/android"
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$phone/platforms/android/app/build/outputs/apk/debug/app-debug.apk" \
  --zlib-source "$zlib" --long-run 340 --output "$lab"
python3 firmware/standalone/flat-display-audit.py "$lab/radio" > "$lab/pixel-audit.json"
```

For the recorded build, the lab reused the pinned phone build's unchanged SSH AAR and native llama library. After NativeScript prepared Android, Gradle ran `assembleDebug -x prepareFaceclawLlama --max-workers=2 --offline` with the dependencies already cached.

Add `--keep-running` to leave Android connected after the check. Use one Renode process for both temples and keep at least 5 GiB of Linux `MemAvailable` during the run. The Q25 and physical glasses were outside this test.

## 17.1. Independent temple reboot recovery in Blackwall

**Passed November 23, 2026.** The right temple restarted while Faceclaw was in the foreground. The left restarted while the Android home screen was in the foreground. The lab sent a controller disconnect for the selected temple and reset that guest before delivering the event to its firmware, so the guest followed the cold-start path. In each case all six controller startup commands ran again, the old subscription and lease state cleared, and the Bluetooth address remained stable. Android completed a fresh connection and both framebuffer leases became active. The other temple stayed connected and the Android process stayed alive. [Reboot receipt](evidence/android-temple-reboot.json)

Each restart was followed by a fresh scene and both display acknowledgments. The independent wire decoder matched all 1,990,656 pixels across 12 eye captures. Link and lease recovery took 10.5 seconds for the foreground right-temple case and 14.0 seconds for the background left-temple case on the test workstation. The controller allocator reused connection handle 512, so the check uses a new connection event and its cleared guest state to prove reconnection. Available workstation memory stayed above 10.4 GiB at sampled points.

Reuse the disposable emulator, debug APK, and pinned zlib build from milestone 16. Stop any earlier virtual-temple bridge before starting this one.

```bash
phone=/path/to/disposable-phone-checkout
zlib=/path/to/zlib-at-99623ef7097352da7993ba614161fd6a311e046e
lab="$(mktemp -d)/android"
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$phone/platforms/android/app/build/outputs/apk/debug/app-debug.apk" \
  --zlib-source "$zlib" --reboot-check --output "$lab"
python3 firmware/standalone/flat-display-audit.py "$lab/radio" > "$lab/pixel-audit.json"
```

The test starts from saved virtual Bluetooth addresses and uses a modeled main-application reset. New pairing and stale bonds, pair identity and capability agreement, and battery and charging reporting remain open in milestone 17. The background case leaves the phone awake and the app process resident.

## 17.2. Android discovery and pair identity

**Passed November 23, 2026.** The standalone guests read their Bluetooth addresses from the virtual controllers and advertised their provisioned role and serial. Faceclaw's normal Android onboarding scan showed matching temples as one selectable pair and displayed both addresses. With different serials, it showed two incomplete rows and explained the mismatch. Tapping a row and Continue kept onboarding on the pairing page without saving either address. [Discovery receipt](evidence/android-pair-discovery.json)

Reuse the read-only Android AVD, lab APK, and pinned zlib from milestone 16. Stop any earlier virtual-temple bridge first. The checker expects the lab's 1080 × 2400 portrait layout and restores the app's saved preferences afterward.

```bash
serial_right=S211GBBC000001
serial_left=S211GBBC000001
zlib=/path/to/zlib-at-99623ef7097352da7993ba614161fd6a311e046e
lab="$(mktemp -d)"
DOTNET_GCHeapHardLimit=0x60000000 DOTNET_GCConserveMemory=7 \
  flock -w 15 /tmp/faceclaw-android-renode.lock \
  python3 firmware/standalone/transport-smoke.py --cold-start --live-hci-port 18893 \
    --live-seconds 120 --pair-serials "$serial_right" "$serial_left" \
    --zlib-source "$zlib" --output "$lab/radio" &
bridge=$!
python3 firmware/standalone/android-discovery.py --device emulator-5580 \
  --serials "$serial_right" "$serial_left" --output "$lab/onboarding"
touch "$lab/radio/stop"
wait "$bridge"
```

Repeat with `serial_left=S211GBBC180305` and a fresh output directory for the mixed-pair control. The emulator supplies the board identity; retail identity provisioning, bilateral firmware capability negotiation, and Android bonding remain open.

## 17.3. Modeled charging, undocking, and display wake

**Passed November 23, 2026.** The standalone guest returned a modeled 61% charging sample through the existing settings protocol and reported the modeled dock state through the case query. Android entered charging mode and sent no frames when the test requested a scene. A 62% noncharging sample reached Android on its regular charging poll. Android rebuilt the Faceclaw session, acquired both framebuffer leases again, and displayed the waiting scene. Both BLE links and the Android process stayed up. [Charging and wake receipt](evidence/android-modeled-charging.json)

The app then blanked both displays and restored the scene pixel for pixel on wake. The independent HCI decoder matched all 1,658,880 pixels across 10 eye captures. The test also exercised a settings acknowledgment spanning two SPI writes. The bridge now reassembles a complete HCI ACL packet before handing it to Netsim.

The Rev 45 rerun confirmed the same modeled pause, undock, and stereo blank and wake, with the original BLE links and Android process still active. The independent HCI capture matched five frames per eye. [Rev 45 charging fixture receipt](evidence/android-modeled-charging-rev45.json)

Reuse the emulator, debug APK, and pinned zlib from milestone 16. Stop any earlier virtual-temple bridge first.

```bash
phone=/path/to/disposable-phone-checkout
zlib=/path/to/zlib-at-99623ef7097352da7993ba614161fd6a311e046e
lab="$(mktemp -d)/android"
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$phone/platforms/android/app/build/outputs/apk/debug/app-debug.apk" \
  --zlib-source "$zlib" --battery-check --output "$lab"
python3 firmware/standalone/flat-display-audit.py "$lab/radio" > "$lab/pixel-audit.json"
```

The optional lab profile supplies explicit battery samples and reports them after ATT MTU negotiation. Physical PMIC sampling, real case telemetry, and hardware sleep or power transitions remain open.

## 17.4. Android pairing initiation

**Passed November 23, 2026.** The opt-in firmware profile recognized Faceclaw's CRC-checked authentication request and sent a Bluetooth LE Security Request. Android displayed its own pairing consent UI, then sent an SMP Pairing Request with Secure Connections set. This happened independently on the right and left temples during normal Faceclaw onboarding. The diagnostic stopped each exchange explicitly with Pairing Not Supported before key exchange. Android started with no bond on either temple, and the test did not establish bonds. [Pairing initiation receipt](evidence/android-pairing-start.json) · [Bluetooth Security Manager specification](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v6.3/out/en/host/security-manager-specification.html)

Use the matching-serial procedure from milestone 17.2. Add `--pairing-probe` and use `--live-seconds 180` for the bridge. Add `--pairing-trace "$lab/radio/transport.log"` to the Android check. It confirms only the matching virtual devices and leaves contacts and call history unchecked. Start a fresh bridge for each run. Each guest emits one diagnostic security request per boot so Android can retry the right connection and continue to the left after the intentional rejection.

Separately, nine upstream Cordio responder sources compiled for Cortex-M55 Thumb with Clang 23.1.5. The relocatable object reported 12,882 bytes of text and 424 bytes of BSS, excluding the required scheduler, buffers, cryptography, transport, and storage. A host test called the upstream responder action and matched its two-byte Security Request to the packet captured in the lab. Cordio was not linked into the guest. [Pinned Cordio source](https://github.com/packetcraft-inc/stacks/commit/3656312d6b73e2a2c1c8b33ee0385bc199dd97e6)

## 17.5. Cordio scheduling inside the virtual temples

**Passed November 23, 2026.** The virtual firmware linked the pinned upstream Cordio WSF dispatcher, buffer pools, and timers. Faceclaw's authentication request queued Cordio's `DmSecSlaveReq`, and the upstream responder action sent the Security Request over the existing H4/SPI path. Android consented and returned a Secure Connections Pairing Request on each temple. Each guest recorded one boot timer callback, one queued request, and one transmitted request. The diagnostic still ends before key exchange. [Cordio dispatch receipt](evidence/android-cordio-dispatch.json)

Repeat milestone 17.4 with `--cordio-archive /path/to/cordio.tar.gz` on the bridge and `--expect-cordio` on the Android checker. The runner verifies the archive's SHA-256 before extraction. [Pinned source archive](https://codeload.github.com/packetcraft-inc/stacks/tar.gz/3656312d)

## 17.6. Cordio controller random and AES on both temples

**Passed November 23, 2026.** Each virtual temple filled Cordio's random buffer through LE Rand, consumed controller bytes through `SecRand`, and received an AES-128 known-answer callback through the upstream scheduler. The guest verified the ciphertext. Android then completed the same pairing-initiation check as milestone 17.5 on both temples. The run stopped before key exchange. [Crypto and pairing receipt](evidence/android-cordio-crypto.json)

Use milestone 17.5 with `--cordio-crypto-probe` on the bridge and `--expect-cordio-crypto` on the Android checker. The earliest sampled available memory in the successful check was 7.53 GiB. The lab verifies command delivery and callback behavior. Physical RNG quality is outside this test.

The separate command below creates a disposable controller on the same localhost Netsim port. It received a P-256 public key but both DHKey command versions returned status `0x01` (Unknown HCI Command). A guest-side P-256 implementation can bypass this emulator dependency. The micro-ecc source included in the pinned Cordio archive compiled for Cortex-M55 and matched three P-256 shared-secret controls in a host comparison against Python cryptography. The host check also rejected the all-zero public point. The comparison leaves the guest software backend and its pairing integration open. [RootCanal HCI architecture](https://android.googlesource.com/platform/tools/rootcanal/%2B/refs/heads/emu-main-next) · [Pinned micro-ecc source](https://github.com/packetcraft-inc/stacks/tree/3656312d6b73e2a2c1c8b33ee0385bc199dd97e6/thirdparty/uecc)

```bash
python3 firmware/standalone/cordio-controller-check.py --hci-port 18893
```

## 17.7. Guest-side P-256 and Cordio CMAC

**Passed November 23, 2026.** Both Cortex-M55 guests computed a P-256 public point and shared secret using the pinned software backend and rejected an invalid public point. Cordio's upstream CMAC callback matched the 16-byte AES-CMAC reference through the virtual controller. Android still reached the Secure Connections Pairing Request on both temples with the two new checks enabled. The software P-256 check uses public fixture inputs, and this run ends before pairing key exchange. [P-256 and CMAC receipt](evidence/android-cordio-p256-cmac.json)

Run milestone 17.6 with the same flags. The Android checker now also requires a passing P-256 and CMAC result on each temple.

## 17.8. Encrypted Android pairing on both virtual temples

**Passed November 23, 2026.** Fresh Faceclaw onboarding prompted for Android consent and completed the Cordio Secure Connections public-key, nonce, and DHKey-check exchanges independently on each temple. Each guest generated its software P-256 key from the virtual controller's random bytes. Each controller reported successful encryption before the firmware acknowledged Faceclaw authentication. The app accepted both acknowledgments, and Android listed two LE bonds for the virtual pair after onboarding. The guest uses volatile pairing state. [Encrypted pairing receipt](evidence/android-cordio-encrypted-pairing.json)

Use milestone 17.6 with `--cordio-session` on the bridge and `--expect-encrypted` in place of `--expect-cordio-crypto` on the Android checker. The lab follows both Android consent prompts for each matching virtual device and omits controller key and crypto values from the trace. Start a fresh bridge and use a new output directory for each pairing run.

## 17.9. Encrypted reconnect after virtual temple resets

Both virtual temples saved Android's LE Secure Connections LTK and peer identity in test-only retained memory. After independent resets, both controllers accepted their resolving-list entries and re-enabled address resolution before advertising. Android reconnected and each temple completed encryption with its saved LTK and acknowledged Faceclaw authentication. The test observed no fresh SMP Pairing Request on either reconnect. [Reconnect receipt](evidence/android-cordio-retained-bonds.json)

Use milestone 17.8 with `--cordio-bond-fixture` on the transport runner and `--expect-retained-bond` on the Android checker. Use a fresh, disposable read-only AVD session and a new output directory. The fixture uses a modeled retained region. A physical storage implementation is still open.

The `--expect-stale-bond` extension invalidated both guest bond records. The right guest rejected Android's stale key with a negative HCI LTK reply. Android restored the saved right bond after its pending transaction settled. On the lab AVD, Android Settings then removed both entries at their exact addresses. Fresh Secure Connections pairing and encryption succeeded on both temples, followed by Faceclaw authentication. The retry needed one manual dismissal of Android's connection-error dialog, which the checker now handles. [Stale-bond and re-pairing receipt](evidence/android-cordio-stale-bond-repair.json)

## 17.10. Standalone session and device lifecycle acceptance

**Passed November 24, 2026, in the Android and Blackwall lab.** Faceclaw queried both authenticated temples independently. Both reported standalone flat display version 1, and Android showed “Standalone Firmware Ready” on initial pairing and again after stale-bond recovery. Both guests restored encryption after reset with no fresh Pairing Request. After both retained records were invalidated, the right guest rejected Android's stale LTK. The checker waited for Android to expose the saved entries, removed them by exact address, and verified new Secure Connections pairing, encryption, and Faceclaw authentication on both temples. The final run completed automatically. The Kotlin host tests covered matching, one-sided, and unsupported capability combinations in both reply orders where applicable. [Integrated receipt](evidence/android-m17-standalone-lifecycle.json)

Apply [the sustained display patch](firmware/standalone/android-sustained-display.patch) with `git apply --unidiff-zero`, then [the standalone onboarding patch](firmware/standalone/android-standalone-onboarding.patch) with `git apply` to the pinned phone checkout before building. Use a fresh read-only lab AVD, following milestone 17.9 with `--expect-stale-bond --expect-standalone-ready` in addition to `--expect-encrypted --expect-retained-bond`. The 10 focused Kotlin tests ran through `bash scripts/test-kotlin.sh testAndroidHostTest --tests com.faceclaw.app.StockFlowsTest`.

The prior lab runs cover [matching and mismatched pair identities](evidence/android-pair-discovery.json), [settings and lease controls](evidence/android-settings-leases.json), [foreground and background reboot recovery](evidence/android-temple-reboot.json), [interrupted display sessions](evidence/android-long-stereo-display.json), and [modeled battery, charging, blanking, and wake](evidence/android-modeled-charging.json). [The standalone wake fixture](evidence/display-wake.json) verifies an idle interval and redraw after an injected interrupt. Physical bond storage, PMIC measurements, sleep current, and physical wake remain part of hardware qualification.

## 18.1. Phone input fixture baseline

The pinned upstream Faceclaw reference passed 133 focused Node tests. The pinned Neural Band phone checkout passed 156 focused Node tests and 86 Android-host Kotlin tests. These exercise phone controls, remote protocol and routing, keyboard and pointer handling, native ring input and link handling, microphone recording, and project-specific Neural Band handling.

A new [session fixture patch](firmware/standalone/android-input-parity.patch) passed on both phone pins. It injects the pinned Faceclaw/44 field-102 touch packets into the ordinary G2 BLE notification callback. The app delivered tap, hold, and release in order for both source tags, ignored idle packets while the app owned the display, and ignored the left connection's copy. The existing deferred wake test independently verified right-first CLAIM and READY on both arms after resume. [Fixture receipt](evidence/input-parity-phone-baseline.json)

Apply the session fixture patch with `git apply` to a disposable checkout of either pin. Run `bash scripts/test-kotlin.sh testAndroidHostTest --tests '*GlassesSessionCoreTest.idleTouchPreservesLeftAndRightSourcesOnTheSessionNotificationPath' --tests '*GlassesSessionCoreTest.deferredWakeIsClaimedAndReadyIsSentAfterResume'`. The packet format and right-arm routing come from [pinned g2flash settings_ext.c](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/settings_ext.c).

The checks exercise the phone's receive and routing paths. Standalone firmware event generation, accessory adapter coverage, and live Android and Blackwall input integration remain open in the [input matrix](firmware/standalone/README.md#input-parity-baseline).

## 18.2. Modeled temple, R1, and context input through Android BLE

The Android and Blackwall lab passed 14 classified foreground temple events, nine idle gestures, nine raw R1 reports, and four head and wear transitions. Android's normal BLE receiver preserved each source and action type. The R1 callback preserved raw type, auxiliary byte, speed, and unsigned tick. After both connections dropped, the guest cleared the leases and Android received the same R1 report on the rebuilt session. The negative controls rejected invalid sources and unsupported idle gestures, a malformed R1 header, left-connection input, and idle input before the wake lease. The original cold-start fixture still passed. [Integrated receipt](evidence/android-modeled-touch-ring-input.json)

The virtual input source supplies records before standalone serialization. The idle notification and active SysEvent formats are from the pinned Faceclaw/44 sources. The first R1 record is byte-for-byte the one from Blackwall's ring-wake scenario. [Faceclaw/44 gesture forwarding](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/gesture_fwd.c) · [Faceclaw/44 idle and wear encoding](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/settings_ext.c) · [Blackwall R1 fixture](https://github.com/hmmhmmhm/blackwall/blob/0f6c94fbbb7681b48faecfa8566e692f874e8dd4/tools/ring_input_scenario.py)

Use the pinned phone checkout and `android-long-display.patch` from milestone 16, then apply [the input lab patch](firmware/standalone/android-input-lab.patch) with ordinary `git apply`. Build the debug APK and run the disposable lab as in milestone 16, replacing `--long-run 340` with `--input-check`. The normal Android callback receives the generated BLE notifications. The lab command acquires the wake lease and suspends the Android session so the app takes its idle receiver path. The model does not implement the stock EvenHub shutdown acknowledgment.

The pinned Apple Watch native Swift fixture passed on macOS using `node tests/apple-watch-native.cjs`. The Wear OS debug app built with `./wear/gradlew -p wear :app:assembleDebug`. The pinned g2flash `patches/host/run_keyboard_tests.py` C harness passed under ASan/UBSan, covering pairing state, command isolation, encrypted reports, and queue behavior. These supplement the phone fixture coverage. Subsequent checkpoints verified the [standalone keyboard](#1813-standalone-bluetooth-keyboard-and-pointer-reports), [paired Apple simulators](#1818-paired-apple-watch-and-iphone-preview), and [modeled microphone and wake-word routes](#183-gpio-peer-wake-and-microphone-fixtures). [Pinned keyboard host runner](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/host/run_keyboard_tests.py) · [Wear OS lab pairing requirements](https://developer.android.com/training/wearables/get-started/connect-phone)

The standalone guest accepts classified fixture events and raw R1 records. Touch GPIO27/IOM5 production, genuine left-to-right R1 transport, and deferred wake fallback remain separate from this transport proof. Blackwall's pinned source documents the GPIO27/IOM5 contract by stock version and supplies a starting point for the touch event producer. [Blackwall touch ingress](https://github.com/hmmhmmhm/blackwall/blob/0f6c94fbbb7681b48faecfa8566e692f874e8dd4/docs/hardware/sensors-input/touch-runtime-irq-ingress.md)

## 18.3. GPIO, peer, wake, and microphone fixtures

**Fixture checkpoint passed November 24, 2026.** The touch guest configures GPIO27 falling-edge IRQ56 and reads register 3 from the touch controller at IOM5 address 0x0c. Blackwall delivered four 16-byte reports across four distinct edges. The guest suppressed duplicate wear state, discarded invalid proximity, and preserved double-tap, release and tap-then-hold classifications. Separate Android checks delivered right- and left-origin GPIO touch on the right BLE link. The left-side events and raw R1 reports crossed the two guests' UART0 adapters. The R1 report preserved all 11 bytes across the link and reached the Android callback again after reconnect. [Pinned IOM5 frame contract](https://github.com/hmmhmmhm/blackwall/blob/0f6c94fbbb7681b48faecfa8566e692f874e8dd4/docs/hardware/sensors-input/touch-event-frame-contract.md) · [Pinned R1 routing source](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/gesture_fwd.c)

The guest handles the reference's 400 ms unclaimed wake and 5 s CLAIM fallback intervals. The host test covers timer wrap, nonce mismatch, READY cancellation, duplicate wake, and disconnect. The Android fixture checks the deferred head-up notification and reconstructs CLAIM and READY writes for both temples across HCI fragments. The lab app resumes its standalone flat-display profile directly after the prelude. The local fallback frame uses the standalone display fixture. [Pinned wake-control source](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/settings_ext.c)

The microphone fixture processes field-103 configure and stop commands, sends field-104 status and delivers modeled stereo S16 PCM over the render characteristic. The phone test compares the exact sample bytes and originating arm, then checks that both streams suppress samples after STOP. The host test covers the 90 s microphone lease across clock wrap. The modeled wake-word detector output reaches the existing Android Even AI SID 7 callback. [Pinned microphone contract](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/mic_control.c)

Run the standalone GPIO check with the pinned Blackwall checkout and Renode. To reproduce the Android checks, apply the Android patches from milestone 18.2 and then [the input-stream lab patch](firmware/standalone/android-input-stream-lab.patch) to the disposable phone checkout. Rebuild the Kotlin AAR and the debug APK as described in [the toolchain notes](TOOLCHAIN.md#android-input-lab).

```bash
scratch=$(mktemp -d)
python3 firmware/standalone/transport-smoke.py --touch-gpio --output "$scratch/gpio"
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --input-check --input-stream-check \
  --output "$scratch/input"
```

The Rev 45 rerun passed with the current lab app. It covered both virtual temples, three modeled GPIO/IOM5 reports, 14 foreground touch cases, nine idle inputs, four context events, and the deferred head-up claim. The trial used the basic input profile. [Rev 45 input receipt](evidence/android-modeled-input-rev45.json)

The [input matrix](firmware/standalone/README.md#input-parity-baseline) records remaining accessory transport, board drivers and phone-side checks. The virtual lab injects R1 reports at the guest's accessory boundary and PCM at the guest's capture boundary. The original cold-start test and 91 focused phone tests also passed. [Fixture receipt](evidence/android-standalone-input-peripherals.json)

## 18.4. Android Wear input and accessory controller checks

**Fixture checkpoint passed November 24, 2026.** The Android lab sends synthetic Wear Data Layer messages through the existing phone bridge and its JavaScript watch handler. The watch sleep and wake commands reached the shell and produced blank and visible frames on both virtual temples. A two-step crown-scroll message also received a successful reply from the JavaScript handler. In the expanded fixture, the watch launch request opened Calculator and the text message submitted `12 + 34`. OCR on both temple captures found the expression and the result `46`. After another sleep, the watch side button's double-click message woke both displays. The fixture supplies the message event and captures the reply at the Android adapter boundary. Play Services delivery from an actual paired Wear OS watch remains to be exercised. The [Apple platform follow-up](#1818-paired-apple-watch-and-iphone-preview) verified WatchConnectivity on paired simulators.

Apply [the watch-message lab patch](firmware/standalone/android-watch-message-lab.patch) after the patches in 18.3, prepare the Android platform, and run the read-only lab with the rebuilt APK and Tesseract on PATH:

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --watch-message-check \
  --output "$(mktemp -d)/watch"
```

With the lab bridge idle, the [accessory controller probe](firmware/standalone/accessory-controller-check.py) takes three disposable localhost Netsim controllers. The virtual glasses controller retained its peripheral connection to the phone controller while opening a separate central connection to the accessory controller. This establishes that the emulator can represent both link roles. The standalone guest then exercised the accessory central connection directly in 18.9. GATT discovery, security, and report subscription remain open. [Wear and controller receipt](evidence/android-wear-accessory-controller.json)

## 18.5. Android Neural Band display actions

**Fixture checkpoint passed November 24, 2026.** The disposable Android APK replays recognized Neural Band gestures through the native phone listener. The pinned JavaScript Neural Band handler routes the gestures to the shell, and Android sends the resulting frames over BLE to both standalone temples. An Android Wear sleep command sets both displays to blank for the test. A Neural Band index double tap wakes them. A middle-finger hold opens the system menu. The fixture then releases the hold and sends a second double tap, which dismisses the menu and restores both awake images byte for byte. The fixture starts at the recognized-gesture boundary. Physical Band pairing and motion delivery are covered separately in Milestone 22. [Fixture receipt](evidence/android-neural-band-display.json)

The Rev 45 renderer rerun also passed. This regression restores the emulator's row-progress observation after the scene renderer split. The test reopened the menu through the native gesture callback and restored the prior awake image byte for byte on each side. Both reference hardware images rebuilt with their original hashes. [Rev 45 fixture receipt](evidence/android-neural-band-rev45-regression.json)

Apply [the Neural Band lab patch](firmware/standalone/android-neural-band-lab.patch) after the patches in 18.4 and rebuild the disposable APK. The existing shared Kotlin AAR can be reused for this patch. Run the fixture against the read-only phone AVD:

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --neural-band-check \
  --output "$(mktemp -d)/neural-band"
```

## 18.6. Android phone keyboard UI

**Fixture checkpoint passed November 24, 2026.** The existing Android Wear fixture brings Calculator to the foreground for setup. The test then finds the phone's **Keyboard input** control in the Android accessibility tree, taps the editor, types `13+29`, and verifies the draft on both standalone displays. Tapping **To App** in the phone panel submits the expression through the existing shell route. OCR on both temple captures confirms the expression and answer `42`. [Fixture receipt](evidence/android-phone-keyboard.json)

Reuse the Wear message lab APK from 18.4 with Tesseract on PATH:

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --phone-keyboard-check \
  --output "$(mktemp -d)/phone-keyboard"
```

## 18.7. Android mixed microphone transport

**Fixture checkpoint passed November 24, 2026.** Android called its ordinary G2 microphone start and stop methods from an app-private lab trigger. The right temple acknowledged both EvenHub audio-control requests. A host LC3 encoder supplied five 40-byte frames per packet at 16 kHz. The guest wrapped the frames in the 205-byte mixed-stream format and advanced the counter. Android received the packets on the render characteristic and its existing LC3 decoder produced two 800-sample buffers from counters 0 and 1. The guest suppressed a sample after disable. The fixture verifies transport and decoding. The Android voice dialog is exercised in 18.8. Production microphone capture and encoding are open. [Fixture receipt](evidence/android-mixed-microphone.json)

Apply [the mixed microphone lab patch](firmware/standalone/android-mixed-mic-lab.patch) after the patches in 18.5, rebuild the disposable APK, and run with a host liblc3 installation:

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --mixed-mic-check \
  --output "$(mktemp -d)/mixed-mic"
```

### Compare microphone timing during stereo writes

**December 2, 2026, emulator comparison.** Android API 37 and two Renode temples ran the same 20 LC3 groups with 50 ms target spacing. Both two-link cases used the archived Faceclaw Lab APK and its LC3 decoder. The one-link control used the Android GATT callback because the Faceclaw session expects a pair. The decoder verified 800 samples with a non-silent tone for each group in the two-link cases. The one-link callback verified the exact encoded payload. [Timing receipt](evidence/android-mic-timing-stereo.json)

| Workload | Stereo GATT writes, L/R | Maximum gap at simulator input | Maximum gap at Android HCI | Maximum gap at Android consumer |
| --- | ---: | ---: | ---: | ---: |
| One right link | 0/0 | 55.854 ms | 70.748 ms | 78.098 ms at GATT |
| Two links, stereo paused | 0/0 | 52.859 ms | 59.106 ms | 63 ms at the Faceclaw decoder |
| Two links, stereo active | 68/68 | 237.589 ms | 240.240 ms | 241 ms at the Faceclaw decoder |

All three cases delivered counters 0–19. Two independent active runs produced three intervals above 90 ms each. Within each run, the same three intervals were already late when the Renode bridge fed the microphone mailbox and stayed late through firmware egress, Android HCI and LC3 decode. The bridge prioritizes queued controller traffic over external fixture input. The test uses host-encoded LC3. Physical audio capture timing, controller scheduling and the Q25 packet loss from Trials 156–159 remain unverified by this comparison. Rev 45 stayed installed on both physical temples.

Use the archived side-by-side Flat Display Lab APK from the private phone base and lab patches through 18.7. This runner expects application ID `com.faceclaw.app.cfwlab`. Verify the APK against the receipt. The local archived artifact was `faceclaw-flat-display-lab/phone/platforms/android/app/build/outputs/apk/debug/app-debug.apk`. Start the disposable read-only API 37 emulator with Netsim's `--hci-port 18893 --pcap` arguments. Use the Android controller's `Medium_Phone_API_37_0-BLUETOOTH.pcap`, alongside the two socket captures. Put the JDK, adb and host liblc3 on the runner's path and set `ANDROID_HOME` for Android platform 35 and build-tools 36.0.0.

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --mic-timing-pcap "$android_h4_pcap" \
  --output "$(mktemp -d)/mic-timing"
```

**Follow-up after parity.** Give the simulated microphone its own periodic event and compare maximum injection gap and intervals above 90 ms during the same stereo burst. A physical comparison can hold both Q25 links while suppressing stereo writes, then resume the same frame workload on the same links and compare missing counters at the temple and Android HCI.

## 18.8. Android phone voice dialog

**Fixture checkpoint passed November 24, 2026.** The ordinary Android **Voice input** button started the right temple's mixed microphone stream. Fourteen modeled LC3 packets reached the Android voice app. A modeled temple tap ended capture, and the app uploaded a non-silent 16 kHz mono WAV to a local Whisper-compatible fixture. The fixture validated the uploaded audio and returned the fixed transcript `21 + 23`. The existing voice dialog displayed that transcript on both temples. A second temple tap selected **Type Into App** and Calculator displayed `44` on both temples. This exercises the Android capture, transcript display, and app submission path with modeled input and a fixed response. Speech recognition accuracy and microphone hardware capture are separate checks. [Fixture receipt](evidence/android-phone-voice-dialog.json)

Reuse the mixed microphone lab APK from 18.7 with host liblc3 and Tesseract. The test starts a temporary transcription fixture bound to host loopback. The disposable Android emulator reaches it through its host alias.

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --phone-voice-check \
  --output "$(mktemp -d)/phone-voice"
```

## 18.9. Standalone accessory link alongside Android

**Fixture checkpoint passed November 24, 2026.** The right standalone guest issued LE Create Connection to a disposable Netsim accessory while both G2 temples were connected to Android. The fixture supplied the accessory's public address. The right guest tracked its central handle separately from the phone handle and cleared it on accessory disconnect. It connected to the accessory a second time and cleared the replacement handle as well. Android blanked and woke both virtual displays before the first accessory disconnect and again after the second. Both original phone connections stayed active without a disconnect or new peripheral-role completion. This covers the guest's HCI link lifecycle. Accessory discovery, pairing, GATT setup, input reports, and profile wake remain open. [Fixture receipt](evidence/android-standalone-accessory-link.json)

Reuse the Android lab APK from 18.7:

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --accessory-link-check \
  --output "$(mktemp -d)/accessory-link"
```

## 18.10. Standalone R1 discovery alongside Android

**Fixture checkpoint passed.** The right temple scanned over its emulated BLE controller for the selected R1 name, ignored a second R1 advertisement with a different suffix, and learned the selected peer address from its HCI advertising report. It stopped scanning before connecting and repeated discovery after a disconnect. Both Android links stayed up and both displays blanked and woke during and after the accessory session. The lab supplies only the selected R1 name suffix. [Fixture receipt](evidence/android-standalone-accessory-discovery.json)

Run the command from 18.9 with the current firmware. The scenario now uses advertising discovery.

## 18.11. Standalone accessory Secure Connections pairing

**Fixture checkpoint passed.** The right temple discovered a Bumble R1 peripheral by its advertised name and used pinned Cordio as the SMP initiator. Cordio and Bumble exchanged P-256 public keys and DHKey checks. The guest issued LE Start Encryption on the accessory handle, its controller reported enabled encryption, and Bumble independently confirmed Secure Connections with a derived LTK. Android retained both existing phone links and blanked and woke both displays during the encrypted accessory session. This fixture uses Just Works and keeps accessory keys in memory. The Cordio initiator profile exercises accessory pairing alongside the existing Android display session. [Fixture receipt](evidence/android-standalone-accessory-pairing.json)

Install [Bumble](https://google.github.io/bumble/) at `0.0.226` in a Python virtual environment. With the same emulator and APK as 18.9 and the Cordio archive from 17.7, add `--accessory-cordio "$cordio" --bumble-python "$venv/bin/python"` to the accessory runner.

## 18.12. R1 GATT input and display wake

**Fixture checkpoint passed.** The right temple discovered the R1 service and its legacy write and notify characteristics. It located the CCCD among other descriptors, subscribed over the encrypted link and wrote the reference glasses-role command. The modeled ring acknowledged with a battery report. Android received gesture and release reports from actual accessory ATT notifications with their source, tick, auxiliary and speed bytes intact. A valid notification sent before glasses-role authorization and a malformed notification sent afterward produced no Android input. A ring double-tap woke both displays after sleep while Android kept both phone links active. [Fixture receipt](evidence/android-standalone-r1-gatt.json)

Add `--accessory-input-check` to the command from 18.11. Bumble models the R1 service and gesture reports. The guest discovers the handles at runtime.

## 18.13. Standalone Bluetooth keyboard and pointer reports

**Fixture checkpoint passed.** Android used its existing Faceclaw keyboard client to scan through the right temple, select the simulated HID accessory and initiate pairing. Cordio and Bumble confirmed Secure Connections with encryption. Android discovered HID attributes at runtime, read the report map across ATT Read and Read Blob responses, and enabled notifications for the keyboard and pointer report characteristics. The existing Android decoder received one Down Arrow press and release, then the pointer's left button, signed X and Y motion, wheel movement and release. Both phone connections stayed active and both displays blanked and woke. The standalone adapter reuses the Faceclaw/44 keyboard bridge core and owns one central accessory connection. This fixture covers Just Works with volatile keys. [Fixture receipt](evidence/android-standalone-hid-reports.json) · [Pinned g2flash keyboard core](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/keyboard_core.h)

Apply [the HID lab patch](firmware/standalone/android-hid-lab.patch) to the disposable Android phone checkout from 18.7 and rebuild the JavaScript bundle and APK. The patch automatically selects the lab peripheral and records calls to the existing keyboard and pointer handlers when the runner creates an emulator-only marker. Reuse the command from 18.11 with the new APK and add `--accessory-hid-check`.

## 18.14. Encrypted accessory reconnect and Android fixture acceptance

**Android emulator milestone passed.** Both the R1 and HID checks disconnected the accessory while preserving the original Android links. The right temple re-established encryption with a cached key on a new controller handle. The HCI trace showed no new SMP Pairing Request. The ring subscribed and reauthorized its legacy channel, then Android received a release with the original tick and source. The Android keyboard client reconfigured both HID reports and received an Up Arrow press and release plus a second pointer sample and release. The two tests run independently and retain one accessory bond in guest RAM for the life of that boot. [Reconnect receipts](evidence/android-standalone-accessory-reconnect.json)

The Android fixture matrix covers both temple touch paths, Neural Band gestures, R1, Wear OS message handling, the phone keyboard and controls, Bluetooth HID, and modeled voice, audio and context events. The matrix records the remaining device and scenario coverage, including interactive HID pairing, cold-boot accessory bond storage, paired-watch delivery and additional gestures. The [Apple simulator checks](#1818-paired-apple-watch-and-iphone-preview) also passed. Live iOS BLE with standalone temples remains open. [Input parity matrix](firmware/standalone/README.md#input-parity-baseline)

Run 18.12 and 18.13 separately with the current runner. Both checks now verify encrypted accessory reconnect and fresh input delivery.

## 18.15. Apple platform host checks

**Host checkpoint passed.** The Apple-silicon MacBook compiled and ran the pinned Apple Watch Swift fixture from Faceclaw phone revision `8daa61dc7cee3c03c54ce0a91fa02506951e7a06`. It reported `apple-watch logic: all checks passed`. The iOS watch bridge and watch app install Node fixtures also passed on the workstation at the same revision.

On macOS with Swift installed, run `node tests/apple-watch-native.cjs` from the pinned phone source. The runner calls `xcrun swiftc` on `Protocol.swift`, `PadStatus.swift`, `PadGestureRecognizer.swift` and `tests/native/apple-watch/main.swift`, then executes the result. Run `node --test tests/ios-watch-remote.test.cjs tests/watch-app-install.test.cjs` after installing the phone source's Node dependencies.

Full Xcode and the iOS simulator runtime are needed for `npm run test:kotlin:ios`. The paired WatchConnectivity check also needs the watchOS runtime. The MacBook currently has the command-line tools and Swift 6.4.2. [Installing Xcode and simulator runtimes](https://developer.apple.com/documentation/Xcode/downloading-and-installing-additional-xcode-components)

## 18.16. iOS Kotlin simulator tests

**Passed on the iOS 27.2 simulator with Xcode 27.2.** Faceclaw's Kotlin suite ran 421 tests with zero failures or skips. The device-target Kotlin compile also passed. The [test portability patch](firmware/standalone/apple-ios-test-portability.patch) replaces one JVM-only collection call in a shared test fixture. Apply it to the pinned phone checkout and run `./wear/gradlew -p tests/kotlin iosSimulatorArm64Test compileKotlinIosArm64`.

## 18.17. Watch simulator screens

**Passed on the watchOS 27.2 simulator with Xcode 27.2.** Faceclaw's tray navigation and the path from Status to Watch settings both passed on an Apple Watch Series 12 simulator. The [UI test patch](firmware/standalone/apple-watch-ui-settings-test.patch) checks the watch-local Crown sensitivity control. Vibration moved to the glasses settings. For a watch-only run, build and install the Watch target from the pinned phone source, then run the two `PadUITests` methods `testTrayRevealsAndOpensEveryScreen` and `testStatusScreenReachesSettings`.

## 18.18. Paired Apple Watch and iPhone preview

**Passed on paired iOS and watchOS 27.2 simulators.** The installed Faceclaw iPhone app embedded the Faceclaw Watch app with matching companion identifiers and version. The Watch opened Calculator through WatchConnectivity, and the Watch status reflected the resulting title from the phone. The iPhone logged tap, double-tap, hold and release, tap-then-hold, all four swipes, and crown scroll. The paired gesture and typing tests both passed with zero skips. In a repeat run, the Watch entered `12 + 34` and iPhone preview OCR read `Heard 12 + 34`, confirming text reached Calculator. The calculation result and direct iOS BLE with the standalone temples were outside this verification. [Receipt](evidence/apple-watch-paired-preview.json)

Use the paired simulator procedure in the pinned phone checkout's `apple-watch/README.md`. Apply the [Calculator test patch](firmware/standalone/apple-watch-calculator-test.patch) for the expression repeat. NativeScript 9.1.2 failed to finish preparing resources once the legacy watch marker existed. On Xcode 27.2, prepare the phone first with `FACECLAW_EMBED_WATCH=0`, then run `FACECLAW_EMBED_WATCH=1 node scripts/apple-watch-embed.cjs sync` and build the prepared workspace with `xcodebuild`, a generic iOS simulator destination, `IPHONEOS_DEPLOYMENT_TARGET=15.0` and `CODE_SIGNING_ALLOWED=NO`. Verify the built phone bundle contains both `app/package.json` and `Watch/Faceclaw.app`. The embedding script expects the generated project and target to be named `faceclaw`. Use a checkout named `faceclaw` or point the hook at the generated names in the disposable checkout.

## 18.19. Prepare the paired watch regression without bench devices

The private phone revision in the receipt passed the six host test files for the iOS watch bridge and install flow, remote controls and text, and voice recording and finalization. Its Wear OS debug APK built offline with JDK 17. The project's Gradle unit-test task had no test sources. The APK is staged locally under `build/offline-milestones`. This Linux workstation had a phone Android AVD. The paired Wear OS Data Layer and native Apple simulator paths still need their respective runtimes. [Offline receipt](evidence/offline-m22-m23-baseline.json)

From a disposable copy of the recorded phone source, compile the TypeScript fixture and run the selected phone checks.

```bash
./node_modules/.bin/tsc -p tests/tsconfig.json
node --test tests/ios-watch-remote.test.cjs tests/watch-app-install.test.cjs \
  tests/remote-controls.test.cjs tests/remote-text.test.cjs \
  tests/voice-finalization.test.cjs tests/voice-recording.test.cjs
cd wear
./gradlew --offline --no-daemon --max-workers=2 :app:assembleDebug
```

For the paired Wear test, use the same package ID and signing key on the phone and watch, as required by the phone repository's Wear README. A side-by-side `com.faceclaw.app.cfwlab` APK will fail that match with the stock watch debug build. Pair the Wear and phone AVDs, confirm both Data Layer capabilities, and connect the phone to the virtual temples. First check that Calculator opens, receives `12 + 34`, and displays `46` on both virtual lenses. Then check crown direction, side-button dispatch, and a fixed transcript through the watch voice-to-text route. Restart the phone app and require a fresh status and one successful post-reconnect action. On December 2, the MacBook passed the native Swift logic checks at the current Watch source revision. Both paired UI tests passed with zero skips against the existing installed iPhone Preview app. The iPhone log confirmed tap, double-tap, hold and release, tap-then-hold, all four swipes, and crown scroll. Calculator status returned to the Watch and its typing test accepted the expression. The simulator rejected a programmatic speech-recognition grant. The HMR workaround used a headless iPhone XCTest to tap **Don’t Allow** in SpringBoard. On reuse, the exact Preview accessibility assertion failed, but a fresh screenshot and OCR verified that the prompt was gone and Calculator displayed `y = 12 + 34`. A follow-up set `calculator.defaultMode=solve` in the app container while the iPhone simulator was shut down, then relaunched Faceclaw. A new Watch typing test passed, and the iPhone preview screenshot confirmed **Solve** and **46**. A matched fresh iPhone build and direct iOS BLE remain open. [Paired rerun receipt](evidence/apple-watch-paired-preview-dec02.json)


### Run the paired Wear OS Calculator and control check

**Passed December 2, 2026 at emulator scope.** A Wear OS API 35 AVD and Android API 37 Google Play AVD reported reciprocal connected peers. The native Watch app opened Calculator in regular Faceclaw Lab Mode. The Watch keyboard submitted `12 + 34` over the Wear Data Layer, the phone acknowledged the text, and OCR of each Renode panel capture found the expression and `46`. Each phone link negotiated 64-byte ATT and the emulator write policy held at 23-byte ATT, with a maximum 20-byte GATT write value on the wire. [Paired Wear receipt](evidence/paired-wear-android-renode-dec02.json)

Start the disposable phone emulator first with `-netsim-args "--hci-port 18893 --pcap"` and verify that localhost port 18893 is listening before starting Wear. Both AVDs share Netsim. Starting Wear first in this setup left the HCI socket unavailable. Pair using the Wear companion, then verify a connected peer on both sides. Use the archived [regular Lab Mode APK](evidence/android-regular-lab-mtu.json) and the Wear debug APK built from the source in the receipt. Their application IDs and signing certificates must match. Keep the phone awake through Wear setup.

```bash
python3 firmware/standalone/android-session.py --device emulator-5582 --hci-port 18893 \
  --apk /path/to/regular-lab-mtu.apk --zlib-source /path/to/pinned/zlib \
  --regular-lab-mtu-check --keep-running --output /path/to/new/output
```

After the runner's bilateral baseline, open Apps on the Watch, launch Calculator, and use **Type into app** with the native keyboard to submit the expression. Check both 576 × 288 `radio/{left,right}-live.raw` panel captures for the expression and result. Then restart Faceclaw on the phone and wait for both lenses to acknowledge a fresh frame. Relaunch the Wear app and verify a fresh state-request acknowledgment. Send rotary scroll-up and scroll-down and the first stem button. In this run Faceclaw rejected inputs while the lenses were reconnecting, then acknowledged all three controls after stereo returned. Both virtual lenses rendered further frames. Stop the held runner by creating `radio/stop`.

### Verify native Wear OS dictation on both virtual lenses

**Passed December 2, 2026 at emulator scope.** The paired Watch's system voice input recognized the generated phrase “twelve plus thirty four” as `12 + 34`. The Watch showed the transcript before submission. Tapping Send delivered it over `/faceclaw/text`, and Faceclaw returned a successful acknowledgment. Both Renode lenses presented fresh frames showing the expression and `46`. The pre-input captures lacked the expression and result. Physical microphone and real-world speech behavior are outside this check. [Dictation receipt](evidence/paired-wear-dictation-dec02.json)

Reuse the paired setup above. Before booting the Watch AVD, set `hw.audioInput = yes` in its disposable profile. Start it with `-grpc 8559 -grpc-use-token` and leave host microphone access disabled. With Calculator open in Solve mode, choose **Type into app**, then **Voice input**. Use the SDK's `emulator_controller.proto` to call `EmulatorController.injectAudio` on localhost. Use the disposable AVD's discovery token without printing it. Stream mono signed 16-bit PCM at 16 kHz in 20 ms packets, with 0.5 seconds of silence before the phrase and one second after it. The fixture phrase came from `espeak -v en-us -s 142 -w phrase.wav 'twelve plus thirty four'`, resampled with `ffmpeg -i phrase.wav -ac 1 -ar 16000 -f s16le phrase-16k.pcm`.

Confirm the transcript on the native voice result screen and tap Send. Match the Watch text sequence to the Android log and its acknowledgment, then read both panel captures. Stop the held runner and restore the Watch AVD settings when done.

## 19. Virtual recovery at application scale

**Passed November 24, 2026.** Both virtual temple roles restored the complete 37,068-byte transport image built with the Milestone 17 retained-bond configuration. Each role passed an uninterrupted restore from deliberately corrupted bytes and a new recovery session started from an interrupted write. The contents read back through Blackwall matched the entire application byte for byte, and all 159,744 bootloader bytes stayed identical in every phase. Four new Renode processes loaded the recovered application and original bootloader into fresh machines, ran the bootloader handoff, and reached the application's transport entry with the expected startup marker and no faults. The board fixture supplies the left or right identity at application reset. [Recovery evidence](evidence/recovery-application-scale.json)

The bootloader authenticated the virtual UART peer and executed the pinned recovery writer. The harness follows the upstream install order. It streams the body in up-to-256-byte blocks, checks the writer's verified progress, compares the complete body readback, and then writes the first 16 vector bytes. The interruption model stopped inside a programming call after 260 body bytes on the left and 524 on the right. Readback showed exactly the written prefix, an untouched corrupted suffix, and zeroed startup vectors. A new recovery session rewrote the application from the start in each case. The modeled word boundary and the UART peer exercise virtual recovery. Hardware case communication, MRAM behavior under power loss, and physical role provisioning belong to later milestones. [Pinned upstream installer](https://github.com/drdaeman/g2-bootloader-patch/blob/42e27e9c999a340e8b7af406b83a52dc56fcf926/tools/g2patch/recovery.py)

Use firmware commit `8366bb0` to reproduce the recorded Milestone 19 application hash. Build the pinned bootloader and writer as in milestones 2 and 3. Use the pinned zlib checkout and Cordio archive from milestones 9 and 17.5. The transport build uses the same features as the Milestone 17 retained-bond image. The build-only mode skips the emulator and opens no radio port.

```bash
scratch=$(mktemp -d)
serial=FC19BLACKWALL1
python3 firmware/standalone/transport-smoke.py --build-only --cold-start \
  --live-hci-port 18893 --pair-serials "$serial" "$serial" \
  --pairing-probe --cordio-archive "$cordio_archive" --cordio-crypto-probe \
  --cordio-session --cordio-bond-fixture --zlib-source "$zlib" \
  --output "$scratch/application"
python3 firmware/standalone/recovery-restore.py --application-scale \
  --blackwall ../blackwall --renode ../blackwall/.git/local/runtime/renode \
  --bootloader /path/to/bootloader.bin --writer /path/to/recover.bin \
  --application "$scratch/application/faceclaw.bin" --output "$scratch/recovery"
```

The runner checks that the adjacent ELF matches the flat image and uses its transport entry symbol to stop the fresh-boot check before radio setup. Keep raw images and full emulator logs local. The runner writes the portable acceptance receipt to the recovery output directory.

## 19.1. Regular Faceclaw/44 recovery bootloader handoff

**Passed in Blackwall on November 24, 2026.** The patched 2.3.2.14 recovery bootloader started the exact regular Faceclaw/44 main application based on 2.3.0.24. Blackwall observed the bootloader handoff, the Faceclaw/44 reset at `0x601a3e`, and early initialization at `0x43a18a`. Both Cortex fault registers stayed clear, and Blackwall recorded zero memory-policy violations. The test used a synthetic B0 trim1 board and stops during early initialization. Display, radio, input and boot on the physical pair are outside this check. [Handoff receipt](evidence/faceclaw-44-recovery-handoff.json)

Reproduce the OTA using `patches/apply_patches.py` and `patches/cfw_patches.json` from g2flash commit `e42c34b9505c73f06498ebf8fb451cf649a775b5` against the stock 2.3.0.24 bundle pinned in [the compatibility inventory](evidence/faceclaw-44-compatibility.json). The patch script verifies the stock and output hashes. Use `g2patch.recovery.application` from the pinned recovery tooling in milestone 2 to extract the main image from the patched OTA. It validates the component and preamble checksums and load address. The raw image is 3,828,440 bytes at `[0x438000, 0x7dead8)` and its SHA-256 is `fe49137f6d196e8f278754b653cc61ee0d9727d3970a0922d424f0c289dfa7ce`. The raw image contains the main application. The bootloader, case and peripheral images stay in their existing locations during main-only recovery.

```bash
PYTHONPATH=/path/to/pinned/g2-bootloader-patch/tools python3 -c \
  'from g2patch.recovery import application; from pathlib import Path; import sys; Path(sys.argv[2]).write_bytes(application(Path(sys.argv[1]).read_bytes()))' \
  /path/to/patched.ota /path/to/faceclaw-44-main.bin
python3 firmware/standalone/recovery-handoff.py --faceclaw-rev44 \
  --blackwall ../blackwall --renode ../blackwall/.git/local/runtime/renode \
  --bootloader /path/to/bootloader.bin \
  --application /path/to/faceclaw-44-main.bin --output /path/to/handoff-log
```

The workstation copy lives in the project’s `outputs/faceclaw-rev44-recovery` directory. It includes the main image, `SHA256SUMS`, and the pinned recovery CLI with its built case RAM bridge and temple helpers. The CLI passed local validation without device access. Once a compatible patched bootloader is confirmed on a physical temple, the upstream CLI’s default application mode uses the main partition and preserves the bootloader. Use an application-only image for this rollback. A complete OTA includes components outside the scope of this procedure. The pinned physical recovery CLI verifies the installed bootloader and makes a backup before programming the main application. Confirm the stock OTA flag is clear before release because an already staged OTA can run after the bootloader continues. [Pinned recovery CLI](https://github.com/drdaeman/g2-bootloader-patch/blob/42e27e9c999a340e8b7af406b83a52dc56fcf926/tools/recover.py)

The official 2.3.0.24 and 2.3.2.14 packages and the reconstructed Faceclaw/44 package carry byte-identical case, BLE controller, codec and touch firmware payloads. Of the six OTA components, only the Apollo bootloader and main application differ across these packages. Rev 44 itself changes the main payload and carries the unchanged 2.3.0.24 bootloader in its full OTA. Package equality does not establish what is currently installed on the glasses. [Component checksums](evidence/faceclaw-44-recovery-components.json)

## 19.2. Application-only restore of regular Faceclaw/44

**Passed in Blackwall on November 24, 2026.** A synthetic left temple authenticated the UART peer and restored the full Rev 44 main from deliberately corrupted bytes using the pinned recovery writer. The harness verified the body and its eight preserved alignment bytes before writing the 16-byte vector block. It compared the full recovered application and all 159,744 existing bootloader bytes after the write. A fresh Renode machine loaded the readback and original bootloader and repeated the Rev 44 handoff and early initialization with zero faults. This fixture covers one virtual temple with a modeled MRAM ROM routine. The physical case route and full Rev 44 operation still need device validation. [Restore receipt](evidence/faceclaw-44-recovery-restore.json)

```bash
python3 firmware/standalone/recovery-restore.py --faceclaw-rev44 \
  --blackwall ../blackwall --renode ../blackwall/.git/local/runtime/renode \
  --bootloader /path/to/bootloader.bin --writer /path/to/recover.bin \
  --application /path/to/faceclaw-44-main.bin --output /path/to/rev44-restore
```

The runner streams 14,955 body blocks and one vector block through a single Renode process at a time. The full run took several minutes on the workstation. Keep the local readback and logs out of Git. Use `restore.json` for the compact result.

## 19.3. Restore regular Faceclaw Rev 45 in Blackwall

**Passed on November 24, 2026.** Replay the patch set from [g2flash `c8fd8e85`](https://github.com/jimrandomh/g2flash/commit/c8fd8e85c77e8f378cce52029dd1225e4ab11caa) against the verified Even 2.3.0.24 package. The full OTA matched SHA-256 `43e94bdbd1f094b0f4f8a770c86da69f34e9dfa84e3144daf9488f98f9435b0b`. Its bootloader and peripheral components match the stock 2.3.0.24 package byte-for-byte. Use the extracted 3,829,648-byte application to preserve the custom recovery bootloader. The local copy in `outputs/faceclaw-rev45-recovery` has an adjacent SHA-256 manifest. [Rev 45 restore receipt](evidence/faceclaw-45-recovery-restore.json)

Run the milestone 19.2 command with `--faceclaw-rev45` and the extracted application. On a synthetic left temple, the existing recovery writer restored the application body and vectors in separate sessions. Exact readback matched the application and preserved the full recovery bootloader. A fresh emulated boot reached Rev 45 early initialization with zero faults or memory-policy violations. The phone branch embeds Rev 45 and still accepts Rev 40 or newer. The physical installation is recorded separately in [19.4](#194-install-regular-faceclaw-rev-45-on-the-physical-pair).

## 19.4. Install regular Faceclaw Rev 45 on the physical pair

**Passed application installation and wired boot checks on November 24, 2026.** The case recovery writer installed the pinned 3,829,648-byte Rev 45 application on the right and verified it before proceeding to the left. On the left, the installer combined the pinned local Rev 44 image with 1,208 extra bytes read from the destination and checked the full starting range against the temple's CRC32. The same recovery writer then applied 24 changed runs totaling 77,440 bytes and verified the complete Rev 45 image before boot release. Both installations were confined to `[0x438000, 0x7def90)`. [Physical Rev 45 receipt](evidence/hardware-faceclaw-rev45-restore.json)

Both recovery bootloaders matched byte-for-byte before and after writing, and both OTA flags stayed clear. The case restored to `1.2.57`. Both running applications answered the wired version query with the stock base version `2.3.0.24`. The installed patch revision is established by the verified application image. Q25 display and input testing remain open.

## 20.1. Read-only baseline on the physical pair

**Passed the read-only baseline check on November 24, 2026.** The case reported B200 application `1.2.57` and both seated contacts over its normal USB console. Its immutable STM32 ROM responded to Get with protocol `0x31` and to Get ID with product `0x0467`. The case restarted into application `1.2.57` afterward. With the glasses out of the case and free to advertise, separate Bluetooth Device Information reads identified the left and right S200 temples and returned firmware revision `2.3.0.24` on each. Both Bluetooth Hardware Revision fields repeated that firmware string. A distinct board revision, Faceclaw patch revision and the installed Apollo bootloader version remain unverified on both sides. This checkpoint sent no flash or memory writes. [Hardware baseline receipt](evidence/hardware-read-only-baseline.json)

For the console check, use the case serial port at 1,000,000 baud, 8N1, and issue the `DEA0` and `DEA3` read queries. The ROM query uses only the documented Get and Get ID calls and returns the case to its normal application. For the temple checks, release the phone's links, identify one advertiser per side and read the Bluetooth Device Information service (`0x180A`) separately on each. Record the model, firmware and hardware fields and close each connection afterward. The case ROM identity describes the case MCU. The Apollo bootloader in each temple needs separate installed-state evidence. [Case console and ROM inspection](https://github.com/AM-Guru/evenRealities-webflasher/blob/2fcdb88/README.md) · [Pinned case ROM query implementation](https://github.com/drdaeman/g2-bootloader-patch/blob/42e27e9c999a340e8b7af406b83a52dc56fcf926/tools/g2patch/case_rom.py)

## 20.2. Stock 2.3.2.14 on both physical temples

**Passed the stock installation and Bluetooth checks on November 24, 2026.** The pins matched the local official 2.3.2.14 bundle and its stock Apollo bootloader component. The full six-component Bluetooth update ran on the right temple first and the left second. Both returned successful component verification, including for the stock Apollo bootloader. After reboot, separate Bluetooth reads identified both S200 temples and reported application 2.3.2.14. The wearer saw the Even stock UI. The OTA receipts cover the submitted bootloader component. An independent read of resident bootloader bytes and a per-lens display check were outside this checkpoint. [Stock update receipt](evidence/hardware-stock-2.3.2.14.json)

The next hardware checkpoint is the custom recovery bootloader on one temple, followed by a stock boot and an independent case recovery session. Keep the other temple on stock during that check.

## 20.3. Verify the right recovery bootloader on hardware

**Passed on November 24, 2026.** The right temple accepted the bootloader-only Bluetooth update while running stock 2.3.2.14. The case then rejected its contact controller's observed `0x00` register-8 value with the pinned recovery bridge. The rejection occurred before selecting a temple route and recorded zero controller writes and zero temple transmissions. A read-only WebFlasher version probe identified the case as `observed-00`, queried the right temple through the pogo contacts, and proved byte-for-byte restoration of the case controller state. The right side reported stock 2.3.2.14, hardware revision 5. [Hardware verification receipt](evidence/hardware-right-recovery-bootloader.json)

The verified `observed-00` profile changed four seated-idle table bytes in a separate copy of the recovery bridge loaded into case SRAM. The existing profile checks, case firmware checks, bootloader handshake, and route restoration checks stayed enabled. With that bridge, the pinned checksum program returned `1a62fd2a` twice on the right. A separate recovery session read all 159,744 bootloader bytes and matched the pinned image byte-for-byte. Both sessions confirmed that the right temple was released to boot and the case returned to 1.2.57. A new stock application version query after the full readback again returned 2.3.2.14. The left temple is the stock reference. This checkpoint did not install Rev 44. [Upstream recovery procedure](https://github.com/drdaeman/g2-bootloader-patch/tree/42e27e9c999a340e8b7af406b83a52dc56fcf926) · [WebFlasher profile logic](https://github.com/AM-Guru/evenRealities-webflasher/blob/2fcdb888facfe9c56672cbe2a3da741b44033c44/src/lib/yhmProfiles.js)

For this case, confirm a recognized baseline and a successful stock version probe before using the adapted recovery bridge. Use the WebFlasher profile from the receipt and check all artifact hashes. The case may report a different controller state immediately after a recovery session. The first independent dump stopped at setup with zero writes or transmissions. Let the stock case settle before opening a fresh readback session. Keep the bridge's setup checks enabled and preserve the pinned bootloader and case build. Record separate case readback and stock boot results when repeating on the left.

## 20.4. Verify the left recovery bootloader on hardware

**Passed on November 24, 2026.** Both the wired version probe and the Bluetooth preflight identified stock 2.3.2.14 on the left. The bootloader-only Bluetooth update returned status 8. The same `observed-00` case bridge verified `1a62fd2a` twice and restored the selected case route. After a 25-second stock case settle, a new left-only recovery session read all 159,744 bytes and matched the pinned bootloader byte-for-byte. It released boot and returned the case to 1.2.57. The left stock application subsequently returned 2.3.2.14 through the pogo link. Both temples now have verified custom recovery and the stock application. [Left hardware receipt](evidence/hardware-left-recovery-bootloader.json)

## 20.5. Install Faceclaw Rev 44 on hardware through recovery

**Passed the application-only install and recovery checks on November 24, 2026.** The right temple passed before work began on the left. Both temples received the pinned 3,828,440-byte Rev 44 application over USB case recovery. The installer enforced the aligned application range `[0x438000, 0x7deae0)`, preserved the eight alignment bytes, and committed the application vectors after verifying the body. It backed up the existing range on each temple, and both backups matched the corresponding bytes in official 2.3.2.14. A pending stock OTA marker would have stopped the write. Both flags read `ffffffff` before and after. [Hardware restore receipt](evidence/hardware-faceclaw-rev44-restore.json)

Each temple's bootloader matched the pinned SHA-256 before the write, before release to boot, and in a separate case recovery session after release. The independent sessions each read all 159,744 bytes and restored the case to 1.2.57. Both running applications then answered the wired version query with Rev 44's base version, 2.3.0.24. The Q25's installed Faceclaw 0.9.1 build requires Rev 40 or newer. The owner confirmed Rev 44 works with the Q25 app and reported a separate Neural Band connection issue.

## 20.6. Execute standalone startup from ITCM on the right temple

**Passed the physical standalone entry check on November 24, 2026.** Relink the minimal standalone startup from `firmware/standalone/startup.c` with vectors at `0x1000` and a 2 KiB DTCM region at `0x2007c000`. Set the initial stack to `0x2007c800` and the stack limit to `0x2007c040` before entering C. The 1,272-byte image ran in Blackwall with one SysTick and clear fault registers. The USB case loaded the checksum-verified image into ITCM on the physical right temple, selected it for one boot, and released the temple. A fresh recovery session found startup magic `0x46434c57` at `0x2007c000`. The timer count and exception fields were zero, so physical SysTick delivery remains open. An earlier build with its marker in ordinary SRAM left no observable marker after reset. [Hardware RAM boot receipt](evidence/hardware-right-itcm-startup.json)

Both tests used the same verified recovery bootloader and case profile. They checked the clear OTA flag and matched the entire bootloader before and after, released the default application on the return boot, and confirmed Rev 44's base version `2.3.0.24` through the case. No application or bootloader flash writes were sent. Only the right temple entered the experiment. This build exercises startup with storage, radio, and display code excluded. Before expanding the hardware build, capture a timer status report that distinguishes core clock progress, interrupt delivery, and loss of the report across the case reset.

## 20.7. Development-pair recovery acceptance

**Milestone 20 passed on November 24, 2026.** The stock baseline and case compatibility are recorded in [20.1](#201-read-only-baseline-on-the-physical-pair) and [20.2](#202-stock-23214-on-both-physical-temples). Both temples accepted the custom recovery bootloader and booted stock before the [one-temple-at-a-time Rev 44 application install](#205-install-faceclaw-rev-44-on-hardware-through-recovery). Each readback verified the installed application body and vectors, the complete recovery bootloader, and the clear OTA flag. Both installed applications answered through the case and the owner verified normal operation on the Q25.

The preservation route is case recovery with a verified application-only image, using the proven Rev 44 main as the rollback target for standalone development. The application-only route writes the main application range and preserves the recovery bootloader and peripheral firmware. The full official 2.3.2.14 Bluetooth package from [20.2](#202-stock-23214-on-both-physical-temples) is the factory-stock route. It includes the stock bootloader and would replace custom recovery. The physical Rev 45 patched application trial and persistent standalone installation are outside the Milestone 20 acceptance gate.

## 21.1. Verify hardware SysTick from standalone ITCM

**Passed on November 24, 2026.** The 1,424-byte right-temple probe kept the processor active while sampling SysTick after standalone startup. It observed a changing counter, the hardware count flag, and exactly one natural SysTick interrupt (exception 15). The software-pended fallback was unused. The record retained across case reset had no recorded fault, zero interrupt masks, and vector table `0x1000`. Blackwall reached the same stage with clear architectural fault registers. The case again read the verified recovery bootloader before and after, then released the installed application. [Hardware SysTick receipt](evidence/hardware-right-itcm-systick.json)

## 21.2. Observe standalone Bluetooth discovery over the air

**Passed desktop and Q25 discovery on November 24, 2026.** A right-only ITCM probe configured the IOM6 pin mux, received the Bluetooth controller's startup event, and honored the controller's advertised transmit space before sending the next fragment. The desktop scanner saw the scannable test identity `FCRAMRIGHT0001` and its exact manufacturer record. In a fresh one-time RAM boot the owner saw the right-only row in Faceclaw 0.9.1's Pair Glasses screen. The app displayed “Both arms must be heard before pairing.” The case then re-entered recovery, matched the original right bootloader byte-for-byte, and confirmed the installed Rev 44 application answered again. [Hardware and model comparison](docs/blackwall-g2-radio-hardware-comparison.md)

## 21.3. Verify the Rev 45 renderer on the physical right temple

**Passed the RAM-only renderer checkpoint on November 24, 2026.** The standalone display-service port accepts line opcode 10, animated clip flag 8, and screen fade expression 51. It replays the displayed root during fade-out while that root is current and holds newly staged frames until a wake present. The session retains the existing flat-band draw path. This checkpoint ran the renderer and display-session code on the right temple's CPU with an 8 × 4 RAM surface. The animated clip exposed four pixels halfway through wake, eight at full visibility, and four halfway through sleep. The probe also checked stereo line placement, rejection before writing an invalid draw sequence, and suppression of a replacement frame until wake. [Hardware renderer receipt](evidence/hardware-right-rev45-renderer.json)

Build the same probe from this repository with the pinned LLVM toolchain:

```sh
firmware/standalone/rev45-ram-build.sh "$(mktemp -d)/rev45-ram"
```

Use the qualified right-only case recovery workflow from 20.3 and 20.6. Confirm the exact resident bootloader and clear OTA flag, checksum the 16-byte-aligned image at ITCM address `0x1000`, and select it for one boot. After the case has settled, read the six little-endian words at the emitted `rev45_report` address before releasing the default application. The expected words are `46433435 0000003f 0000000f 000000ff 0000000f 00000400`. Confirm case restoration and the exact resident bootloader on the return session, then check the installed application with the case version query. The recorded test used no emulator or flash writes. The case returned to `1.2.57` and the installed Rev 44 application answered with its base version `2.3.0.24`.

The standalone resource path currently holds up to eight retained display lists of 2,048 bytes each. It supports nested lists, clear, and line plus the separate flat-band path. The physical panel backend applies gain to its four-bit pixels. Panel output and two-temple Q25 rendering still need hardware validation before exposing Rev 45 compatibility to the phone. [Pinned upstream Rev 45 changes](https://github.com/jimrandomh/g2flash/commit/c8fd8e85c77e8f378cce52029dd1225e4ab11caa)

## 21.4. Confirm visible right-panel output from RAM

**Visible pattern confirmed on November 24, 2026.** A right-only ITCM probe powered the mode-5 JBD4010 panel. The Apollo MSPI controller completed 480 addressed rows and the serial frame latch for both a dim test pattern and a blank frame. For 1-1-4 PIO, select serial device 0 with separate I/O disabled, then select mixed D4. This sends the command and address serially and the pixels on four lanes. The earlier quad device setting produced visible static. [Hardware receipt](evidence/hardware-right-panel-ram.json)

A second boot held the dim pattern for the viewing check. The wearer saw the diagonal stroke and the dot to its right, with static near the top and bottom of the visible area. The packed pattern in RAM matched the expected checksum. The source, image, and case logs are in the workstation's `outputs/standalone-g2-right-panel-correct-short` and `outputs/standalone-g2-right-panel-correct-view` directories. Both attempts released the default application after reading the diagnostics. No firmware was flashed. Edge cleanup, the visible Rev 45 animation, and the left-side panel remain open.

## 21.5. Compare black and bordered frames on the right lens

**The wearer confirmed the RAM-only frames alternated.** The short check latched black, a dim border, and black again. The viewing run latched eight frames before readback. Each frame used 480 addressed PIO rows. The packed buffers matched independently calculated checksums. The 4-pixel border was inset 24 pixels on the 576 × 288 canvas. The wearer confirmed that the noise remained above and below the image during the all-black phase, in the same places as the diagonal-pattern test. This confirms the artifact with an all-zero packed source buffer. Edge cleanup remains open. [Hardware receipt](evidence/hardware-right-panel-black-border.json)

## 21.6. Move the right-lens border vertically from RAM

The wearer confirmed the dim border moved between two heights and the noise persisted. The 528 × 128 border alternated between logical Y positions 40 and 112, and the short transfer check verified both packed buffers and all 480 rows per frame. The viewing run's diagnostic read stopped at an incomplete boot beacon before acquiring HOLD. The case returned to 1.2.57. No firmware was flashed. The observation did not separately establish whether the noise moved relative to the physical edges. Edge cleanup is deferred while standalone bring-up continues. [Hardware receipt](evidence/hardware-right-panel-border-height.json)

## 21.7. Verify visible Rev 45 animation on the right lens

The wearer confirmed visible motion from the standalone CFW on the right lens. The one-time ITCM probe fed a retained display list and wake and sleep records into the standalone Rev 45 scene session. Its fade expression animated the clipping width of a dim horizontal bar. The physical panel path latched 13 full 480-row frames in the short check and 98 frames in the viewing run. Both runs matched independently calculated packed-frame signatures for black, half-width wake, full-width wake, half-width sleep, and black again. The viewing report captured seven completed cycles before recovery interrupted the following cycle.

The short run restored the panel power settings before diagnostic readback. The viewing run was still repeating during readback. Recovery then released the default application and returned the case to 1.2.57. No firmware was flashed. The view used built-in test records. Phone delivery, left-lens output, and edge cleanup remain open. The reproducible build, probe sources, and logs are in the workstation's `outputs/standalone-g2-right-rev45-animation` directory. [Hardware receipt](evidence/hardware-right-rev45-animation.json)

## 21.8. Verify visible Rev 45 animation on the left lens

The wearer confirmed visible motion from the standalone CFW on the left lens. The case verified the left temple's retained board word `0x00a60501` before each RAM boot, matching the mode-5 nPM1300 profile. The probe rendered the same test records as on the right, using the left scene surface. The short run latched 13 full 480-row frames and restored the panel power settings. The viewing run latched 85 frames and completed six full animation cycles before readback interrupted the seventh. Both runs matched all five expected packed-frame signatures. [Hardware receipt](evidence/hardware-left-rev45-animation.json)

The case released the default application and returned to 1.2.57. No firmware was flashed. The workstation build, probe, and logs are in `outputs/standalone-g2-left-rev45-animation`. Both lenses have passed standalone animation individually from RAM. The next checkpoint is bilateral Q25 pairing, a phone-delivered frame visible on both lenses, and reconnect.

## 21.9. Discover both standalone temples together on the Q25

The Q25 owner confirmed that Faceclaw's Pair Glasses screen showed both sides of the temporary pair `FCG2RAMPAIR002`. Each temple ran a separate one-time ITCM image with a distinct Bluetooth address, a shared test serial, and the mode-5 nPM1300 watchdog serviced. The desktop scanner also heard the right after the left within three seconds. The first pass without watchdog service heard the identities in succession but did not establish overlap or app discovery. [Hardware receipt](evidence/hardware-bilateral-ram-discovery.json)

The left returned its completed HCI startup report. The right's report was unavailable at readback. Both recovery sessions restored the case route, returned the case to 1.2.57, and released the default application. This pass used the scannable test identity and left the phone's saved pair unchanged. No firmware was flashed. Connectable discovery, encrypted pairing, phone-delivered display, and reconnect are separate acceptance checks. The images, sources, and logs for this pass are under `outputs/standalone-g2-bilateral-watchdog` on the test workstation.

## 21.10. Pair both RAM-booted temples with the Q25

Android reached the bonded state for both temporary addresses after the wearer accepted the pairing dialogs. The first connectable build exposed a hardware difference. Both controllers established a link, but the firmware used zero to mean disconnected. A traced retry confirmed both physical controllers assigned handle zero. The trial translated that value at the HCI boundary before passing packets to the standalone session. Android then completed service discovery and pairing on both temples. Recovery reported two accepted connections on the left and five on the right, including reconnect attempts after disconnect. [Hardware receipt](evidence/hardware-bilateral-ram-pairing.json)

This trial did not preserve the encryption keys for reconnect. The installed Q25 Faceclaw build 9018 attempted its stock create-layout command and timed out with zero lenses acknowledging. Both physical panel frame counters stayed zero. The next validation requires the standalone display-capable Android test build and a check that a subsequent connection restores encryption. The original Q25 app selection was restored and verified. Both recovery sessions released default boot, and the case returned to 1.2.57. No firmware was flashed. The two build and readback sets are under `outputs/standalone-g2-bilateral-session-v1` and `outputs/standalone-g2-bilateral-session`.

## 21.11. Confirm a Q25-delivered frame on both lenses

The separate Android lab package `com.faceclaw.app.cfwlab` negotiated standalone mode on the physical Q25. After both authentication acknowledgments, the launcher scene and the next controlled phone-generated frame each received a `PRESENT` acknowledgment from both temples. The wearer confirmed that the dim block and longer bar from the controlled frame appeared in both lenses. Recovery read 480 completed rows per side, two completed left-panel transfers, and four completed right-panel transfers. The Q25's reported acknowledgment age for the controlled frame was 818 ms on the right and 984 ms on the left. Earlier startup attempts timed out. [Hardware receipt](evidence/hardware-q25-bilateral-display.json)

The RAM trial saved the Android identity and key in volatile storage, then configured the Bluetooth controller's resolving list for the next link. The left temple recorded one disconnect and one encrypted reconnect before rendering. The right temple recorded a single HCI connection in this run. Both case readbacks restored the selected route and released default boot. No firmware was flashed. The bench files are under `outputs/standalone-g2-bilateral-resolve`. This checkpoint leaves a controlled right-side encrypted reconnect and the physical power tests open.

The lab APK uses bundled Hack Regular at 15 px. Apply [the standalone font patch](firmware/standalone/android-standalone-fonts.patch) after the standalone onboarding patch to skip the extracted-font warning for a verified standalone pair. The warning uses the current pair's recorded addresses, and a successful stock version probe clears the marker for that same pair. Existing Faceclaw UI-font selection continues to default to Hack Regular at 15 px on G2. The Q25 lab settings selected that face explicitly, and the lab's app storage contained the bundled font and no extracted EvenHub font asset.

## 21.12. Force the right temple to reconnect on the Q25

A RAM-only trial on the two temporary identities under `FCG2RAMLINK004` deliberately disconnected the right Bluetooth link after display output. The Q25 logged the disconnect, established a new link, and received a new right authentication acknowledgment without another right pairing prompt. Right-temple diagnostics counted one deliberate disconnect and three encrypted link restorations using its one volatile bond. The earlier [two-lens run](#2111-confirm-a-q25-delivered-frame-on-both-lenses) proved encrypted reconnect on the left. Both sides acknowledged complete phone frames before the deliberate disconnect. The app subsequently logged a frame timeout, so a complete stereo frame after this controlled reconnect remains unverified. [Hardware receipt](evidence/hardware-q25-controlled-reconnect.json)

The owner reported that **every Android pairing dialog in this controlled test displayed `Null`** where the device name should appear. The desktop independently decoded both matching names from the scan responses. The cause of the Android dialog label remains open. This trial connected to the known temporary addresses using their explicit random-address type, so a confirmation pass should capture what name Android has cached before requesting consent. The case restored both routes and released default boot. No firmware was flashed. The regular Faceclaw app reopened with the original saved pair. Trial sources and logs are under `outputs/standalone-g2-bilateral-reconnect`.

## 21.13. Restore stereo display after the right reconnects

The right temple deliberately disconnected after two acknowledged frames. Its Bluetooth link reconnected with encryption using the original volatile bond. The left held its original hardware link. The Q25 sent a new controlled stereo pattern after the right authentication acknowledgment. The phone recorded both `PRESENT` acknowledgments for frame 5 after 471 ms on the right and 709 ms on the left. The wearer confirmed the new pattern was visible in both lenses. The right's firmware recorded four successful post-disconnect presents and no present decoding or panel errors. [Hardware receipt](evidence/hardware-q25-post-reconnect-stereo.json)

The lab app then requested a black frame and restored the prior stereo pattern. Both lenses acknowledged both frames. Recovery confirmed 288 input rows, 480 transferred panel rows, and final packed-plane signatures of `807badcd` left and `d976ddcd` right, matching the independently generated pattern. This qualifies app-driven blank and restore. Low-power sleep, hardware wake, and charge handling remain open. Both case routes were restored to 1.2.57 and released to default boot. The host reopened regular Faceclaw. No firmware was flashed.

Use the [checked-in physical bench source and replay guide](firmware/standalone/hardware/README.md) for a fresh workstation. The original build and raw logs remain in `outputs/standalone-g2-post-reconnect-stereo` on the Linux bench.

## 21.14. Read docked charging status from both temples

The nPM1300 read-only probe executed from ITCM on each mode-5 temple. It read 12 samples from the VBUS, charge-state, and charger error registers without sending a PMIC configuration value. Both temples had stable `0x21` VBUS status after the case handoff. The right finished in constant-voltage charging (`0x11`), while the left reported charge completed (`0x03`). A few samples around the recovery handoff had different VBUS or charge status. Both charger error registers were zero throughout. These samples verify raw docked charger telemetry. The standalone application still needs dock and undock behavior and battery reporting checks. Both case routes restored and released default boot. No firmware was flashed. [Hardware receipt](evidence/hardware-npm1300-docked-baseline.json) · [Nordic VBUS register](https://docs.nordicsemi.com/r/bundle/ps_npm1300/page/vbusin.html-register.vbusinstatus) · [Nordic charger status](https://docs.nordicsemi.com/r/bundle/ps_npm1300/page/chapters/charger.html)

The [docked probe source and replay instructions](firmware/standalone/hardware/power/README.md) are available for a fresh workstation.

## 21.15. Wake both temples from normal sleep on a timer

An ITCM probe put each docked Apollo510 in Cortex-M normal sleep twice. System timer compare A woke the CPU after 515 ticks on all four cycles, about 15.7 ms at the selected 32,768 Hz crystal clock. Each interrupt reported timer status bit 0 and Cortex-M exception 48. The first right-temple trial with a clock-source change returned early with no compare status and failed acceptance. The verified build kept the boot clock source and let the new compare value settle before arming the interrupt. Both case routes restored and released default boot. No firmware was flashed. [Hardware receipt](evidence/hardware-stimer-normal-sleep.json) · [Ambiq Apollo510 datasheet](https://contentportal.ambiq.com/documents/20123/2877485/Apollo510-SoC-Datasheet.pdf)

Use the [power probe instructions](firmware/standalone/hardware/power/README.md) to repeat the check. The verified hardware used an isolated timer image. The integrated display and Bluetooth sleep policy, retention in deeper Apollo510 states, physical wake signals, and current draw remain open.

## 21.16. Replay the stereo pattern on macOS

On November 25, 2026, the Apple Silicon Mac drove the USB case and the Q25 over wireless ADB. Trial 007 used the pinned RAM-only stereo bench with `--pair-index 7` and ran `bash "$bench/run.sh" "$output" --hold` with the [physical bench inputs](firmware/standalone/hardware/README.md#run-on-the-qualified-development-pair). Both temporary bonds formed after the first app restart. The Q25 logged the right disconnect and subsequent right authentication. `python3 "$bench/drive.py" "$output"` queued pattern 2. A second lab app restart after repeated frame timeouts allowed it to complete. The Q25 received both frame 4 acknowledgments, and the wearer saw the pattern in both lenses. The wearer also reported a close-looking right-eye UI with noise at the top and bottom before the stereo test pattern. [Trial receipt](evidence/hardware-mac-stereo-trial-007.json)

The session stayed held on the Mac for the Band checks. This replay did not independently verify left-link continuity through the retries. The earlier [trial 006](evidence/hardware-mac-stereo-trial-006.json) transferred frames but showed no pattern to the wearer.

After the last black frame, both Q25 links timed out and the trial identities were absent in a Mac scan. On the authorized case readback, transport completed on both sides, but neither boot report carried the expected `0x46434c57` marker. Trial 006 retained that marker on both sides through the same readback path. The remaining words in trial 007 could not be interpreted as firmware counters. The physical test image stores its startup, fault, transport and panel reports in volatile RAM. The phone's Bluetooth and application logs were captured independently on the Mac. Both temples acknowledged normal boot release, both case routes restored to firmware `1.2.57`, and regular Faceclaw reopened on the Q25. No firmware was flashed. The [instrumented replay](#2117-capture-live-temple-diagnostics-through-the-ram-cutoff) identified the built-in cutoff as the likely cause of the observed timeouts.

## 21.17. Capture live temple diagnostics through the RAM cutoff

Build the [physical stereo bench](firmware/standalone/hardware/README.md#capture-live-temple-diagnostics-on-the-mac) with `--pair-index 8 --live-log` and run it with `--hold`. The Mac captured Bluetooth broadcasts directly from each temple while the Q25 stayed connected. The wearer confirmed the post-reconnect pattern in both eyes. The Q25 then submitted a black frame and received both acknowledgments. [Trial 008 receipt](evidence/hardware-mac-stereo-trial-008-live-log.json)

The left broadcast an explicit cutoff at tick 340. The right's last distinct sample was tick 339. Both reported zero errors and 13 completed presents. The Q25 logged Bluetooth timeout `0x08` about 33 seconds after the right sample and 34 seconds after the left. From the Mac case-boot confirmation to the Q25 timeout, each side reproduced trial 007 within 0.1 seconds on the logged clocks. This points to the built-in runtime cutoff, which powers the panel down and exits the transport loop. The capture did not show the exact radio or power transition after the loop exited. The Mac runner remained held and never sent a release request. No firmware was flashed.

The later case readback completed on both sides. Neither side had the expected RAM report marker, as in trial 007. Both normal-boot releases were acknowledged and the case returned to `1.2.57`. The live Mac capture remained available.

## 21.18. Stream charger status during an extended RAM trial

Build the [physical stereo bench](firmware/standalone/hardware/README.md#capture-live-temple-diagnostics-on-the-mac) with `--pair-index 9 --live-log --run-ticks 720 --power-status` and run it with `--hold`. Both temporary links authenticated and the Q25 acknowledged frame 3 on both sides after the right reconnected. With the temples seated, the Mac captured `VBUSINSTATUS=0x21` and charger state `0x11` from both sides, with zero charger errors. The stream also captured state `0x03` while docked. The default images still matched the known-good stereo reference byte for byte. [Trial 009 receipt](evidence/hardware-mac-power-trial-009.json) · [Nordic VBUS status](https://docs.nordicsemi.com/r/bundle/ps_npm1300/page/vbusin.html-register.vbusinstatus?contentId=hcauA_AwKIXg1Tl5z_b3Yg)

The wearer removed the glasses and the case confirmed both contacts open. Both Q25 links timed out within 88 ms of each other. The last live samples were tick 68 on the left and 77 on the right, both with VBUS still present and the cutoff flag clear. The Mac did not receive an undocked PMIC sample. Neither trial identity returned in a scan after undocking or after the case confirmed both temples had been reseated. Worn wake and integrated Q25 charging are pending. The live PMIC stream is available to the Mac and this image does not send a battery percentage to the app.

The later case readback recovered valid RAM reports from both temples. Each report still showed transport ready and an active phone handle. Link, disconnect and present counts matched the last live sample on each side. Neither report recorded a transport error or fault exception. The final phone-side timeout was therefore absent from the temple-side reports. These values establish that the reports survived, but they do not distinguish a stalled application from a radio or power transition. Both normal-boot releases were acknowledged, the case returned to `1.2.57`, and regular Faceclaw reopened on the Q25. No firmware was flashed.

OpenCFW's stock reconstruction routes the nPM1300 VBUS-removal event to a three-second out-of-case debounce. Trial 009 polls status in its diagnostic broadcast and has no equivalent VBUS event or case-state handler. Its telemetry stopped before a VBUS-loss sample, leaving the handler's role in the disconnect unverified. OpenCFW's reset notes also leave the pogo-to-PMIC-reset path unverified. The next bench trace needs to preserve the VBUS event and controller state around undock. [OpenCFW PMIC event callback](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/drivers/power/npm1300/npmx_main_driver.c#L374) · [Stock case-state debounce](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/drivers/a-19-box-detect/box_detect_case_state.c#L25) · [OpenCFW reset boundaries](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/62a158b696774125ddd993707f213741d2ceabc3/g2/docs/reference/wired-recovery-charger-reset-boundaries.md)

OpenCFW's older stock reconstruction identifies nPM1300 VBUS interrupts as the dock-detection input and the touch controller's proximity channel as a separate wear input. Its approximately 31-second nPM1300 watchdog is consistent with the gap between the preceding trial's firmware cutoff and the Q25 timeouts, but that reset mechanism was not measured. [OpenCFW G2 hardware notes](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/55c7582ed30d8770813e9d4b0f448996143e29ca/docs/hardware/g2-glasses.md)

## 21.19. Trace VBUS and Bluetooth state through undock and redock

Build the [physical stereo bench](firmware/standalone/hardware/README.md#capture-live-temple-diagnostics-on-the-mac) with `--pair-index 10 --live-log --run-ticks 720 --power-status --undock-trace` and run it with `--hold`. The Mac logged bilateral `VBUSINSTATUS` transitions `0x21 → 0x0c → 0x21` and both charger-state bytes fell to `0x00` while undocked. The VBUS-removal event bit was already latched before the wearer removed the glasses, so the live level change verifies the transition while the latch alone cannot timestamp a fresh event. [Trial 010 receipt](evidence/hardware-mac-undock-trial-010.json) · [Nordic PMIC event registers](https://docs.nordicsemi.com/r/bundle/ps_npm1300/page/chapters/core_components/ctrl_reg/doc/main-registers.html)

Both temples kept the same phone handle and link/disconnect counters across undock and redock. Each controller continued reporting HCI traffic. While the glasses were out, the Q25 delivered pattern 3 as frame 3, and the wearer confirmed it in both lenses. Normal case telemetry confirmed both contacts seated again after redock. The trial 009 timeout did not recur. Trial 010 used a different sampling cadence and the Q25 log only recorded a completed bond on the left, so the earlier failure's cause stays open. This validates the observed physical dock cycle and continued stereo delivery in this run. Integrated app charging and a separate worn-wake check remain open. No firmware was flashed and the host runner remained held.

The closing readback before trial 011 recovered both valid trace reports. Their first removal snapshots had no phone connection, confirming that those latches predated the wearer check. Both normal-boot releases were acknowledged and the case returned to `1.2.57`.

## 21.20. Read back the docked pairing failure in RAM trial 011

Trial 011 used the same trace options as trial 010 with a fresh temporary identity. The Q25 presented its pairing request through a Settings notification. The dialog-based prototype recorded no confirmations and neither temple recorded a completed bond. Both temples acknowledged five presents and reported docked VBUS `0x21` with zero charger errors. The phone later logged left status `0x16` and right timeout `0x08`. The last distinct Mac samples were tick 71 left and tick 82 right with the cutoff flag clear. A later scan heard neither trial identity. The glasses stayed docked through the disconnect, so the run supplied no worn-wake result.

Authorized case readback recovered both RAM markers and both VBUS traces. VBUS was present on both sides at the final trace sample. The left had cleared its phone handle, while the right still recorded a handle. Both routes acknowledged normal boot and returned to case firmware `1.2.57`. No firmware was flashed. The pairing helper for the next trial listens on the phone using Android's Bluetooth API and matches the two complete manifest addresses. [Trial 011 receipt](evidence/hardware-mac-pairing-trial-011.json)

## 21.21. Auto-pair on the Q25 and repeat worn display wake

Build with `--pair-index 12 --live-log --run-ticks 720 --power-status --undock-trace`. Run `bash "$bench/run.sh" "$output" --hold --auto-pair` with the [bench inputs and Android SDK](firmware/standalone/hardware/README.md#run-on-the-qualified-development-pair). The first helper used an Android broadcast receiver that did not receive the request. The replacement polled pending consent requests on the Q25 and confirmed them through Android's Bluetooth API. After a lab app restart, both temporary bonds reached Android state 12 without a Pair tap. The successful run sent two confirmations per side. The subsequent per-bond guard compiled successfully and awaits a fresh physical pairing replay.

Both temples reported docked VBUS `0x21`, undocked VBUS `0x0c` with charger state `0x00`, and redocked VBUS `0x21` with constant-voltage charging state `0x11`. The charger error registers remained zero. The Q25 logged right status `0x13` shortly after undock, followed by reconnect about 6.3 seconds later. The left link and disconnect counters stayed steady through undock and redock. The right counters stayed steady through redock.

While the wearer had the glasses on, `watch-sleep` delivered black frame 5 to both temples. The first wake attempt produced no Band event and neither lens woke. The retry logged a physical index double-tap and restored the same stereo image as before sleep. The right and left acknowledged wake frame 6 after 343 and 656 ms, respectively, and the wearer confirmed both lenses. The charging result comes from the temple PMIC stream on the Mac. The phone's integrated charging display, proximity-triggered wake, and deeper sleep remain open. Both temples were reseated and the RAM session stayed held. No firmware was flashed. [Trial 012 receipt](evidence/hardware-mac-q25-autopair-wake-trial-012.json)

The closing case readback recovered valid boot and trace reports from both temples. Both stored one completed bond. The right recorded one encrypted reconnect and one deliberate disconnect attempt. The bench image requests that disconnect after the right bonds and acknowledges two frames. Its timing overlapped undock, so the observed drop cannot be assigned to VBUS loss. At the final stored samples the left reported VBUS `0x0c` and the right `0x21`. Those samples came from separate recovery handoffs. The live redock stream had already confirmed charging on both temples. Both normal-boot releases succeeded and both case routes returned to `1.2.57`.

## 21.22. Verify one Q25 confirmation per temple and trace two undocks

Build with `--pair-index 13 --live-log --run-ticks 720 --power-status --undock-trace` and run the [physical bench](firmware/standalone/hardware/README.md#run-on-the-qualified-development-pair) with `--hold --auto-pair`. The Q25 helper at `f295d4d` sent one successful pairing confirmation per temple. Both reached Android bond state 12. The helper completed its four-minute run and removed its temporary file from the Q25. No new confirmation appeared through either dock cycle.

Both temples reported VBUS `0x21 → 0x0c → 0x21 → 0x0c`. At the first removal the right live trace kept handle `0x0eff` and counters of one link and zero disconnects across the VBUS edge. The Q25 then logged one right `0x13` and reconnected 6.58 seconds later. The sequence matches the fixture's deliberate post-bond right disconnect. Trial 012's RAM report independently recorded the same deliberate step.

The second undock did not produce another right `0x13`. The Mac captured right-side HCI traffic at least 25 seconds past that edge. The right also reconnected during that interval. Q25 frame-ACK timeouts and retry cycles already occurred while docked and continued while undocked, including after a lab app restart. A fresh bilateral pattern after the first reconnect was attempted and remained unverified. This qualifies the single-confirmation guard and preserves the right disconnect sequence for diagnosis. The trial stayed held and no firmware was flashed. [Trial 013 receipt](evidence/hardware-mac-q25-single-confirm-trial-013.json)

The closing trial 013 readback recovered both valid RAM reports. The right recorded one deliberate disconnect attempt and 11 disconnects overall, and the left recorded zero deliberate attempts and 10 disconnects overall. The temples recorded 15 completed presentations on the right and four on the left. Both normal-boot releases and both case restores to `1.2.57` succeeded. No firmware was flashed.

## 21.23. Reproduce frame ACK timeouts with the deliberate disconnect disabled

Build with `--pair-index 14 --live-log --run-ticks 720 --power-status --undock-trace --no-forced-disconnect` and use the [physical bench](firmware/standalone/hardware/README.md#capture-live-temple-diagnostics-on-the-mac) with `--hold --auto-pair`. The right executable excluded the deliberate disconnect scheduler. Rebuilding trial 013 with the default option reproduced both original binaries byte for byte.

The Q25 logged two frame ACK timeouts while the glasses were docked. Both initial temporary bond attempts returned to Android state `BOND_NONE` after the helper had sent confirmation. The right bond failure preceded Q25 disconnect status `0x16`, after which the app suspended reconnect because the right was unpaired. The right's last pre-gap Mac sample still showed docked VBUS `0x21`. The left reported undocked VBUS `0x0c`, and the Mac saw no right sample at the edge. After a lab-app restart while still undocked, the right trace resumed with VBUS `0x0c`, one additional link and one additional disconnect. The right samples straddling the gap were about 42.6 seconds apart. That interval leaves the ordering of the right VBUS edge and link loss unverified.

The app logged another frame ACK timeout after the undocked restart. The right later acknowledged an undocked frame in 2927 ms, and the Q25 recorded no matching left frame ACK. The requested post-undock pattern did not receive verified bilateral ACKs. The Mac captured VBUS returning to `0x21` on both temples. Another Q25 frame ACK deadline expired across redock. These observations reproduce the frame ACK timeouts with the deliberate disconnect disabled. Initial bond failures and asymmetric ACKs occurred in the same run, so their contribution to the timeout remains open. The runner stayed held after both temples were reseated. No firmware was flashed. [Trial 014 receipt](evidence/hardware-mac-no-forced-disconnect-trial-014.json)

Trial 014 readback recovered valid reports from both temples. Both recorded zero deliberate disconnect attempts and zero completed bonds. The right recorded five completed presents and the left recorded two. Both routes restored normal boot on case firmware `1.2.57`.

## 21.24. Run two dock cycles in one held bench session

Build trial 015 with `--pair-index 15 --live-log --run-ticks 720 --power-status --undock-trace --no-forced-disconnect`. Run `python3 "$bench/session.py" --readback "$prior" --cycles 2 "$output"` as described in the [bench session guide](firmware/standalone/hardware/README.md#queue-a-ram-bench-session). The session validated trial 014's completed case recovery, booted trial 015, auto-paired both temples once, and wrote a new frame workload at baseline and after each movement. Raw Mac telemetry showed VBUS `0x21 → 0x0c → 0x21 → 0x0c → 0x21` on both sides. The runner recorded a partial right-only baseline and used the wearer's confirmation for the first undock while right telemetry was delayed. The second cycle used bilateral power samples for both stages.

The initial docked frame window and the first undock and redock windows logged frame ACK timeouts even though the Q25 helper reported both temples bonded. The app scheduled the first redock pattern outside its observation window. It eventually acknowledged frame 11 on both sides. In cycle 2, the undocked pattern was frame 12, acknowledged by the right in 667 ms and by the left in 833 ms. The wearer saw it in both lenses. The final redock produced bilateral ACKs on frame 13. The live link and disconnect counters stayed at nine and eight on each side through the second undock and redock. The last trial stayed held with both temples seated. No firmware was flashed. [Trial 015 receipt](evidence/hardware-mac-session-dock-trial-015.json)

The replay used session runner `ebe6d54`. The late-frame receipt update in `05aa267` was verified against the captured Q25 log. The [next run](#2125-chain-two-ram-trials-and-trace-the-first-frame-timeout) verified the handoff between two queued RAM images.

The closing trial 015 readback recovered valid reports from both temples. Each stored one bond, nine links, eight disconnects, and zero forced-disconnect attempts. The right recorded 13 completed presentations and the left recorded five. All received PRESENT records completed without a panel or scene error. The case restored both routes to `1.2.57` and both temples acknowledged normal boot.

## 21.25. Chain two RAM trials and trace the first frame timeout

Build trial 016 and trial 017 in fresh directories with `--live-log --run-ticks 720 --power-status --undock-trace --no-forced-disconnect` and pair indices 16 and 17. With both temples seated, run `python3 "$bench/session.py" --readback "$trial015" --cycles 1 "$trial016" "$trial017"`. The runner validates each case recovery before booting the next image and holds the final trial.

Trial 016's first scheduled frame queued 22 records and timed out after 8723 ms. The Q25 logged acknowledgments for ten right bands and four left bands. It sent the right PRESENT but recorded neither a right render ACK nor a left PRESENT send before that deadline. The right live stream subsequently showed a completed presentation. Docked pattern 2 later reached both temples, at 751 ms right and 935 ms left. The first bond attempts failed, both bonds subsequently completed, and frame ACK timeouts continued with both bonds active during the undock observation. The trial ended with 16 completed presentations on the right and three on the left. The RAM readback recorded zero deliberate disconnect attempts and zero PRESENT rejections or panel output errors. Both case routes restored normal boot at `1.2.57`. The same runner process then launched trial 017. [Trial 016 receipt](evidence/hardware-mac-session-trial-016.json)

Trial 017 reproduced the same first-frame failure after 8750 ms, 27 ms later than trial 016. Both Q25 traces logged ten right band ACKs, four left band ACKs, a right PRESENT send, and no left PRESENT send before the first timeout. Both first timeouts occurred while docked before any wearer action. In both runs, the first right live sample showed one completed presentation before the next Q25 frame was scheduled, even though the Q25 logged no right render ACK for the first frame. A later Mac-to-Q25 clock check measured the phone about 1.21 seconds behind the Mac. The sample establishes a completed right presentation but leaves the timing of the right ACK and the location of the loss open. The first pairing attempt was on opposite sides in the two trials. A stock radio or panel fault cannot be inferred from these traces. The lab app's send path ends the session when its replay window reports an unresolved image message. The next software trace should correlate each outstanding message ID and lens with the matching firmware ACK and host retry decision.

Trial 017 acknowledged the docked, undocked, and redocked patterns on both sides. The undocked frame ACK times were 631 ms right and 782 ms left. The right stayed at one link and zero disconnects through the complete RAM run, while the left recorded five links and four disconnects. Case readback recovered ten completed presentations on the right and nine on the left, with zero PRESENT rejections, panel output errors, or forced-disconnect attempts. Both normal-boot releases succeeded, both case routes restored to `1.2.57`, and regular Faceclaw reopened on the Q25. No firmware was flashed. [Trial 017 receipt](evidence/hardware-mac-session-trial-017.json)

## 21.26. Reproduce a first-frame ACK timeout with both devices emulated

Android API 37 ran the Faceclaw lab APK. Blackwall and Renode ran both G2 temples. The localhost bridge held only the first right-lens `PRESENT` ACK after the firmware generated it. With a 350 ms hold, Android accepted message ID 112, sent left `PRESENT`, and completed stereo output. With a 9,000 ms hold, the right guest captured the first frame, Android timed out without logging that ACK, and the phone sent no left `PRESENT` for frame 1. The app recovered and both eyes passed the later sleep, Neural Band fixture wake, menu, and exact restore checks. The bridge measured 350 ms and 9,001 ms holds. [Emulator receipt](evidence/android-first-present-ack-delay.json)

This reproduces the ordering seen in physical trials 016 and 017. The Android fixture schedules 20 records for the initial frame, versus 22 in those hardware trials. The 9 s delay is an injected condition. The physical source of the missing or late ACK and the exact deadline remain open.

Reuse the [Android lab setup](TOOLCHAIN.md#android-input-lab) and the Neural Band APK from 18.5. Run one case at a time. Use a fresh output path for the second run and replace `350` with `9000`.

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --neural-band-check \
  --right-present-ack-delay-ms 350 --output "$(mktemp -d)/ack-check"
```

Use the message ID in the bridge's `PRESENT_ACK_DELAYED` and `PRESENT_ACK_RELEASED` records to find its corresponding Android event in `phone-session.log`. Keep the raw Android log local. A disconnect discards a held ACK from the old link.

## 21.27. Identify the unresolved replay message and exercise press before hold

The new Android lab logs the image message that blocks the replay window. In the late-ACK emulator run, that was right-lens `PRESENT` ID 112, with required mask 2, received mask 0, and age 3,662 ms at the deadline. The replay window had five records. The message ID matched the bridge's held ACK exactly. This is the app decision for the injected emulator case. The hardware trials need the new phone trace to identify their own blocking message.

After recovery, the fixture added a middle-finger press before the hold and release. OCR found **System** and **Return to Home** on both virtual lenses. Dismissal restored both prior images byte for byte. Adding the missing press step alone did not reproduce the physical Band menu failure. [Receipt](evidence/android-standalone-replay-and-band-press.json)

Build the disposable emulator APK with the [replay and Band press overlay](firmware/standalone/hardware/README.md#add-first-frame-replay-diagnostics) and put Tesseract on PATH. Run a single Android and Blackwall session:

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --neural-band-check --band-press-before-hold \
  --right-present-ack-delay-ms 9000 --output "$(mktemp -d)/replay-and-press"
```

## 21.28. Stage both eyes before queueing either PRESENT

The standalone Android lab now stages bands on both eyes before it queues either `PRESENT`. The previous queue placed right `PRESENT` ahead of left bands, so an unresolved right ACK could fill the shared message window before left `PRESENT` was sent.

The emulator withheld the right ACK for 9,002 ms. Android sent right and left `PRESENT` one millisecond apart. Android received left ACK 122 at age 640 ms, before right ACK 121 hit the deadline at age 3,045 ms. The existing timeout still restarted the app's glasses session. Frame 2 then completed on both lenses. This qualifies the queue change under the injected delay. It leaves the physical cause of the missing right acknowledgment and the Q25 hardware result open. [Receipt](evidence/android-stage-stereo-before-present.json)

Apply the [stereo staging overlay](firmware/standalone/hardware/android/q25-stage-stereo-before-present.patch) to the disposable app after the other lab patches and rebuild the shared Kotlin AAR and APK. Run on the emulator:

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --first-frame-recovery-check \
  --right-present-ack-delay-ms 9000 --output "$(mktemp -d)/stereo-stage"
```

The arm64 Q25 lab build carrying both this change and the Band route trace was packaged locally. Verify the first affected frame and its retry with the physical Q25 before adopting the change into the companion app.

## 21.29. Compare the physical panel driver's PIO transfers in Blackwall

The emulator ran the checked-in JBD4010 row-write driver against a bounded MSPI0 capture fixture. Both builds wrote three frames with all 480 addresses in order and two zero tail bytes per row. Every packed pixel matched the independent expected frame. The black plane contained zero nonzero bytes. The sweep added four offset writes before centering. The packed frame hashes were identical across the two builds. [PIO capture receipt](evidence/emulator-panel-pio-and-edge-scanout.json)

An optional scanout fixture retained seeded dim rows at the top and bottom, using different seeds for each eye. It reproduced the reported appearance during the clean black frame by assumption. The model has no physical JBD4010 scanout, reset timing, or optics and does not predict whether the hardware sweep clears the symptom. [Replay instructions](firmware/standalone/hardware/panel/README.md#replay-the-panel-write-in-blackwall)

## 21.30. Check the right lens after the offset sweep

The right temple ran the RAM-only `offset-sweep` variant. The wearer confirmed that the top and bottom static was still visible and captured photos. Recovery read ten completed frames, 480 rows for the last frame, and the expected packed signatures for both black and border. The case restored its route and released default boot. The sweep alone did not eliminate the artifact. The check did not measure a change in intensity or observe the panel after power-down. [Hardware receipt](evidence/hardware-right-panel-offset-sweep.json)

In the photos, the artifact forms green bands parallel to and outside the intended rectangle. The wearer clarified that the bands contain varied static that appears still, and that it appears just outside the rendered frame. A perspective fit extrapolated from the inset rectangle places the band centers near the projected edges of the nominal 480-row image. The outer field was not calibrated, so the fit gives no reliable location relative to the usable panel boundary. Use visible markers at known rows near the perimeter to establish that relationship. [Photo-analysis receipt](evidence/hardware-right-panel-edge-photo-analysis.json)

## 21.31. Locate the right-lens static with panel row markers

The right-lens RAM probe showed the same center rectangle with three marker ticks above it and three below it. The wearer saw all six and reported that the static was just outside the shortest tick. The two shortest ticks occupied panel rows 2–5 and 474–477. This confirms that the outer markers are visible and locates the static close to the visible extremes of the transmitted plane. The outermost two rows on each side were still black, so the observation does not establish whether the static is inside or outside the addressable boundary. The wearer captured two photos.

Recovery read ten completed frames and all 480 rows in the last transfer. The black and marked-frame signatures matched the independent calculation. The case restored and released the default application. No firmware was flashed. The earlier unmarked images rebuilt byte for byte. [Hardware receipt](evidence/hardware-right-panel-row-markers.json) · [Build instructions](firmware/standalone/hardware/panel/README.md#locate-the-static-with-known-rows)

Both original photos put the broad static just outward of the shortest ticks. At the bottom, the short marker appears as a bump on the inner side of the static in each shot. A local green-channel comparison separates that short marker from the brighter band spanning the surrounding columns. The brightest parts of the two bands are farther out than the shortest markers. Some of the band and marker light blends in the photos. The optical projection is uncalibrated, so these observations still do not establish whether the source lies beyond the outermost addressable rows. [Photo-analysis receipt](evidence/hardware-right-panel-row-marker-photo-analysis.json)

## 21.32. Compare the static against the outermost transmitted rows

The right-lens RAM probe added two offset dashes to rows 0–1 and two to rows 478–479. The wearer saw the dashes directly against the inner edges of the static bands, with no visible overlap. This places the visible bands outward of the projected dashes on the first and last rows of our 480-row transfer. It does not establish whether the bands originate in panel scanout, the optics, or another part of the powered display.

Recovery read seven completed frames and the expected black and marked-frame signatures, with all 480 rows in the last transfer. The case restored and released the default application. No firmware was flashed. [Hardware receipt](evidence/hardware-right-panel-outermost-markers.json) · [Build instructions](firmware/standalone/hardware/panel/README.md#mark-the-first-and-last-two-rows)

In both original photos, the bands run outward of the centered ticks and extend across columns beyond the two offset dashes. The offset dashes are easiest to pick out along the inner edge of the lower band. The adjacent green features blend in the photos, so the wearer's live observation supplies the finer distinction at the boundary. The photos do not identify the source of the light. [Photo-analysis receipt](evidence/hardware-right-panel-outermost-marker-photo-analysis.json)

## 21.33. Compare a full-transfer border on the right lens

The right-lens RAM probe kept the offset sweep and alternated black with a four-pixel-wide border drawn directly at the edges of the 640 × 480 transfer. The wearer confirmed the border looked larger than the earlier inset rectangle and had the expected 4:3 shape. Matching its apparent size to regular Faceclaw was harder because Faceclaw uses depth. The wearer still saw static outward of the border.

Two photos show all four sides, with broader green bands at the top and bottom. The black-phase photo shows the two horizontal bands by themselves after the drawn border disappears. These observations demonstrate that the static persists with a verified black payload. The exact physical scanout boundary and source of the light remain open.

Recovery read 10 completed frames, all 480 rows in the last transfer, and the two expected packed-plane signatures. The case restored its route at firmware 1.2.57 and released normal boot. No flash was written. [Build and replay instructions](firmware/standalone/hardware/panel/README.md#show-a-full-640--480-border) · [Hardware receipt](evidence/hardware-right-panel-full-border.json)

## 21.34. Compare powered black with the right panel off

The right-lens RAM probe alternated a brief full-border cue, a powered black frame, and panel shutdown. The wearer reported that both bands disappeared with the panel off and were visible in both powered phases. The artifact depends on the powered display path. This check leaves open whether the light originates in panel scanout or is redirected by the optics.

Recovery read six completed transfers, including three powered black frames, and two verified shutdowns. The last sampled off status was `0x4012`, with both supply-active bits clear under mask `0x040c`. The black and cue signatures matched. The case restored its route at 1.2.57 and released normal boot. No flash was written. [Build and replay instructions](firmware/standalone/hardware/panel/README.md#compare-powered-black-with-the-panel-off) · [Hardware receipt](evidence/hardware-right-panel-black-vs-off.json)

## 21.35. Compare right-lens display output with both rails on

The RAM probe showed a border cue, then black with display output enabled, then the same black frame with display output disabled. The wearer saw both static bands with the border and with powered black. The view went completely blank after the JBD4010 display-disable command. Both bands returned with the next cue.

Recovery read ten transfers, including five enabled black frames, and four complete disabled intervals. The PMIC reported `0x4416` in both phases, with both rails active under mask `0x040c`. The expected cue and black signatures matched. Readback interrupted the probe during an enabled phase and released normal boot on case firmware 1.2.57. No flash was written. The result ties the artifact to enabled display output while leaving the origin of the light open. [Build and replay instructions](firmware/standalone/hardware/panel/README.md#disable-display-output-with-the-panel-rails-on) · [Hardware receipt](evidence/hardware-right-panel-emission-compare.json)

## 21.36. Prime the right lens with black before the offset sweep

The right-lens RAM variant added one complete black transfer and commit before the startup offset sweep. It kept the prior PIO writer, brightness, fixed center, and black/full-border viewing pattern. The wearer reported that both static bands were gone. This isolates the added startup transfer to the right-lens comparison. [Stock comparison and replay](firmware/standalone/hardware/panel/README.md#send-a-black-frame-before-the-startup-sweep)

The first case readback timed out on a partial bootloader beacon. A readback-only retry recovered the startup black signature and all 480 startup rows, plus 14 subsequent transfers with the expected black and border signatures. The case restored its route at 1.2.57 and released normal boot. No flash was written. [Hardware receipt](evidence/hardware-right-panel-startup-black.json)

## 21.37. Repeat the startup black transfer on the left lens

The case verified the qualified left board word `0x00a60501` before loading the same byte-identical startup-black image that cleared the right lens. The wearer confirmed both static bands were gone on the left. Readback verified all 480 startup rows and the expected black signature, then five viewing transfers with the expected black and full-border signatures. The case restored its route at 1.2.57 and released normal boot. No flash was written. [Stock comparison and replay](firmware/standalone/hardware/panel/README.md#send-a-black-frame-before-the-startup-sweep) · [Hardware receipt](evidence/hardware-left-panel-startup-black.json)

## 21.38. Integrate startup black into the standalone stereo driver

The standalone stereo build enables the same JBD4010 startup black transfer and offset sweep on both temples. Blackwall captured a zero-filled 480-row startup frame committed before the offset sweep. It independently checked all three later frames and found their packed pixels byte-identical to the sweep-only control. [Build and replay](firmware/standalone/hardware/panel/README.md#verify-startup-black-through-the-normal-packed-canvas)

The first Q25 frame timed out and subsequent connects timed out at the prelude. Both temporary bonds completed. The right temple read back one presentation and a valid 480-row startup transfer. The left did not receive a presentation and did not start its panel. The case restored normal boot on both sides. A local stereo pattern was then used to exercise the same integrated panel driver and normal pixel packing on both lenses without the phone transport.

The wearer saw the local pattern on both lenses together and reported that both lenses were clear. The case verified and selected the same RAM image on each side. Local trial readback timed out twice per side on a truncated UART register response. The normal bilateral case reset was acknowledged, and a fresh case session reported firmware 1.2.57 with both temples present. No firmware was flashed. [Bilateral receipt](evidence/hardware-stereo-panel-startup-black.json)

## 21.39. Trace physical G2 acknowledgments from emulated Android

A disposable Android API 37 guest used Bumble's loopback PacketStreamer bridge and the workstation's physical USB Bluetooth controller. The two G2 temples ran the integrated stereo firmware from RAM under fresh trial identities. The trace identified each physical connection from the controller's LE connection event. [Bumble physical-controller setup](https://google.github.io/bumble/platforms/android.html#connecting-a-custom-virtual-controller)

The initial security requests arrived 1 ms apart. Android sent Pairing Failed on the right and the left exchange later timed out. A separate sequential attempt did not complete either bond. Faceclaw accepted the prelude through its authentication fallback. For the first stereo frame with no injected delay, the bridge received right ACK 123 and left ACK 124, but the app reported a right deadline at an ACK age of 3,041 ms and did not accept the frame as stereo. A later baseline frame was accepted on the right and timed out waiting for the left.

After the baseline attempts, the bridge held the next right PRESENT ACK for 9,003 ms. The left ACK reached the bridge and was forwarded 2,864 ms after the right ACK arrived. Faceclaw reported a right deadline at 3,061 ms and did not confirm stereo recovery in the captured interval. Since the baseline also timed out, the injected run shows the bridge could vary the right ACK timing while observing both sides. It does not isolate the cause of the first-frame failure or confirm a clean bonded run.

Readback showed five completed presentations on the right and four on the left, zero completed bonds, and a verified 480-row startup-black transfer per side. Both temples returned to normal boot after readback, the disposable guest was closed, and Linux reclaimed its Bluetooth controller. No firmware was flashed. [Hybrid hardware receipt](evidence/hardware-android-emulator-physical-g2-ack.json)

## 21.40. Pair the physical temples one at a time in emulated Android

Trial 020 used the API 37 emulator and physical USB Bluetooth bridge from 21.39. The first left-only authentication still stalled. Android issued two distinct consent prompts for that temple, first at pairing context 0 and then at Secure Connections context 1. The previous helper accepted only the first. On a fresh left RAM boot, a single-device GATT helper subscribed to Faceclaw notifications and submitted the normal Faceclaw authentication frame. An address-scoped helper accepted both distinct consent prompts. Android reported the left bonded before any right RAM boot. The right had a transient GATT establishment failure on the first connection, then completed the same consent, key exchange, and bond sequence.

Both links re-encrypted from their saved bonds in Faceclaw and acknowledged app authentication. The prelude passed on the first session. No ACK was delayed. Frame 1 queued both `PRESENT` messages 1 ms apart. Faceclaw timed out on left draw-band ACK 119 at an age of 3,031 ms. The bridge later captured right presentation ACK 123. The following retries also timed out, with different left-band and right-`PRESENT` deadlines. Pairing and prelude are verified, while a first stereo frame accepted by Faceclaw on both sides remains open.

Readback showed one completed bond, six encrypted reconnects, six completed presentations, and a valid 480-row startup black transfer on each temple. It did not establish that Android accepted a matched stereo frame. The unattended check had no wearer observation. The case restored and released normal firmware on both temples, and the USB radio returned to Linux. No firmware was flashed. [Sequential pairing receipt](evidence/hardware-android-emulator-physical-g2-sequential.json)

## 21.41. Trace the left draw-band ACK deadline in trial 020

Replayed the saved trial 020 app and Bluetooth bridge observations offline. The app's PHY callbacks, matched to the trial manifest by address, show the right negotiated LE 2M before frame 1. The left still read LE 1M on the third request, about three seconds before the timeout. The bridge capture has no connection interval data. The standalone encoder deliberately caps its ATT MTU input at 23 for the Netsim path, so the following large bands were submitted as many small GATT writes even on physical radios. The app's short write duration measures submission to Android.

| Frame 1 band | ATT writes | App observation |
| --- | ---: | --- |
| Left 117 | 29 | ACK at 666 ms |
| Left 118 | 38 | ACK at 1,371 ms, 720 ms after 117 |
| Left 119 | 91 | App submitted 1,819 bytes in 38 ms. Replay selected 119 with ACK mask zero at 3,031 ms. |
| Right 109 | 91 | ACK at 1,194 ms, 689 ms after right 108 |

The write batches match the band IDs by send order. The left 119 replay came 1,698 ms after left 118's ACK. Extrapolating the observed 720 ms gap for the prior 38-write left band to 91 writes gives 1,724 ms. That is enough to cross the deadline even with every piece delivered. This supports a delivery backlog as the working explanation. The arithmetic estimates the combined write-to-ACK cost from one neighboring band. It cannot establish loss, PHY causality, or where the missing time accrued. The original bridge only recognized ACKs whose decoded length and checksum matched PRESENT. It could see right 123 and would skip any notification for left 119. `ordered-tail` means 119 was the image record selected from the replay tail. It does not identify which end started the replay decision. [Redacted timing receipt](evidence/hardware-trial-020-left-band-ack-trace.json)

OpenCFW's reconstructed Apollo host queues ACL traffic, tracks per-link outstanding fragment counts, and signals backpressure at its limit. Its reconstructed stock fast profile encodes 15–30 ms with zero peripheral latency. Rev 44 and Rev 45 enable LE 2M and set the fast profile to 7.5 ms and zero peripheral latency. Both patched firmware pins keep recent transport ACK metadata and can repeat it when capacity permits. Standalone sends one ACK when a record has been decoded and applied, through its direct SPI/HCI adapter. Rev 44/45 wake batching and resource retention reduce wake traffic, while this trial sends independently compressed flattened draw bands. These source differences are candidates for controlled comparisons. [OpenCFW ACL send](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/ble/ble-hci/display_ble_hci_acl_send.c) · [OpenCFW profiles](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/ble/ble-conn/display_ble_conn_param_profile_records_20261017.c) · [Rev 44 ACK history](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/message_transport.c#L88) · [Rev 45 ACK history](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/message_transport.c#L88) · [Rev 44 profile](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/patch_compress.py#L559) · [Rev 45 profile](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/patch_compress.py#L559)

For the next RAM-only rerun, place [the ACK trace observer](firmware/standalone/hardware/stereo/ack_wire_trace.py) alongside the trial 020 Bumble bridge. In the bridge, import `AckWireTrace` from `ack_wire_trace`, instantiate `ack_trace = AckWireTrace(sides, emit)` before creating `Forward` instances, and call `ack_trace.observe(raw, self.inbound)` immediately before forwarding each unchanged H4 packet. Keep both forwarders on the same observer. Its timestamps use the existing bridge clock. The synthetic H4 replay exercised write boundaries, the ACK split across three ACL packets, sequence gaps, a reused connection handle, ACL completion counts, ATT MTU exchange, PHY and connection interval events.

Keep the first rerun on the same bonded workload, with no ACK delay or deliberate disconnect. For the unresolved message and the band before it, compare Android write and ACK ages, bridge write first/last, the matching ACK notification by link, message and lens, and connection interval/PHY and ACL completions. An early outgoing write tail and missing return ACK narrows the search to the air or temple. Add temple receive/decode/ACK-submit milestones if that occurs. An ACK at the bridge before the app deadline narrows it to the return path through Android and the app. A late outgoing write tail exposes host scheduling delay. Record a matched first stereo frame on the same workload before comparing regular Rev 44/45 wake traffic or altering the send window. No new hardware run was made for this checkpoint.

## 21.42. Trace the left draw band and cold PRESENT on the physical Q25

Trial 021 used the Mac USB case and the physical Q25 over wireless ADB. Both temples stayed docked. The case verified both startup-black RAM images and returned to 1.2.57 after each boot. The deliberate right disconnect was disabled. Use the [Q25 HCI procedure](firmware/standalone/hardware/README.md#trace-display-acks-on-the-physical-q25) with the original lab scheduling and capture the first three frame attempts. The app reached display mode, while the pairing helper observed consent followed by unbonded state on the initial attempts. Bilateral OS bonding was not verified. The Q25 and both temples reached LE 2M in both directions. The measured writes used 15 ms connection intervals and peripheral latency 1, versus the 7.5 ms zero-latency fast profile configured in Rev 44/45. ATT exchanged a 64-byte MTU, and the lab encoder still used its 23-byte cap.

The first frame timed out after 9,168 ms. It had only submitted four small left bands, IDs 114–117, and each one matched a controller and app ACK. Trial 020's ID 119 was from the staged emulator workload. The equivalent 91-write left band appeared on the Q25 retry as ID 148, with 1,819 encoded bytes. The app reported an ACK age of 4,256 ms. The Q25 started sending it at HCI 1,283 ms after the app completed its write batch. Sending all 91 writes at HCI took 2,850 ms, with 90 completed-packet credits observed between the first and last writes. The ACK returned 118 ms after the write tail and the app matched it 5 ms later. The corresponding 91-write right band in frame 1 took 2,985 ms at HCI and 90 ms from tail to ACK. The capture matched 52 complete display records to 52 return ACKs by side, connection and message ID. No write sequence gap appeared. This measures similar host-to-controller pacing on both eyes, even with LE 2M. [Trial 021 receipt](evidence/hardware-mac-q25-trial-021-ack.json)

The frame deadlines tracked late `PRESENT` ACKs. On frame 1 the right `PRESENT` ACK 113 returned 11,189 ms after its final write and 8,077 ms after the app timeout. On frame 2 the right `PRESENT` ACK 141 returned after 105 ms on the same connection. The app then delivered and acknowledged all ten left bands, including 148, but left `PRESENT` ACK 152 arrived 11,234 ms after its final write and 8,139 ms after the next timeout. After a right reconnect, frame 3 repeated the long right `PRESENT` interval at 11,160 ms. The RAM build starts the panel and performs the black transfer and offset sweep within the `PRESENT` path before it sends that ACK. The cold-versus-warm timing makes that startup path the next interval to instrument. The trace does not yet attribute the 11 seconds to any individual panel step. Keep startup black enabled and time panel power, black commit, sweep, and final frame commit separately. The Rev 44/45 wake and transport baseline remains a separate comparison against the same workload.

The app accepted a right frame on the retry. It accepted no stereo frame during the three-frame capture. Full Q25 HCI logging was returned to its previous setting and Bluetooth was verified on. Both temples were left held in RAM. No flash was written and there was no wearer check.

## 21.43. Measure cold panel startup on both RAM temples

Read back trial 021 from both seated temples. Both reported the expected all-black signature and all 480 startup rows. The firmware counted one left and four right presentation ACKs across the held session, with zero completed bonds per temple. Both case routes were restored to 1.2.57 and normal boot was released.

Trial 022 used that same Mac and Q25 with startup black and the openCFW offset sweep enabled. The forced right disconnect remained disabled. Build and run the [panel timing variant](firmware/standalone/hardware/README.md#time-cold-panel-startup-on-both-temples) and keep it held after both Mac advertisements arrive. Each temple recorded its first completed cold presentation against the existing 32,768 Hz crystal timer. These are temple-side durations through the successful panel commit, including the transfer where applicable. [Trial 022 receipt](evidence/hardware-mac-q25-trial-022-panel-timing.json)

| Phase | Left | Right |
| --- | ---: | ---: |
| Power and reset setup | 1,364.9 ms | 3,321.4 ms |
| Startup black transfer and commit | 40.7 ms | 40.9 ms |
| Offset sweep through centering and enable | 13.0 ms | 663.8 ms |
| Final visible frame transfer and commit | 51.4 ms | 51.6 ms |
| Between the measured phases | 137.6 ms | 7,035.8 ms |
| Total | 1,607.7 ms | 11,113.5 ms |

The roughly 9.5-second difference is concentrated in power setup, the sweep, and the gaps around the black transfer. The right sweep's five nominal 1 ms waits averaged about 133 ms each when the sweep duration is divided by five. Its 53 nominal milliseconds of reset and settling waits outside the timed phases map to roughly the same 133 ms per nominal millisecond. On the left those two regions averaged about 2.6 ms per nominal millisecond. The measurements implicate the shared `panel_delay()` path. They are consistent with its loop bound expiring while the DWT cycle counter is stalled or advancing too slowly. This build did not record counter progress or the exit condition of individual waits. Use the crystal clock to verify those waits or time each delay directly before changing their programmed duration. Preserve the startup-black transfer and commit order.

The Q25 pairing helper submitted confirmations for both addresses, but bilateral OS bonding was not verified. I restarted the lab app once after it suspended reconnect. The Q25 later acknowledged both sides of frames 3 and 4. Frame 4 ACK ages were 777 ms on the right and 978 ms on the left. The timing advertisements do not identify the app frame, so these app ages are recorded separately. Neither lens received a wearer check. The trial is held in RAM for later readback. No flash was written.

## 21.44. Run both panels with crystal-clock startup waits

Trial 022 case readback matched the live timing ticks on both temples and confirmed the 480-row startup-black transfer and expected packed black signature on both. The case restored both routes at 1.2.57 and released normal boot. The rebuilt timing control with crystal waits disabled reproduced both trial 022 RAM images byte for byte.

Trial 023 ran on the Mac and Q25 with `--live-log --panel-timing --panel-crystal-delays --run-ticks 720 --no-forced-disconnect`. The resident 32,768 Hz timer covered the existing power-up and JBD4010 command delays. The startup black transfer still committed before the offset sweep. The RAM build used one temporary advertised pair serial and a distinct test Bluetooth address per temple. [Bench procedure](firmware/standalone/hardware/README.md#time-cold-panel-startup-on-both-temples)

| Phase | Left | Right |
| --- | ---: | ---: |
| Power and reset setup | 27.8 ms | 27.8 ms |
| Startup black transfer and commit | 40.8 ms | 40.9 ms |
| Offset sweep through centering and enable | 5.2 ms | 5.2 ms |
| Final visible frame transfer and commit | 51.4 ms | 51.6 ms |
| Between the measured phases | 53.2 ms | 53.1 ms |
| Total | 178.3 ms | 178.6 ms |

The crystal waits reduced the right total from 11.11 s to 178.6 ms and the left total from 1.61 s to 178.3 ms. Transfer times stayed within 1 ms of trial 022. The Q25 acknowledged the first frame on both sides at 6,083 ms right and 8,020 ms left. The next frame acknowledged at 773 ms right and 923 ms left. The fresh wearer-check pattern also acknowledged on both links at 612 ms right and 764 ms left. There was no wearer report during 023. Bilateral Android bonding was not verified. The RAM session was held after capture and later read back in 21.45. No flash was written. [Trial 023 receipt](evidence/hardware-mac-q25-trial-023-crystal-panel.json)

## 21.45. Repeat the crystal-clock test and check both lenses while worn

Trial 023 lost both Q25 links with status `0x08` 100 ms apart. The lab app restart did not reconnect. Both docked case readbacks matched the crystal timing samples and recovered the startup-black signature and all 480 rows. Both temples recorded seven completed presentations and zero transport errors. Both case routes restored at 1.2.57 and normal boot was released. The cause of the link loss remains open. [Trial 023 receipt](evidence/hardware-mac-q25-trial-023-crystal-panel.json)

Trial 024 used the same crystal and startup-black settings, a fresh temporary pair identity, and the Mac with the physical Q25. The cold panel runs measured 178.3 ms on the left and 178.7 ms on the right. The Q25 acknowledged the initial pattern bilaterally. On the first wearer check, only the right showed the pattern and the right had no edge static. The lab then queued a fresh pattern burst and acknowledged both sides of frame 7 at 431 ms right and 593 ms left. The wearer saw the pattern in both lenses and confirmed no static at the top or bottom of either lens. The initial left-eye visibility issue remains unexplained. Trial 024 remained held in RAM with no flash writes. [Trial 024 receipt](evidence/hardware-mac-q25-trial-024-wearer.json)

The wearer later described a right-only, both, left-only, both sequence. The Q25 log showed alternating left, right, left, right, left disconnects with reason `0x16`, followed by the affected link reconnecting in 3–11 seconds and the app acknowledging another bilateral frame. In the timestamped Bluetooth stack log, a right and a left Secure Connections attempt each received consent context 1 about 30 seconds before authentication failed. The Q25 dropped the corresponding link within 52 ms of each failure. A later right attempt reached `BOND_BONDED`, while a left bond was not observed in this capture. The RAM app blanks and powers down the affected display when it processes a disconnect. The pairing and display behavior together explain how the eyes can alternate. The wearer report has no per-eye timestamps to match every transition. Keep trial 024 held. The Mac confirmed both USB case contacts seated, and no readback was started. [Trial 024 correlation](evidence/hardware-mac-q25-trial-024-wearer.json) · [Bluetooth reason codes](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-61/out/en/architecture%2C-change-history%2C-and-conventions/controller-error-codes.html)

## 21.46. Bond the Q25 temples in sequence and check worn stability

Read back trial 024 with both temples seated. Each side matched its live panel timing and had the expected 480-row startup-black signature and ten completed presentations. The left had zero completed bonds and the right had one. The case restored both routes and released normal boot at 1.2.57. [Trial 024 receipt](evidence/hardware-mac-q25-trial-024-wearer.json)

Trial 025 used the Mac, physical Q25, crystal delays, and startup black. The [sequential runner](firmware/standalone/hardware/README.md#bond-the-q25-test-temples-one-at-a-time) booted the left first. The Q25 helper accepted consent contexts 0 and 1 once each, then Android reported the left bonded. The runner booted the right and repeated the same check. Both succeeded on their first attempt. The stereo app only opened after both bonds completed. It acknowledged app authentication on both sides and delivered the first two frames bilaterally. The first cold panel presentations took 178.3 ms left and 178.7 ms right.

The wearer confirmed both lenses showed the initial pattern. The USB case contacts verified undocked at both ends of the roughly one-minute worn check. The app logged no link drops or frame ACK timeouts in the capture. Both sides acknowledged a fresh pattern at the end, at 723 ms right and 995 ms left, 126,483 ms after the preceding bilateral frame ACK. The wearer confirmed both lenses stayed on throughout the minute without alternating. This verifies the paired worn interval on the Mac and Q25. Trial 025 remained held in RAM and no flash was written. [Trial 025 receipt](evidence/hardware-mac-q25-trial-025-sequential-worn.json)

## 21.47. Capture the two-link loss in extended trial 026

Trial 025 readback matched the live timings and verified one bond, one encrypted reconnect, three presentations, and all 480 startup-black rows on each side. The case released normal boot on both temples at 1.2.57. [Trial 025 receipt](evidence/hardware-mac-q25-trial-025-sequential-worn.json)

Trial 026 used `--live-log --run-ticks 1200 --power-status --undock-trace --panel-crystal-delays --no-forced-disconnect` and the sequential Q25 runner. Both temples accepted consent contexts 0 and 1 and bonded in sequence. The app authenticated to both and acknowledged three stereo frames. The physical Neural Band connected. Both temples last advertised docked VBUS `0x21`, charge state `0x03`, zero charger errors, and no cutoff flag.

The Q25 reported connection timeout `0x08` on the left 176.707 seconds after app authentication succeeded and on the right 111 ms later. No undocked VBUS sample was seen. The Mac confirmed both contacts seated after the timeouts. Neither trial identity appeared in a ten-second Mac rescan, and a Q25 lab restart did not reconnect. The wearer checked after the link loss and saw no pattern. The planned worn wake was not exercised in this run.

Authorized readback recovered the RAM reports and confirmed one bond and one encrypted reconnect per temple. Both final snapshots still held VBUS `0x21` and a phone handle. Neither temple's disconnect count advanced from the last live sample, and neither recorded a transport error. This resembles the retained-handle loss on trial 009, while the cause remains open. Both normal-boot releases and case route restores verified. No flash was written. [Trial 026 receipt](evidence/hardware-mac-q25-trial-026-docked-link-loss.json)

## 21.48. Keep stereo delivery through undock, worn Band wake, and redock

The authorized retry used the same 1,200-tick RAM build options as trial 026 and a fresh trial 027 identity. The Q25 accepted both consent contexts on each side and verified the left bond before the right RAM boot. Both links passed the app authentication check and delivered docked stereo frames. The Mac captured VBUS `0x21` docked, `0x0c` and charger state `0x00` on both sides after physical undock, and `0x21` with constant-voltage charging `0x11` on both sides on redock. HCI link handles and link and disconnect counts stayed steady across the power events. Charger error bytes stayed zero.

The wearer could see the pattern in both lenses after undock. A fresh undocked pattern was acknowledged in 659 ms right and 916 ms left. A Q25 lab `watch-sleep` message sent a black frame, and the wearer confirmed both lenses went dark. The physical Neural Band reported an index double-tap as `source=device`. The Q25 sent the same expected per-eye frame hashes as before sleep. Both temples acknowledged the restored pattern 707 ms right and 950 ms left after the gesture, and the wearer saw it in both lenses. This exercised display wake with an actual Band gesture while worn. Proximity-triggered and deeper sleep wake were outside this check.

The wearer reseated both temples. The Mac verified both case contacts and the Q25 acknowledged fresh redock frames on both sides. The last bilateral ACK was 182.304 seconds after app authentication, beyond the 176.707-second failure point in trial 026. Test frames were sent during the transition checks, so this run does not establish idle docked survival for the same duration. The app log had no link drops or frame ACK timeouts. Trial 027 was held after the live test.

Closing readback recovered one completed bond, one encrypted reconnect, ten presentation ACKs, and a matching 480-row startup-black transfer on each temple. Both transport error fields and forced-disconnect counters were zero. The separate case recovery snapshots ended at VBUS `0x21` on the left and `0x0c` on the right. Bilateral redock charging was verified earlier by the live trace. Both temples acknowledged normal boot and both case routes restored. A fresh USB query reported case 1.2.57 and both contacts seated. Regular Faceclaw returned to the foreground on the Q25. No flash was written. [Trial 027 receipt](evidence/hardware-mac-q25-trial-027-dock-wake.json)

## 21.49. Compare docked idle against periodic stereo frames

Linux bench trials 028 and 029 used the physical Q25 and the same case and temple pair as each other. Build each fresh identity with `--live-log --run-ticks 1200 --power-status --undock-trace --panel-crystal-delays --no-forced-disconnect`, using the pinned Cordio archive and zlib source. Run each with `run.sh OUTPUT --hold --sequential-pair`. Use the initial lab workload and wait for both ACKs for action 1. Keep both temples seated. In the idle run, send no additional workload until the final probe. In the active run, send one fresh action every 15 seconds after the initial bilateral display ACK. Send each single-frame action through the lab workload file as `burst N N`. Use the Q25 app log and [HCI trace procedure](firmware/standalone/hardware/README.md#trace-display-acks-on-the-physical-q25). At the end, create `viewer.done` for bilateral readback and normal boot.

Both runs completed the sequential bonds and recovered stereo on their third app frame attempt after two startup frame ACK timeouts. The idle run then lost the left link at 155.538 seconds after the successful bilateral app authentication and the right 161 ms later, according to Q25 HCI. Both reported reason `0x08`. Both negotiated 15 ms intervals, peripheral latency 1, and a 5-second supervision timeout on the links that failed. The last live PMIC sample for each temple reported VBUS present, with a transient right VBUS-absent sample earlier in the hold. Neither temple acknowledged the final probe. Both readbacks retained the phone handle and the last live disconnect count, with no reported transport error.

The active control also lost both links with reason `0x08`, at 155.415 seconds on the left and 119 ms later on the right, according to Q25 HCI. Nine periodic actions received bilateral ACKs. The last was frame 13 at 148.202 seconds after authentication. Both last live PMIC samples reported VBUS present, and neither side published a VBUS-absent sample during the active observation. Periodic frames did not prevent the timeout under these conditions. The paired failure reappeared on Linux after the earlier Mac observation. Neither final probe was acknowledged. The idle probe was about 274 seconds after the successful authentication because its timer started at the first auth, before the startup retries. The active probe was about 300 seconds after the successful auth. Each used a fresh pattern. Both active readbacks also retained the phone handle and the last live disconnect count, with zero transport errors. Readbacks verified the 480-row startup black, restored both case routes, and released both temples to normal boot. The case confirmed both contacts seated, and Q25 Bluetooth and regular Faceclaw were restored. No flash was written. The cause remains open. [Trials 028–029 receipt](evidence/hardware-linux-q25-docked-idle-active-028-029.json)

## 21.50. Trace temple controller reads through the paired docked timeout

Offline Thumb disassembly of the pinned stock 2.3.2.14 Apollo main identified the controller read routine at `0x550dc2`. It checks READY after accepting the SPI header and has a bounded retry path for invalid or empty headers. The standalone hardware routine checks READY before the header and proceeds to the payload once the header is valid. The physical test adds counters and one post-header READY sample without changing the read decisions. [Trace build and readback](firmware/standalone/hardware/README.md#read-controller-spi-ingress-from-ram)

Both Linux/Q25 RAM builds used `--hci-read-trace --undock-trace --run-ticks 1200 --panel-crystal-delays --no-forced-disconnect`. Trial 030 also used `--live-log --power-status`. Trial 031 left those two options off and kept the same PMIC VBUS snapshots in RAM. Run each with a fresh identity and `run.sh OUTPUT --hold --sequential-pair`. Leave both temples docked and idle after bilateral ACKs for action 1. Capture Q25 HCI and read back both RAM reports after the paired drop or 210 seconds from authentication. With tracing disabled, rebuilding trial 028 produced byte-identical images to the original.

In trial 030, Q25 HCI reported `0x08` on the left at 155.095 seconds after the authentication that led to the baseline frame, and on the right 115 ms later. Both temple traces were valid. Across 912 left and 1,768 right SPI headers, there were zero invalid or empty headers, post-header READY-low samples, RX FIFO timeouts, buffer overflows, or malformed H4 frames. The trace registered the left's two and the right's one earlier disconnects. Every assembled disconnect also reached the application disconnect handler, and neither temple saw a new disconnect after the paired timeout. Both retained phone handles in the final RAM snapshot. Both radios had returned LE Set Advertising Data completions, including the last complete packets captured before readback.

Trial 031 bonded both temples and encountered five startup frame ACK timeouts. The first bilateral ACK landed during closing readback, after the 160-second startup observation ended. This attempt therefore did not test docked idle survival. Its two SPI traces remained valid and showed zero receive anomalies. A fresh no-broadcast retry extended the startup window to 230 seconds.

Trial 032 passed the baseline and reproduced Q25 HCI reason `0x08` at 155.594 seconds left and 155.727 seconds right. Each controller had a single LE Set Advertising Data completion at startup. There were no periodic updates during the idle hold. Both raw disconnect counts still matched the earlier disconnects handled by the temple application, and both phone handles remained in RAM. Across the two completed comparisons, both temples recorded 5,238 SPI header reads with zero receive anomalies. Diagnostic broadcasts were unnecessary for reproduction. The trace checked attempted reads and fully assembled packets. It cannot distinguish an event that the controller never generated from a pending event that never raised host-visible READY. Both case routes and installed firmware boots verified after every run. Both temples ended seated, regular Faceclaw and Q25 Bluetooth were restored, and no flash was written. [Trials 030–032 receipt](evidence/hardware-linux-q25-hci-read-trials-030-032.json)

## 21.51. Reproduce the link timeout during active custom stereo

The focused check uses the physical Q25, its Faceclaw Neural Band Trace lab APK, and both standalone applications loaded in ITCM. Retain the existing case boot and radio infrastructure. Pin the firmware build to `44d018f`, the lab APK to SHA-256 `b0105d4b7d073bfa18ed962d9140807b8ddbca44b1c20825f2bbec150aaf9c10`, and the existing Cordio and zlib dependencies. No vendor application image or assembly is an input. There is no SPI READY experiment, injected ACK delay, forced disconnect, live diagnostic broadcast, idle observation, or sleep check.

Build a fresh pair using `--undock-trace --run-ticks 1200 --panel-crystal-delays --no-forced-disconnect`. Here `--undock-trace` only retains the PMIC and existing event snapshots in RAM. Launch `run.sh OUTPUT --hold --sequential-pair`. Wait for the initial action 1 frame's left and right ACKs. Write `burst N N` to the lab workload file every 15 seconds with successive action IDs starting at 2. Capture Q25 HCI and application logs. A paired `0x08` timeout after successful stereo reproduces the failure. If stereo and both links survive through 195 seconds from the successful app authentication, send one final fresh pattern and record the result as a bounded non-reproduction. Keep workload traffic active until either criterion, then release via `viewer.done` and verify both RAM readbacks and normal boots.

The preliminary reduced build in trial 033 bonded both temples but stopped at the prelude deadline, before stereo. With the PMIC snapshot configuration above, trial 035 authenticated both temples and received thirteen bilateral frame ACKs. The last came at 166.869 seconds. Q25 HCI then recorded reason `0x08` at 176.932 seconds left and 177.052 seconds right. Readbacks verified the custom RAM boots, 480 startup-black rows and thirteen presentation ACKs per side, retained phone handles, and zero transport errors. Both normal boots and case routes were restored. The paired timeout reproduced during active delivery. [Trial 035 receipt and trial 034 build pins](evidence/hardware-linux-q25-custom-active-035.json)

## 21.52. Prepare the wearer check for Band wake and clean stereo

Build a separate fresh RAM identity using the same configuration and Faceclaw lab APK as 21.51. Have the wearer ready before boot because the link-loss window is short. Bring up the sequentially bonded lab session, verify its initial stereo frame, and confirm the physical Band is connected in the lab app. Undock once and wear the glasses for the display check.

Run `python3 firmware/standalone/hardware/stereo/band_display_check.py OUTPUT` with the bench's Q25 environment set. The helper primes action 2, then uses the existing Faceclaw shell display-off request to show black. The lab setting disables EvenHub suspension while the display is off. There is no firmware, radio, or system sleep transition in this check. After the black frame is acknowledged, the wearer taps index finger to thumb twice once in quick succession. The helper requires the physical `source=device` gesture and matching bilateral ACKs for the wake frame before sending action 21. Its logical hashes are `00b68dc5` left and `362e8dc5` right. Its expected packed panel hashes are `46b18dcd` left and `a4907dcd` right.

Have the wearer confirm that the displays wake together and that each eye shows both green shapes cleanly with no static bands at the top or bottom. Compare the final panel hashes and startup-black readback after both temples are reseated. Verify normal boot and case route restoration. Promote to the physical Band baseline only after the physical gesture, bilateral ACKs and panel hashes, visual confirmation, and normal boot are all recorded. Trial 034 reached the bilateral black frame, but the Band rejected the lab app's stored identity. The lab app and regular Faceclaw use different Band identities. The session did not receive a physical gesture and did not re-claim the Band. At the wearer's request, the lab injected `band-double-tap` through the existing fixture while the temple applications remained in RAM. Frame 7 woke both displays. Frame 8 delivered action 21, with acknowledgments at 711 ms right and 893 ms left. The wearer confirmed both displays appeared cleanly with no noise. The panel readbacks matched the two expected hashes and reported all 480 startup-black rows and zero transport errors. Both normal boots and case routes restored. The case verified both contacts seated, and regular Faceclaw reopened. No flash was written.

Use `band_display_check.py OUTPUT --simulate` for the accepted simulated-input baseline on physical displays. It requires the fixture-tagged gesture, the matching wake frame, and the fresh action 21 ACKs. Trial 034 used a simulated gesture source. [Simulated-input baseline receipt](evidence/hardware-linux-q25-band-fixture-baseline-034.json)

Trial 036 passed the physical Band baseline. The lab claim received the ownership confirmation and the Band accepted the new key, but link setup stalled on Establishing trust. Restarting the lab app reconnected using the saved identity without another claim. The fresh standalone trial retained that connection. The wearer undocked and wore the glasses, then used one real index double-tap after both displays acknowledged black. The lab recorded `source=device` and both eyes acknowledged the wake frame at 557 ms right and 754 ms left from the frame source. The new action 21 frame was acknowledged at 622 ms right and 789 ms left. The wearer confirmed the gesture woke the displays and both showed the pattern without static. The packed panel hashes matched on both sides, all 480 startup-black rows were present, and transport errors were zero. Both temple boots and case routes restored, both contacts were seated, and regular Faceclaw reopened. This is a display wake baseline. No flash was written. [Physical Band baseline receipt](evidence/hardware-linux-q25-physical-band-baseline-036.json)

## 21.53. Compare periodic stereo with both temples out of the case

Update the regular Q25 Faceclaw package in place to Lab Mode revision `3b83ebc7eca45b3cfc769590dd31e8c1c5c139aa`, version code 9018. Verify that the APK signer matches the installed app, then compare the exported daily settings before and after the update. Use the same pinned physical replay dependencies as 21.51. For trial 037 use firmware revision `94b5cddd1675a2d5da4cd81685bce5551c687051` and build both images with `--pair-index 37 --undock-trace --run-ticks 1200 --panel-crystal-delays --no-forced-disconnect`. Assign a fresh pair index for a new run.

Load the two images in RAM with the hold and sequential-pair workflow from 21.51. Point the Q25 launcher at `com.faceclaw.app` and configure the manifest's temporary addresses in its lab profile after pairing both temples. Leave the Neural Band charging and disable Band input in the lab profile. Start Q25 HCI and application logs at pairing. After both temples authenticate and acknowledge the first standalone pattern, select **Send test frame** in the phone overflow menu at a target cadence of 15 seconds. Count each action 21 or 22 only when both temples report the same frame ID. Once the wearer removes both temples, confirm both contacts absent through case telemetry. Maintain active delivery for about 195 seconds or until the Q25 reports a paired timeout. Confirm one more fresh bilateral frame at the end of a timeout-free observation. Keep the contact samples on either side of any timeout. Reseat both temples before reading RAM and releasing both normal boots. Restore the ordinary app profile and Q25 Bluetooth logging settings.

Trial 037 received 36 bilateral Lab Mode patterns in all. The first both-out case sample was 340.642 seconds after bilateral authentication. Both temples acknowledged 14 patterns during the next 205.512 seconds, including final frame 38. The wearer saw the bright square updating and reported no drops. Q25 HCI and Android logs recorded zero disconnects for the two test links after authentication, and the app recorded zero post-baseline frame ACK timeouts. Both RAM reports retained their phone handle, confirmed 38 presentation ACKs and all 480 startup-black rows per side, and recorded zero transport errors. Both temples returned to installed firmware and the case routes restored. The Q25 returned to the daily profile with exported settings matching the pre-install backup. No flash was written. This is a bounded non-reproduction. The temples were still seated during the earlier 177-second timeout window, and the Q25 app build differs from trial 035. The cause and an early-undock comparison across that window remain open. [Trial 037 receipt](evidence/hardware-linux-q25-regular-lab-undocked-037.json)

For the early-undock repeat, use the same installed Lab Mode APK. Cue removal as soon as the first frame receives both render ACKs. Confirm both contacts absent before the earlier 176.932–177.052 second timeout window, measured from bilateral authentication. Require case contact samples and fresh bilateral ACKs on both sides of that window. Continue the same workload for at least 195 seconds after the first both-out sample and send one final fresh pattern if both links are still up.

Trial 038 used firmware revision `d9b3de8c2aca41052d05e8062d9c1f1026d7c106` and pair index 38 with the other build flags above. The firmware source and Q25 APK matched the trial 037 configuration. The first stereo frame was acknowledged at 8.593 seconds from bilateral authentication. The case first confirmed both temples out at 29.125 seconds and sampled both out at 169.584 and 179.798 seconds, bracketing the prior timeout. Both temples acknowledged fresh frames at 174.362 and 186.000 seconds and 14 patterns during the out-of-case observation, ending with frame 18 at 231.332 seconds. Q25 HCI and Android logs recorded zero disconnects after authentication and zero post-baseline frame ACK timeouts. Both RAM readbacks recorded 18 presentations, all 480 startup-black rows, and zero transport errors. The case routes, normal firmware boots, and the Q25 daily profile restored. No flash was written. The earlier timeout failed to reproduce in this active early-undock run with regular Faceclaw Lab Mode. Trial 035 used a different phone build, so the cause of that timeout remains open. [Trial 038 receipt](evidence/hardware-linux-q25-regular-lab-early-undock-038.json)

## 21.54. Check both seated links with no stereo traffic after startup

Use the regular Faceclaw Lab Mode APK from 21.53 and verify its installed hash. With firmware source at `47f1de5`, build fresh pairs with `--pair-index 39` and `--pair-index 40` and the remaining flags from 21.53. Keep both temples seated and the Band charging. Load and sequentially pair both RAM images. Count the first matching bilateral render ACK as the startup baseline. Send no Lab Mode test patterns. Record all frames generated by Faceclaw itself, sample both case contacts through the 177-second window, and collect Q25 HCI and Android logs through at least 205 seconds after bilateral authentication. Read both temples back, release them to installed firmware, and restore the Q25 daily profile and Bluetooth logging.

Keep the first run's Lab Mode layout as in 21.53. For the repeat, put the app switcher in popup mode and show the status bar only in the switcher, using `display.appSwitcherPosition=popup` and `display.statusBarVisibility=switcher` in the test profile. The phone still uses the same APK. Use captured frame activity to establish whether the repeat actually stayed quiet.

Trial 039 used the ordinary Lab Mode layout. With no test pattern requests, Faceclaw still delivered six bilateral frames, including an automatic shell refresh scheduled at 178.993 seconds after authentication. Both links stayed up through 206.916 seconds. This is the docked comparison with no user input and automatic frame traffic.

Trial 040 used the popup switcher layout with the status bar hidden outside the switcher. Both temples acknowledged frame 1 at 7.998 seconds after authentication. Faceclaw scheduled no further frames. Case contact samples confirmed both seated at 169.953 and 179.129 seconds. Q25 HCI and Android logs recorded no disconnect on either link through 206.652 seconds after authentication, 198.654 seconds after the sole stereo ACK. Both RAM readbacks recorded one presentation, a retained phone handle, all 480 startup-black rows, and zero transport errors per temple. Both trials restored the case routes and installed firmware boots without writing flash. The Q25 daily profile and Bluetooth logging were restored, and the temporary lab layout settings were removed. The older timeout failed to reproduce with this APK and the temples seated after a single startup frame. The cause remains open. [Trials 039–040 receipt](evidence/hardware-linux-q25-regular-lab-docked-idle-039-040.json)

## 21.55. Check both links idle after early undock

Use the same Q25 APK and clock-hidden lab layout as trial 040. Build fresh RAM pairs from firmware revision `36ca1c8`, with pair indexes 41 and 42 and the remaining build flags from 21.53. Keep the Band charging and Band input disabled. With both temples seated, load and pair them in sequence. Cue removal as soon as both temples acknowledge the first stereo frame, and confirm both case contacts absent before 177 seconds from bilateral authentication. Leave the app controls alone and send no test patterns during the hold. Check the captured frame log for any additional display traffic rather than inferring silence from the lack of scheduled tests. Sample both case contacts through at least 195 seconds after the first both-out sample, then reseat, read back both RAM applications, release normal boots, and restore the Q25 daily profile and temporary lab settings.

Trial 041 confirmed both temples out at 23.253 seconds after bilateral authentication. The wearer used the regular Faceclaw phone controls and saw the glasses update. Both temples acknowledged four total frames, including three after undocking. This verifies visible live control on the custom RAM displays. The right link had a setup timeout 2.401 seconds before successful authentication. After authentication, both links stayed up through 225.095 seconds. The additional display frames make this the live-control observation.

Trial 042 acknowledged a single stereo frame at 7.954 seconds and sent no further frames. Both temples were first confirmed out at 151.800 seconds. The case confirmed both remained out at 170.149 and 179.324 seconds, bracketing 177 seconds. The Q25 recorded zero disconnects through 353.642 seconds after authentication, including 201.842 seconds after the first both-out case sample. The idle repeat confirms survival across the old timeout window with both temples out. Removal was confirmed late in this run. Both runs returned the temples to installed firmware, restored the Q25 daily profile and Lab Mode layout, and wrote no flash. [Trials 041–042 receipt](evidence/hardware-linux-q25-regular-lab-undocked-idle-041-042.json)

Trial 043 used firmware revision `76c50681426989dcaa92fa5af1f12e98707209f9`, pair index 43, and the same clock-hidden APK and layout as trial 042. The only stereo frame was acknowledged at 8.102 seconds. The wearer reported removing both temples as soon as cued. The first both-out case sample was 23.285 seconds after authentication and 15.183 seconds after the frame ACK. Both contacts remained absent at 170.078 and 179.252 seconds. The Q25 recorded zero disconnects through 225.127 seconds after authentication, including 201.842 seconds past the first both-out sample, with no further frames. Both temples returned to installed firmware, the Q25 daily profile and lab layout restored, and no flash was written.

The selected Lab Mode path composes the same shell scene separately for each eye and applies lens-dependent offsets before sending the pixel bands. The phone logged left/right image checksums `3aa72c68` and `7eaa3046`. The RAM readbacks recorded different packed panel payload checksums, `e3c583a3` and `fb75c260`. The frame carried stereo disparity composed on the phone. This trial did not measure its magnitude or validate animated depth. [Trial 043 receipt](evidence/hardware-linux-q25-regular-lab-early-undocked-idle-043.json)

## 21.56. Verify a near-to-far stereo sweep in regular Lab Mode

Use firmware revision `a8e5062374ac85ad27a430195e3b2f9b501d0473`, pair index 44, and the RAM build flags from 21.53. Apply the [temporary Android test patch](firmware/standalone/hardware/android/q25-lab-animated-depth.patch) to phone revision `3b83ebc7eca45b3cfc769590dd31e8c1c5c139aa`. Build the shared Android AAR and Q25 debug APK with JDK 21 and Android build revision 4. Back up the installed package and exported settings. Install the test APK in place with the same package, version code 9018, and signing certificate.

Select the clock-hidden Lab Mode layout from 21.54. Leave the Band charging and disabled in the lab profile. Sequentially pair both RAM temples, verify the initial bilateral frame, and cue the wearer to undock. Select **Send test frame** once after the case confirms both contacts absent. The phone composites one centered 64 × 64 square and sweeps disparity from −32 to +32 pixels in 16-pixel steps, then back, nominally 900 ms per step. It waits for the prior frame to finish before accepting a new step and stops after two minutes. Use the bilateral ACKs and the predicted 576 × 288 image checksums to verify the depth sequence. Ask the wearer to confirm the apparent near and far motion with both eyes open. On reseat, verify both RAM readbacks and normal boots, restore the original signed APK and lab layout, and compare exported settings with the backup.

Trial 044 recorded 61 depth frames acknowledged by both temples before readback. Every requested depth step produced the expected per-eye image checksum. The checksums matched across eyes at zero disparity and swapped at the near and far endpoints. The wearer confirmed the green square clearly moved closer and farther with both eyes open. Both temples returned to normal firmware without flashing, and the restored Q25 APK and daily settings matched the pre-test backup. This verifies a sequence of depth changes composed and sent by the phone. Temple-side animation remains untested. [Trial 044 receipt](evidence/hardware-linux-q25-regular-lab-animated-depth-044.json)

## 21.57. Compare the physical charger with Faceclaw through one dock cycle

Build firmware `9119cdd554c7206749bd086c17b4f2767af6df32` for pair index 45 with the physical stereo flags from 21.53 plus `--live-log --power-status`. Use the same regular Faceclaw Lab Mode APK and sequential RAM pairing flow. Verify the startup settings ACK. At each of the seated, undocked, and reseated holds, confirm both case contacts, capture fresh per-temple PMIC readings, and read the Q25 connection label. Observe the CRC-valid settings read reply on sid 9 and inspect the battery percentage and charging fields in its settings group. Leave the Band charging with input disabled during the test.

Trial 045 measured both VBUS bytes at `0x21 → 0x0c → 0x21` and both chargers at `0x00` while undocked. Both had completed charging before undock. On reseat the right charger briefly reported trickle charge `0x05` and later returned to completed `0x03`. Both charger error registers were zero in the sampled stages. Faceclaw displayed **Connected** each time. Its only settings read reply in this capture was the startup right-temple reply, which contained an empty settings group and no battery or charging value. The physical read-only diagnostics therefore cover the dock cycle, and the app still lacks the charging report from this standalone build. The normal app poll interval and short trickle window mean the UI snapshots alone cannot establish charging update latency. Both installed firmware boots, case routes, and Q25 daily settings verified. No flash was written. [Trial 045 receipt](evidence/hardware-linux-q25-standalone-charging-045.json) · [Nordic charger register](https://docs.nordicsemi.com/r/bundle/ps_npm1300/page/chapters/charger.html?contentId=WJYmxlCCYDqgCuBATtkdMw)

## 21.58. Send live temple battery and charging readings to Faceclaw

Build `27fdf378fce5c76a34998a6a5f42cf2c39e9dd6c` with `--pair-index 46 --live-log --power-status --undock-trace --battery-report --run-ticks 1200 --panel-crystal-delays --no-forced-disconnect`. The battery-report option triggers a fresh nPM1300 VBAT conversion and reads the charger and VBUS registers. It changes no charger configuration. The charging flag requires VBUS and a trickle, constant-current, or constant-voltage bit. Battery percentage uses a 3.30–4.45 V bench scale with 100% reserved for charger-reported completion. It remains an uncalibrated estimate from loaded voltage. The code uses the existing settings protocol and supplies no charge percentage for the case. [Nordic System Monitor](https://docs.nordicsemi.com/r/bundle/ps_npm1300/page/chapters/core_components/saadc/doc/frontpage.html) · [Nordic fuel gauge application note](https://www.nordicsemi.com/-/media/Images/Products/PMICs/nPM1300/nan_045.pdf)

Apply the [temporary polling patch](firmware/standalone/hardware/android/q25-lab-fast-charge-poll.patch) to regular Android Lab Mode revision `3b83ebc7`. Build with JDK 21 and Android build revision 4, back up the installed package and settings, and update in place with the same certificate and version code. The patch polls every second when using standalone Lab Mode. Use the held sequential RAM pairing procedure from 21.53. Compare physical case contacts, PMIC samples, CRC-valid right-temple settings replies and Faceclaw's charging-state logs during each hold. Wait for several undocked polls before cueing reseat, and leave both seated through closing readback. Restore the original Q25 APK, daily settings and Bluetooth logging afterward.

Trial 046 collected 69 valid right-temple settings replies. The confirmed undocked window contained only noncharging replies. Both temples reported constant-voltage charging in the redocked sample, and the right temple sent active charging values that put Faceclaw into charging mode. At charge completion, the right reported 100% and noncharging. Faceclaw treated that as removal and started a reconnect while both temples were still seated. The resumed charging and completion states repeated during the same seated hold. Both temple RAM reports contained valid battery samples and zero ADC failures. Original phone APK and daily settings and both installed firmware boots verified. No firmware was flashed. The live reporting path passed with the faster Lab Mode polls. Production polling latency and percentage calibration remain open. [Trial 046 receipt](evidence/hardware-linux-q25-pmic-battery-charging-046.json)

The Faceclaw fix checks the G2 case in response to a noncharging poll while the display session is paused. An occupied case keeps the existing BLE session and shows Docked. A confirmed empty case runs the existing reconnect path. A dock-only reply can confirm occupancy without publishing a case percentage. All 512 shared Android host tests and nine display-state tests passed, including charge completion while seated, true removal, and older firmware without case information. Trial 047 below tests the fixed APK on the physical Q25.

## 21.59. Hold both Q25 links through charge completion and restore stereo after undock

Build standalone firmware `df07ea42494f55a997f3c4d85c1aae2d9aa106a5` with the flags in 21.58 and pair index 47. Build Android revision `52e77e21c0ea7ba15100af6c79bcef182924aaea` with the temporary polling patch from 21.58. Run NativeScript Android preparation before assembling the debug APK so the package includes the updated phone labels and Kotlin code. Verify the installed package and exported settings before replacing the APK, use the same signing certificate and version code, and use the held sequential RAM pairing procedure from 21.53 with Band input disabled.

Keep both temples seated through a real charging-to-complete transition. Capture the right settings and case replies, both Bluetooth controller links, the PMICs, and the phone's connection label. Cue the wearer to remove both temples, confirm both case contacts open, and use **Send test frame** once the app returns to **Connected**. Check both render acknowledgments for the requested static pattern (action 21) and get the wearer's visual confirmation. Reseat both temples and confirm charging before getting the RAM readback and restoring both installed boots, the original APK, daily profile, and Bluetooth logging.

Trial 047 captured 99% and charging, followed 2.325 seconds later by the first 100% noncharging reply. The right temple continued to report an occupied case. The Q25 showed **Docked** on two snapshots 12.5 seconds apart. The charge flag briefly returned between samples. Both PMICs reported completed charging with VBUS present at the second snapshot. Both Bluetooth controller links stayed up through the seated hold. On undock, the app received an empty case reply and rebuilt its display session over the existing controller links. Both lenses acknowledged known frame 2, and the wearer confirmed a clean image on both. The automated observer was filtering for animated patterns and missed the static action. The app log and the wearer verified the result independently.

The phone returned to **Charging** on reseat, and both PMICs reported VBUS and trickle charge. Near the end of that short hold, a 99% noncharging reply and an empty case reply caused another app-level reconnect. The controller capture showed no link drop before cleanup. That transient and production polling latency remain open. Both installed firmware boots, the original Q25 APK, daily settings, and Bluetooth settings were restored. No firmware was flashed. [Trial 047 receipt](evidence/hardware-linux-q25-docked-completion-fixed-047.json)

## 22.1. Test live Neural Band input before and after reconnect

In held RAM trial 007, the wearer paired the physical Band through the Q25 lab app. The lab sent `watch-sleep` through its app-private workload control and both temples acknowledged black frame 5. A real index double-tap restored the prior stereo pattern in frame 6. The wearer confirmed that wake and sleep affected both eyes together and that different top and bottom edge noise remained visible on each eye during sleep. The app logged `source=device` for middle-finger hold and release, but no menu frame followed and the wearer saw no menu. [Physical receipt](evidence/hardware-mac-neural-band-trial-007.json)

The wearer switched **Use the band** off and back on, and the lab logged the reconnect. The next real index double-tap restored the prior pattern on both temples in frame 10. The middle-finger hold and release and the following index double-tap reached the phone. The wearer still saw no menu. This qualifies live gesture delivery and bilateral wake across reconnect. System menu and dismissal remain open. To repeat, use the [physical Band bench sequence](firmware/standalone/hardware/README.md#prepare-the-physical-neural-band-test) and the trace APK noted in the receipt.

## 22.2. Trace the Band menu through the controller and shell

The disposable phone build records whether the middle hold entered the app's input queue, passed the controller, and opened the shell menu. In the unlocked run, the shell logged `menu-opened` and OCR found the System menu in both virtual lenses. After a simulated watch locked the glasses, the same Band hold reached the phone and was queued but stopped at `controller=locked`. The lab released the hold and unlocked the glasses afterward. This gives the physical trial a way to distinguish a rejected hold from one that opened the menu but failed to render. The real Q25 failure still needs a trace. [Emulator receipt](evidence/android-neural-band-menu-route.json)

Rebuild the disposable Android APK with the [Band route overlay](firmware/standalone/hardware/README.md#trace-the-band-menu-on-the-q25). With Android and both temples emulated, run:

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --neural-band-check --band-press-before-hold \
  --band-menu-route-check --output "$(mktemp -d)/band-route"
```

## 22.3. Try a single touchpad tap on each awake temple

Build firmware `cd29d1bc1c6789016d9981d978f17bda2af5a6f4` with `--pair-index 48 --live-log --run-ticks 1200 --panel-crystal-delays --no-forced-disconnect --awake-touch` and the pinned Cordio and zlib sources from 21.53. Use the installed daily Q25 APK with the clock-hidden Lab Mode profile and Band input disabled. Load and pair both temples in sequence from RAM, then confirm the initial stereo presentation. Undock while the screen is awake and ask the wearer to single-tap the left pad and then the right pad. Check for a side-tagged tap SysEvent on the right Bluetooth link and a corresponding Faceclaw action. Reseat both temples and read the touch-controller counters before restoring normal boot.

Trial 048 brought up both Bluetooth links and rendered the initial frame on both lenses. The wearer reported no visible response from either pad. Each temple attempted one touch-controller read. The left decoded a proximity code of 1 and one press event. The right rejected its read. Neither decoded a single tap, and the Q25 recorded zero touch SysEvents. The aggregate counters cannot place either read at the moment of the wearer's tap, and the right counter combines transaction timeouts with invalid payloads. The app session, display and Bluetooth links were active during the check. A classified tap never reached the relay test. The patched-stock comparison used the documented input format and routing.

Keep physical touch classification on the temples and forward the side-tagged input through the right temple for Faceclaw's UI. The next RAM diagnosis should record interrupt, IOM5 completion and decode results separately, with timestamps for startup and the wearer's taps. Four Blackwall GPIO/IOM5 regression cases passed, and both trial 047 images rebuilt byte-identically without the diagnostic option. Both installed firmware boots and case routes were restored. The Q25 kept the same APK, and its daily settings, profile and Bluetooth settings were verified after cleanup. No firmware was flashed. [Trial 048 receipt](evidence/hardware-linux-q25-awake-temple-tap-048.json)

## 22.4. Separate physical touch interrupt, bus, and decode results

Repeat 22.3 using firmware `542e94b4af0263995511c0f1069996a6a59b262f` with pair index 49. Wait for the initial stereo frame, then cue undock and a left single tap. Cue the right single tap once the wearer has reported the left result. Log both cue and reply times and verify both case contacts are out during the check. Keep the displays awake and the Band charging. On reseat, read the GPIO interrupt times and the IOM5 pointer, read and decode stages. The trace keeps the first 16 interrupts and reads per temple and counts all of them. Compare each temple's first PRESENT marker to the corresponding Q25 HCI acknowledgment to estimate alignment with the host cues. Complete normal boot and phone restoration as in 22.3.

Trial 049 reproduced the display result from trial 048. Neither single tap changed either lens. The Q25 captured no touch SysEvents, with both controller links active through the test. Each temple logged one interrupt and one read. Both reads passed the firmware's two IOM5 completion waits. The left prefix `01 01 00` decoded as a press without a tap. The right prefix `b2 0a 45` failed the proximity-byte check and was discarded. No subsequent interrupt or read was recorded.

Relative to each lens's first PRESENT, the interrupts were 7.02 seconds later on the left and 8.50 seconds later on the right. The HCI anchors put both events about 1.8 seconds after the combined undock and left-tap cue, before the case confirmed both contacts out and more than 31 seconds before the separate right-tap cue. The actual tap instants were not measured. The trace therefore cannot assign the early events to undock or to the left tap. It does show that there was no new right interrupt in the right-tap window. Keep the existing temple-to-phone routing. Touch IRQ rearming and IOM5 read framing remain to be isolated.

Four Blackwall GPIO/IOM5 cases passed. Both trial 047 images rebuilt byte-identically without the touch diagnostic. Both temples returned to installed firmware. The original Q25 APK, daily profile and Bluetooth settings were verified. No firmware was flashed. [Trial 049 receipt](evidence/hardware-linux-q25-awake-touch-trace-049.json)

## 22.5. Isolate repeated touch interrupts after undock

Repeat 22.4 from `c748733b2368a84056fcabd9c1c19fcd69b975d2` with pair index 50. Cue undock separately from any touch. Confirm both contacts out and the wearer ready with hands off the pads, then allow an undocked settling interval. Cue two separate single taps on the left and then two on the right, at least four seconds after each preceding reply. Record the cue and reply times. Keep the displays awake and the Band charging. Read both traces after reseat and align them against the first HCI PRESENT acknowledgments as in 22.4.

Trial 050 waited 21.2 seconds after both contacts were confirmed out before the first tap cue. The wearer confirmed all four taps and reported no visible change. Each temple logged one interrupt and one IOM5 read around the undock cue, roughly 16–17 seconds before the first confirmed both-out sample. The left decoded a press and the right dropped a report with an invalid proximity byte. There were zero new interrupts and zero reads during all four tap windows. Both controller links stayed connected through the check. The phone received no touch event.

This establishes that the awake firmware saw no later GPIO interrupt from either pad after the initial read. The trace did not sample the physical interrupt pin level or GPIO mask and latch state, so it cannot distinguish a missing edge from an edge that failed to reach the handler. Both temples returned to installed firmware, and the Q25 daily app, profile and Bluetooth settings were verified. No firmware was flashed. [Trial 050 receipt](evidence/hardware-linux-q25-touch-rearm-050.json)

## 22.6. Read the touch pin and interrupt mask across rearm

Build the GPIO diagnostic at `8e9d5e1bd196625c6b6fc1a9b51807124a4ce473` and repeat 22.5 with a fresh pair index. The trace records GPIO27 input level, interrupt mask and status, and NVIC pending at configuration, immediately before and after rearming, and on observed changes at the nominal 10 ms poll interval. It records the first 32 snapshots. Compare GPIO trace times to the touch reads and the host cues. Keep both lenses awake, leave the Band charging, and restore normal boot after reseat.

Trials 051 and 052 showed startup variability while both temples stayed seated. In 051, both Q25 bonds and security authentication passed, but the Bluetooth capture contained a 20-byte prelude value where Faceclaw logged a 27-byte write. The prelude timed out. In 052, the prelude passed and four frame attempts timed out. Frame 5 obtained both acknowledgment responses as that attempt was closing. For trial 053, the Q25 temporarily ran build `52e77e21` with an additional 9 seconds in the standalone Lab Mode image acknowledgment window. Frame 3 rendered on both lenses after two failed frame attempts. The diagnostic and RAM load procedure were the same across the three trials.

In trial 053, each temple started with GPIO27 high and its mask enabled. Each recorded one interrupt and one IOM5 read before the tap windows. GPIO27 was low before rearm and remained low when the mask read back enabled. Neither GPIO status nor NVIC pending was set at rearm. The subsequent trace had no sampled state change and no new interrupt or IOM5 read through two settled taps on each side. The left report decoded as a press. The right failed the proximity-byte check. The wearer saw no change, and the Q25 capture contained no touch SysEvent.

The trace shows that the firmware restored the GPIO mask while the pin was low. It cannot rule out transitions shorter than its sampling interval or establish why the pin stayed low in the observed states. Both temples returned to installed firmware. The original Q25 APK, daily settings, and Bluetooth settings were restored. No firmware was flashed. [Trial 053 receipt](evidence/hardware-linux-q25-touch-gpio-state-053.json)

## 22.7. Read one extra touch report while GPIO27 is low

Repeat 22.6 with pair index 54, firmware `6c961994e2f59cb3da648e169300ef6015657bb2`, and `--awake-touch --touch-low-reread`. The opt-in test runs the same register-3 IOM5 transaction one more time if GPIO27 reads low after the first report. The GPIO mask stays disabled across both reads and is restored after the extra read. Compare the pin snapshots immediately before and after the extra read and across rearm. Use the same temporary Lab Mode APK as trial 053 to get the stereo session awake. Separate undock from a single tap on each side, then reseat for readback. Leave Band input disabled for the touchpad comparison.

Trial 054 observed one GPIO interrupt and two IOM5 reads on each temple. Both reads on each side passed the firmware's completion waits and returned the same three-byte prefix as the first. The left decoded a press both times. The right rejected both reports because the proximity byte was out of range. GPIO27 still read low immediately after the second transaction and after the mask returned to enabled. Neither tap produced another interrupt or read, and the wearer saw no display change. The Q25 recorded no touch event. The trace checks the firmware's completion waits and sampled pin level. IOM5 bus framing and shorter pin transitions remain unverified.

The usual four GPIO emulator cases passed with the extra read disabled. Both temples returned to normal firmware and the Q25 original APK, daily profile and Bluetooth settings were verified after the run. No firmware was flashed. [Trial 054 receipt](evidence/hardware-linux-q25-touch-low-reread-054.json)

## 22.8. Wait for each IOM5 receive word before reading it

The documented working touch path writes register `0x03` and requests 16 bytes with CMD `0x1002`, as in the standalone driver. The reference polling HAL checks the receive size before popping data. The original standalone function popped four words immediately after issuing the receive command and only then waited for completion. In trial 055, firmware `304ca135639cd2f8d8bf764b844fcf1df5537d84` added only the bounded receive-size wait. Use `--pair-index 55 --awake-touch --touch-wait-rx` with the other flags from 22.5. Use the trial 053 Lab Mode APK. Undock, settle, tap once per side, then reseat for readback. [Touch transaction reference](https://github.com/hmmhmmhm/blackwall/blob/0f6c94fbbb7681b48faecfa8566e692f874e8dd4/docs/hardware/sensors-input/touch-event-bus-ingress.md) · [Reference polling loop](https://github.com/zephyrproject-rtos/hal_ambiq/tree/61b293a49db34030c545f99101f7ebf6a3050314/mcu/apollo510/hal/mcu)

Trial 055 delivered an awake frame to both lenses. After one initial interrupt per temple, the added wait timed out on both sides before a complete 16-byte report was collected. Neither read reached decoding. Both pins still read low after the interrupt masks were restored, and neither cued tap produced another interrupt, a Q25 touch event, or a visible change. The capture does not distinguish IOM5 status, an incomplete or failed bus transaction, and insufficient wait time. The four standard GPIO emulator cases passed. Both temples returned to installed firmware after readback. The temporary Q25 APK and Lab Mode profile were verified active with the original APK and settings backed up. No firmware was flashed. [Trial 055 receipt](evidence/hardware-linux-q25-touch-rx-fifo-055.json)

## 22.9. Trace IOM5 write and read command status

Repeat 22.8 using firmware `8a4df8af1cdd68857fdf9d5d9a19fd34c57264ae`, pair index 56, and the additional `--touch-iom-trace` flag. Keep the trial 055 APK and profile on the Q25. The trace adds read-only snapshots of CMD, CMDSTAT, FIFOPTR, INTSTAT, and STATUS before and after the write and read commands and when waiting for the receive FIFO ends. Confirm an awake frame on both lenses, settle after undock, tap each side once, then reseat for readback.

Both temples queued four bytes of FIFO storage for the one-byte register write and issued `CMD=0x0101`. After the firmware's pointer wait returned, `CMDSTAT=0xc0` still showed WAIT and `STATUS=0x06` still had CMDACT set. The old wait masks the low five bits of CMDSTAT, which are CCMD. The attempted `0x1002` read left CMD at `0x0101` and immediately set `INTSTAT=0x40` (ICMD). The receive FIFO stayed empty through the timeout. By then INTSTAT was `0x241`, with command-complete and arbitration-loss bits also set. The trace shows the read was issued before the pointer write was done. The arbitration indication and behavior after correcting the wait remain unverified. [Apollo510 IOM register documentation](https://github.com/zephyrproject-rtos/hal_ambiq/blob/61b293a49db34030c545f99101f7ebf6a3050314/docs/apollo510/pages/iom_regs.html)

Neither cued tap produced another interrupt, a Q25 touch event, or a visible change. Both normal temple boots restored after readback. The temporary Q25 APK and selected Lab Mode profile were verified active, with the original app and settings backed up locally. The four standard GPIO emulator regression cases passed. No firmware was flashed. [Trial 056 receipt](evidence/hardware-linux-q25-touch-iom-status-056.json)

## 22.10. Wait for IOM5 command-active to clear

Repeat 22.9 with `--touch-wait-cmdact`. The opt-in wait polls `STATUS.CMDACT` before starting the read and before ending the read transaction. It keeps the receive FIFO wait and read-only snapshots. The Q25 did not complete the left bond in trials 057 or 058 after two attempts per identity. Trial 059 used the same IOM5 diagnostic with `--touch-local-display` at `a96b31f3320199b1b2e7a9f4c88edc6e4ac32b45`. Load each side with the usual RAM recovery path and confirm the local rectangle. Settle after undock, cue a single tap per side, then reseat for readback. The local pattern keeps both panels awake without a Faceclaw display session.

Both temples registered the pointer write at `CMD=0x0101`. After waiting, CMDACT was clear and INTSTAT was already `0x201`, with arbitration-loss and command-complete set. IOM5 accepted `CMD=0x1002` without setting the illegal-command flag seen in trial 056. The FIFO stayed empty and CMDSTAT retained all 16 bytes outstanding at timeout. Arbitration-loss was already latched from the write, so this capture cannot establish whether a fresh arbitration event also occurred during the read. [Apollo510 IOM register documentation](https://github.com/zephyrproject-rtos/hal_ambiq/blob/61b293a49db34030c545f99101f7ebf6a3050314/docs/apollo510/pages/iom_regs.html)

Both GPIO27 pins still read low after rearm. Each temple logged one initial interrupt and no subsequent one across the wearer-confirmed taps. The local run exercised the pads, GPIO, IOM5 and displays. Delivery to Faceclaw remains unverified. Four standard GPIO emulator cases passed. Both temples returned to normal firmware, no flash was written, and the already installed Lab Mode APK and profile remained selected on the Q25. [Trial 059 receipt](evidence/hardware-linux-touch-iom-command-active-059.json)

## 22.11. Trace IOM5 pins during the pointer write

Repeat the local display procedure in 22.10. Build trial 060 from `a538abbdfb7636beecbb08b3e2846da906de3949` with `--pair-index 60 --live-log --run-ticks 1200 --panel-crystal-delays --no-forced-disconnect --awake-touch --touch-wait-rx --touch-iom-trace --touch-wait-cmdact --touch-local-display --touch-bus-trace`. Use the usual per-temple RAM recovery path. Confirm the rectangle on both lenses, wait at least eight seconds after both contacts show undocked, cue one light tap per temple a few seconds apart, then confirm both contacts seated and read back. Keep the temporary APK and Lab Mode profile on the Q25.

The trace reads GPIO47 (SCL), GPIO48 (SDA), CMDSTAT, INTSTAT, and STATUS before and after issuing the register `0x03` pointer command, during the command-active wait, and at the end of that wait. Both temples started with INTSTAT clear and first reported `0x201` during the pointer write while CMDACT was still set. Both pin samples read zero throughout, with the input buffers disabled in pad config `0x4200`. Those samples cannot establish the line levels. [Apollo510 pinmux](https://github.com/zephyrproject-rtos/hal_ambiq/blob/61b293a49db34030c545f99101f7ebf6a3050314/dts/apollo510/ambiq-apollo510-pinmux.h) · [GPIO register documentation](https://github.com/zephyrproject-rtos/hal_ambiq/blob/61b293a49db34030c545f99101f7ebf6a3050314/docs/apollo510/pages/gpio_regs.html) · [IOM register documentation](https://github.com/zephyrproject-rtos/hal_ambiq/blob/61b293a49db34030c545f99101f7ebf6a3050314/docs/apollo510/pages/iom_regs.html)

Repeat as trial 061 from `01f64575114d48ab616093175287b2a9bae9b26a` with `--pair-index 61` and add `--touch-bus-input`. This sets only INPEN on the two pads, changing their config to `0x4210`. Both lines sampled high before the write. SCL toggled and SDA went low. The first `0x201` sample on each side had SCL high, SDA low, and CMDACT set. SDA still sampled low and SCL high at the end of the pointer wait. The left and right traces retained 41 and 40 samples respectively. Software polling cannot identify the exact I²C bit or show what drove SDA low.

In both trials each temple logged one interrupt and one transfer before the cued taps. The read timed out with an empty receive FIFO, and GPIO27 stayed low through rearm. Neither cued tap produced another interrupt. Both runs used locally generated awake rectangles, leaving delivery to Faceclaw untested. Four standard GPIO emulator cases passed with the pin diagnostics disabled. Each temple returned to installed firmware after readback, with no flash writes. The Q25 Lab Mode APK and active profile were verified after trial 061. [Trials 060 and 061 receipt](evidence/hardware-linux-touch-iom-pin-trace-060-061.json)

## 22.12. Sample consecutive IOM5 clock edges

Repeat the physical RAM procedure in 22.11 using firmware `fb571608330bc06f42054220c8771ad55d87ec3c`, `--pair-index 62`, and `--touch-bus-bits --touch-bus-input` in place of `--touch-bus-trace`. Retain the other build flags, both local awake rectangles, and the active Q25 Lab Mode profile. Confirm both contacts undocked and wait at least eight seconds before cueing one light tap per temple, then reseat for readback. The bit capture retains 704 consecutive IOM5 pin and interrupt-status pairs for the first pointer write, including one pair before issuing the command. Each pair reads the pins first and the flags second. It records sample order without an independent timebase.

Both temples captured 16 SCL rising edges. The first 12 had SDA high at the rising edge. SDA did briefly sample low during the SCL-low interval between edges 8 and 9 and sampled high again at edge 9. SDA first stayed low at edge 13 and through the end of the capture. At edge 16, IOM5 still showed no pending flags. Its first `INTSTAT=0x201` sample came 10 sample iterations later on the left and 9 later on the right, with SCL high and SDA low. The capture has no observed SDA falling edge with SCL already high before the clock pulses. Clock numbering is relative to the first sampled rising edge. The trace cannot establish a START or which address, ACK, or data bit was on the bus. [NXP I²C bus specification](https://www.nxp.com/docs/en/user-guide/UM10204.pdf) · [Apollo510 IOM register documentation](https://github.com/zephyrproject-rtos/hal_ambiq/blob/61b293a49db34030c545f99101f7ebf6a3050314/docs/apollo510/pages/iom_regs.html)

The receive FIFO timed out empty. Each temple logged one initial GPIO27 interrupt and no fresh interrupt across the cued taps. GPIO27 read low after rearm. The wearer confirmed the rectangles, and the four ordinary GPIO emulator cases passed with diagnostics disabled. Both normal temple boots and case routes restored after readback. No flash was written. The Q25 APK hash and active Lab Mode profile were verified after the run. [Trial 062 receipt](evidence/hardware-linux-touch-iom-bit-capture-062.json)

## 22.13. Compare the Apollo510 I2C clock profile on one temple

Repeat 22.12 with firmware `b7f1c3bcd78a835b3d2f969b880a6af10ea46378`, `--pair-index 63`, and `--touch-hal-clock-side left`. The Apollo510 HAL's nominal 400 kHz I²C profile explicitly selects a clock source and divider. Change only IOM5 CLKCFG from `0x00000001` to `0x1d0e2301` on the left. Keep the existing clock setting on the right and retain the same IOM timing, address, commands, diagnostics, and locally rendered awake pattern on both. Verify both images in RAM, confirm both displays, wait at least eight seconds after both contacts show undocked, then cue two distinct light taps per side with a few seconds between taps. Reseat both temples for readback. [Apollo510 IOM HAL](https://github.com/zephyrproject-rtos/hal_ambiq/blob/61b293a49db34030c545f99101f7ebf6a3050314/mcu/apollo510/hal/mcu/am_hal_iom.c) · [Apollo510 IOM register documentation](https://github.com/zephyrproject-rtos/hal_ambiq/blob/61b293a49db34030c545f99101f7ebf6a3050314/docs/apollo510/pages/iom_regs.html)

The left read back CLKCFG `0x1d0e2301`. Its first pointer write captured START at sample 16, the address byte `0x18` for address `0x0c` and write, an ACK, data byte `0x03`, a second ACK, and STOP at sample 116. INTSTAT changed from zero to `0x1` at sample 117. The left read and decoded eight complete 16-byte reports, including two press/release/tap sequences. GPIO27 returned high at the next sampled firmware tick after each read. Sample indexes establish order without measuring the physical bus frequency.

The right read back CLKCFG `0x00000001` and reproduced trial 062. No START was resolved. SDA stayed low from rising edge 13, `INTSTAT=0x201` appeared after edge 16, and the receive FIFO timed out empty after the initial interrupt. GPIO27 stayed low and no fresh interrupt was recorded. This verifies the candidate on the left in RAM. The updated right path and phone touch-event delivery remain unverified.

Both displays were awake for all four cues. Both temples returned to installed firmware and restored their case routes. No firmware was flashed. The Q25 lab APK and active profile were verified after readback. All four ordinary GPIO fixture cases passed with diagnostics disabled. [Trial 063 receipt](evidence/hardware-linux-touch-iom-clock-ab-063.json)

## 22.14. Verify the IOM5 clock profile on both temples

Repeat 22.13 using firmware `dea0027de0a22213e7122e6bce16136f10cacbee`, `--pair-index 64`, and `--touch-hal-clock-side both`. Keep the same other diagnostic flags and the local awake rectangle on each lens. Verify both images in RAM, remove both temples, settle at least eight seconds after the case reports both out, cue two light single taps per side a few seconds apart, then reseat.

On both temples, the first pointer write read back CLKCFG `0x1d0e2301` and decoded as START, address `0x0c` write and ACK, pointer `0x03` and ACK, then STOP. The first IOM5 flag was command-complete only. The left completed and decoded seven full 16-byte reports and the right eight. GPIO27 returned high after each read and later gestures produced fresh interrupts on both temples.

Each side emitted two press/release pairs. The left emitted a tap subtype after the second pair. The right emitted a tap subtype after each pair. This trial verifies that the clock change restores repeatable physical IOM5 reads and GPIO27 rearming on both temples. It leaves full gesture classification and phone event delivery open.

Both displays remained awake through the cues. Both temples resumed installed firmware and their normal case routes after readback, with no flash writes. The Q25 Lab Mode APK and selected profile were verified after the test. All four ordinary GPIO fixture cases passed. [Trial 064 receipt](evidence/hardware-linux-touch-iom-clock-both-064.json)

## 22.15. Test the standalone touch clock through Faceclaw Lab Mode

Firmware `51a25c8b7b6b1c6f65c465fc79e3041195673a90` uses CLKCFG `0x1d0e2301` in the standalone touch driver by default. For trial 067 build with `--pair-index 67 --live-log --run-ticks 1200 --panel-crystal-delays --no-forced-disconnect --awake-touch --touch-wait-rx --touch-iom-trace --touch-wait-cmdact`. Use a fresh trial identity on repeats. Hold the physical RAM pair, bond right first then left with the two-context helper, and launch the existing Q25 Lab Mode APK once both bonds are verified. Start the trial with both temples seated. Use **Send test frame**, confirm matching app render acknowledgments, then undock while the pattern stays visible. Allow both temples to settle for at least eight seconds. Cue two separate light taps on the left followed by two on the right. Collect Android HCI and Faceclaw frame timings through the four cues, then reseat and read back both temples. The app timing export records the native BLE decode and whether JavaScript received the event.

Trial 065 used left-first pairing and retained the bit sampler. Android accepted both left consent contexts. The phone sent SMP Pairing Failed `0x0b` after the DHKey checks, and the retry never verified a left bond. In trial 066 both temples booted with the bit sampler. The host scan saw no bilateral advertisement overlap, and Faceclaw's own connection attempt timed out waiting for the right. Both attempts were released before wearer interaction. Trial 067 used the lighter trace and right-first bonding. Both bonds were verified, both temples acknowledged Faceclaw frame 2, and the wearer confirmed it was visible. This comparison does not isolate which change allowed pairing to complete. [Bluetooth SMP failure codes](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v6.3/out/en/host/security-manager-specification.html)

Both temples decoded eight complete 16-byte reports and GPIO27 returned high after each read. Each temple decoded two press/release/tap sequences. The Q25 capture contains two click notifications, both right-source, one per right cue. Faceclaw's native decoder and JavaScript listener recorded both clicks. The active launcher produced the same displayed image after each click. The app and HCI capture contain zero left-source clicks during the two left cues. Both phone links stayed connected throughout all four cues.

The left logged two local taps and zero peer write failures. The right recorded zero accepted left peer taps. This narrows the remaining left-side fault to the path between submitting the frames to left UART0 and accepting them in the right foreground handler. The trial did not capture raw UART0 bytes or verify which stage dropped them.

All four ordinary GPIO fixture cases passed against the integrated clock. All RAM-loaded temples resumed installed firmware after readback and the case routes were restored. No flash was written. The Q25 Lab Mode APK and profile stayed active, and the earlier Bluetooth capture setting was restored. [Trials 065–067 receipt](evidence/hardware-linux-q25-touch-clock-default-065-067.json)

## 22.16. Trace UART0 touch relay bytes on both temples

Repeat 22.15 using `bf5ce856c40ecd1ef44d9662939e1a648f719c63`, `--pair-index 68`, and `--peer-uart-trace`. The diagnostic retains UART startup registers, event totals and the 64 most recent entries in RAM. It records each transmitted byte submitted to UART0, transmit timeouts, raw receive words with their error bits, parser decisions, bytes drained during clear, and the foreground routing outcome. A successful software write records acceptance at the UART data register. A physical line capture is needed to verify the signal at the pad.

Trial 068 checksum-verified both RAM loads and completed the right bond. The left never established a link. Neither panel received a Faceclaw frame and no physical taps were cued. Both RAM boots were released. The Lab Mode APK and profile and the original persistent Bluetooth capture property were verified before the phone disconnected.

For a seated test independent of the phone, repeat the trial 068 build from `6e0465f6d844305b6f9525993f55942b8b3f314e` with `--pair-index 69 --touch-local-display --peer-uart-probe`. Keep every trial 068 diagnostic flag. Boot the right receiver first and then the left. Leave both temples seated and both local patterns active. The left schedules two known touch relay records at firmware scene times 1,500 and 6,500 ms through the same writer as a live left tap. Allow both scheduled writes to finish before reading back the right and then the left.

Trial 069 recorded two identical 13-byte frames at the left UART0 data register. Each was `a7 04 00 01 00 00 00 00 00 00 00 84 34` with a verified CRC and no write timeout. Right UART0 returned zero receive words and the trace recorded zero error words, discards, parser rejects or valid frames. Neither Q25 nor the wearer participated in this run. The result establishes the software UART boundary under seated conditions. Pin-level transmission, the physical wire path, receiver pin sampling, and worn Lab Mode delivery remain open.

Both local patterns were confirmed by firmware presentation readback. All four ordinary GPIO emulator cases passed. Both temples were seated and released to installed firmware, and all case routes were restored without a flash write. [Trials 068 and 069 receipt](evidence/hardware-linux-touch-uart0-relay-068-069.json)

## 22.17. Check the forward UART0 pad mux

Repeat the seated probe in 22.16 with firmware `bb3debfafa64fa4fd12d8327c400809a816d3214` and `--pair-index 70`. This records all 22 Apollo510 pads that offer UART0 TX or RX immediately after the local rectangle is presented. The OpenCFW UART sync finalizer names GPIO0 and GPIO2, and the Apollo510 pin map identifies function 4 on those pads as UART0 TX and RX respectively. The baseline showed GPIO0 and GPIO2 as `0x03` on both sides with no UART0 function selected on any candidate pad. The left submitted both 13-byte records and the right reported no receive words. [OpenCFW sync HAL](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/55c7582ed30d8770813e9d4b0f448996143e29ca/g2/src/apollo-main/app/sync-hal/sync_hal.c) · [Apollo510 pin mapping](https://github.com/zephyrproject-rtos/hal_ambiq/blob/61b293a49db34030c545f99101f7ebf6a3050314/dts/apollo510/ambiq-apollo510-pinmux.h)

Repeat using firmware `91847862f40c26d2cb12dd1d714c3b4880358cd7`, `--pair-index 71`, and `--peer-uart-probe-mux` in addition to the flags from trial 070. Boot right then left, keep both temples seated and both local displays awake, and leave the pair running through both scheduled writes before right-then-left readback. The candidate changes only left GPIO0 to `0x104` for function 4 with push-pull output, and right GPIO2 to `0x14` for function 4 with input enabled. The readback verified those were the only candidate pads that changed, and UART0 startup registers matched the baseline.

The right received both left 13-byte frames byte-for-byte and accepted both CRCs. It recorded three preceding receive words, one with a UART error and two discarded while looking for a frame start. No test frame failed CRC. The right foreground handler logged both records with its app framebuffer inactive, as expected in the local display probe without a Q25 session. This verifies the forward UART path with both displays awake in the seated setup. Worn Lab Mode and the normal driver integration remain open.

Both temples returned to installed firmware and restored their case routes without flash writes. The four ordinary GPIO emulator cases passed. [Trials 070 and 071 receipt](evidence/hardware-linux-touch-uart0-mux-070-071.json)

## 22.18. Verify the integrated UART0 mux with worn Faceclaw

Repeat 22.15 with firmware `f6e024d5d85286349c754a89ae19cb6a24eb3248`, `--pair-index 72`, and `--peer-uart-trace`. The standalone peer driver applies the role-specific forward mux at UART0 startup. It selects left GPIO0 TX with push-pull output and right GPIO2 RX with input enabled. The seated probe flag for enabling the mux has been removed. Use the regular Q25 Lab Mode APK, bond right then left, verify both lenses acknowledged the same app frame, and wait at least eight seconds after both temples are out before beginning the two taps per side. Save the app timing and HCI captures and read back both temples after reseating.

Both app links rendered frame 2 and the wearer confirmed the pattern. Both pads produced two press/release pairs. The first left pair emitted a tap subtype. The left submitted one complete UART0 record, the right accepted it with a valid CRC, and Faceclaw received a left-source click. The second left pair emitted no tap subtype, so the left submitted no second UART0 record. Both right pairs emitted tap subtypes and Faceclaw received both right-source clicks. All three notifications appeared on the right BLE link and reached the app's JavaScript listener. Neither link disconnected during the tap window.

**Accepted November 29, 2026.** Bilateral awake single-tap delivery passed on the worn RAM pair. The wearer noted possible interference with contact on the touchpad. The trace did not establish why the second left gesture was unclassified. Tap consistency and the remaining gestures still need physical coverage.

The pad readback confirmed left GPIO0 `0x104` and right GPIO2 `0x14`. All seven left and eight right IOM5 reads decoded, with GPIO27 high after each read. The right UART0 counted 100 receive words during the run. It discarded 53 carrying hardware error bits and 34 while seeking a frame start. The remaining 13 formed the accepted relay record, with zero CRC rejects. The 64-entry recent-event buffer could not retain the entire receive history, so this run does not establish when most discarded words arrived or what caused them.

Both temples resumed installed firmware, case routing was restored, and no firmware was flashed. The Q25 Lab Mode APK and profile stayed active and the original Bluetooth capture setting was restored. All four ordinary GPIO fixture cases passed. The separate peer-input fixture compiled with the integrated driver. [Trial 072 receipt](evidence/hardware-linux-q25-touch-uart0-mux-default-072.json)

## 22.19. Check awake double taps and holds on both temples

Repeat 22.18 with firmware `d60ad5cea3c4fdaeff9b6a2a0c8f8417b12b5b28`, `--pair-index 73`, and `--awake-gesture-check`. The opt-in test forwards the decoded double-tap subtype as event 3 and the first decoded hold and its release as events 9 and 10. The left still relays through UART0 and the right sends each event over BLE with its origin. Cue one roughly two-second hold and release per side first. Then cue two quick taps on the left and on the right. Leave the right double tap last because the app can blank the displays in response to a double tap. Compare the native decode and JavaScript timeline with the patched-stock event contract. [Faceclaw/45 hold forwarding](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/gesture_fwd.c) · [Faceclaw protocol event codes](https://github.com/jimrandomh/faceclaw/blob/0.9.1/native/kotlin/shared/src/commonMain/kotlin/com/faceclaw/app/g2protocol/BleProtocol.kt)

**Passed at the worn RAM event-delivery boundary.** Both displays acknowledged the known Lab Mode frame. The Q25 received source 3 events 9 and 10 for the left hold, source 1 events 9 and 10 for the right hold, and event 3 from the correct source for both double taps. All six reached Faceclaw's JavaScript listener. The left wrote three complete CRC-valid peer records and the right accepted all three with zero CRC rejects. The wearer reported no visible change for either hold or the left double tap. The wearer reported that the image went dark after the final right double tap. Both eyes acknowledged frame 3 after that gesture. Both links stayed up during the cues. The comparison used the patched-stock event contract and did not replay the gestures on stock hardware.

Right UART0 discarded 88 other receive words during the run. The recorder retained 64 events and could not establish when most discarded words arrived. The left GPIO trace also reached its retention limit after preserving the gesture IRQs and reads. Four ordinary GPIO fixture cases passed. Both temples returned to installed firmware and no flash was written. Lab Mode stayed selected on the Q25. The gesture path remains opt-in. Physical Neural Band handwriting is deferred until the standalone build is usable day to day. [Trial 073 receipt](evidence/hardware-linux-q25-touch-double-hold-073.json)

## 22.20. Check directional swipes on both awake temples

Build firmware `ea4861709ffde4cb01847420a01711b676987590` with the trial 073 physical flags, `--pair-index 74`, and `--awake-swipe-check` in place of `--awake-gesture-check`. The awake driver now enables the previously verified double taps and hold/release pairs by default. The swipe option forwards the existing scroll subtypes as event 1 (up) and event 2 (down). Keep the Q25 in Lab Mode with both displays awake. Cue one swipe toward the lens and one toward the ear for each temple, with the temples settled and the gestures separated. Even's G2 controls reference maps lensward motion to up and earward motion to down. [G2 controls reference](https://support.evenrealities.com/hc/en-us/articles/13754911116047-How-to-Control)

The request for a static test pattern did not yield matching acknowledgments for that pattern. Both lenses acknowledged the same live Faceclaw frame, and the wearer confirmed both were on before the cues. The Q25 recorded the following source-qualified events.

| Cue | Scroll up | Scroll down | Other events in the window |
| --- | ---: | ---: | --- |
| Left toward lens | 0 | 2 | None |
| Left toward ear | 6 | 2 | One click |
| Right toward lens | 0 | 3 | One click and two double-clicks |
| Right toward ear | 2 | 0 | None |

The left submitted 11 peer records and the right accepted all 11 with zero CRC rejects. Phone BLE capture verified scroll delivery from both temples. The available Faceclaw timing exports confirmed JavaScript receipt for eight scroll events, all left-source, and logged unchanged surfaces for those eight. They did not retain the right-source scroll records. The wearer noticed a visible change after the final right swipe and suggested earlier changes may have been too slow to notice. The app was rendering live frames during the test, so the visible change cannot be attributed to a specific scroll event from this capture.

This verifies the swipe transport in RAM and leaves direction and gesture classification open. The clear one-direction windows reported the opposite code from the expected G2 direction. Repeat direction checks before making the swipe option a default. Both links stayed connected during the cues. Both temples returned to installed firmware, no flash was written, and Lab Mode stayed selected. Both physical images also compiled with the swipe option disabled. Four ordinary GPIO fixture cases passed. [Trial 074 receipt](evidence/hardware-linux-q25-touch-swipes-074.json)

For the parity check, capture both physical swipe directions on each temple with regular Faceclaw and its patched stock firmware while the same scrollable screen is awake. Record the originating temple, BLE event code, and navigation result for each cue, then repeat with the standalone RAM build. Faceclaw's shell maps event 1 to scroll up and event 2 to scroll down. The physical motion that produces each event on patched stock is still unverified.

**Trial 075 stopped before the gestures.** The Q25 daily profile authenticated both installed-firmware temples and accepted the prelude. In the initial Bluetooth capture the right link dropped three times with reason `0x13`. Reinstalling the saved daily Faceclaw 0.9.1 APK and retrying after a verified reseat and Bluetooth restart still failed to establish a stable pair. In that retry capture only the right link appeared, and it closed with reason `0x16`. The wearer reported the Even UI throughout. The run did not verify the installed Faceclaw firmware revision or reach an awake Faceclaw screen on both lenses.

The standalone pair compiled from `caf14a235e353a966c34796f8b050714da5cd909` with the trial 074 flags and `--pair-index 75`. The resulting images were saved for the second pass. No RAM load, swipes, or flash writes occurred. Both case contacts were verified at cleanup. The Q25 Lab APK hash, selected profile, and original Bluetooth capture setting were restored and verified. Before repeating, establish a stable normal connection using the daily app and confirm a scrollable Faceclaw screen is visible on both lenses. Keep the stock comparison first.

The wearer identified re-pairing as the step needed for regular Faceclaw and reported the stock mapping as scroll up toward the lens and scroll down away from the lens toward the ear. No stock BLE event codes or per-temple logs were captured for that report.

### Trial 076. Verify patched-stock swipe direction in Lab Mode

Build `906508466b6937ebd3437a23b694ef032e3242e9` with the trial 074 flags and `--pair-index 76`. The `--awake-swipe-check` path now swaps the outgoing scroll codes at the right temple's BLE boundary for local and relayed input. Boot and bond right first, then left. Keep Lab Mode awake on both displays. After matched live frame acknowledgments and wearer confirmation, cue left lensward, left earward, right lensward, and right earward. Compare the source-qualified Q25 notifications and the observed direction for each cue, then reseat and read both temples back.

**Passed all four directions in RAM.** Left lensward produced four event 1 notifications and left earward produced three event 2 notifications. Right lensward produced three event 1 notifications and right earward produced two event 2 notifications. All carried the correct source. The wearer confirmed that the UI moved in the expected direction on all four cues. The test confirms direction and visible response with swipes enabled. One physical swipe can produce several notifications.

Both BLE links stayed up through the four cues. The right accepted all seven left UART records with zero CRC rejects. Both temples resumed installed firmware and restored case routing after readback. Lab Mode stayed selected and the original Bluetooth capture setting was restored. No firmware was flashed. [Trial 076 receipt](evidence/hardware-linux-q25-touch-swipe-parity-076.json)

## 22.21. Verify touchpad display wake on both temples

Build `15e95707e1a68aac5ee1b1da42adaa721b8e6a46` with `--pair-index 77 --live-log --run-ticks 1200 --panel-crystal-delays --no-forced-disconnect --awake-touch --touch-wait-rx --touch-iom-trace --touch-wait-cmdact --peer-uart-trace`. The physical touch driver now forwards the corrected swipe directions whenever awake touch is enabled. Rebuilding with the trial 076 pair index and otherwise matching flags reproduced both trial 076 image hashes without `--awake-swipe-check`.

Boot and bond right first, then left. Wait for both eyes to acknowledge a visible Lab Mode frame and have the wearer confirm the UI while undocked. At the launcher, cue a right double-tap to blank both displays. Verify both acknowledge black before cueing the left double-tap to wake. Repeat the right double-tap to blank, then cue a separate right double-tap to wake. Compare the source-tagged event and first visible acknowledgments after each wake, then reseat for readback.

**Trial 077 passed connected display wake on both temples.** Both eyes acknowledged black frames 21 and 30. Left-source double-click event 3 restored visible frame 22 to both eyes. Right-source double-click event 3 restored visible frame 31 to both eyes. The wearer confirmed both blank transitions and both wakes. The right wake window also contained two right-source Scroll Up notifications. Both app BLE links stayed up through the sequence. Lab Mode kept the display session active during blanking. Wake after session suspension and local fallback remain unverified.

Both temples resumed installed firmware after verified reseat and readback. Lab Mode stayed selected, the prior Bluetooth capture setting was restored, and no firmware was flashed. [Trial 077 receipt](evidence/hardware-linux-q25-touch-wake-077.json)

## 22.22. Try touchpad wake after both framebuffer leases are released

Use firmware `6cb1204e1ee1a34a17681571f41fb7eba7173369` with the 22.21 flags and `--pair-index 78`. On the Q25 app base `52e77e21c0ea7ba15100af6c79bcef182924aaea`, apply the [temporary Lab Mode release patch](firmware/standalone/hardware/android/q25-lab-release-framebuffer.patch), build a fresh Android shared AAR and debug APK, and use Android build revision 4 for the installed 0.9.1 baseline. The patch includes the existing bench allowance for long first-frame ACKs. Back up and verify the installed APK and daily and lab preferences before the temporary in-place install.

Set `developer.suspendEvenHubWhenScreenOff` to true in the lab profile and keep the screen timeout set to never. Regular Faceclaw suspension keeps renewing the framebuffer lease. The temporary standalone lab path sends operation 6 on both links after shutdown and suppresses framebuffer renewals until resume. Use right-then-left RAM pairing. Confirm a visible frame on both lenses, then have the wearer undock and use one right double-tap to blank the UI. Verify the bilateral black frame and both operation 6 writes on the connected app links before separately cueing a left and right double-tap. If the first wake succeeds, blank and release again before the second. Capture any field 102 wake notification, CLAIM and READY, framebuffer reacquire, subsequent visible frame, and link changes. Reseat and read both temples back. Inspect the framebuffer acquire/release counters and active flags in `control_state`, and the double-tap bit in the touch trace. Restore and verify the original phone APK and preferences.

**Trial 078 reproduced a wake failure on both sides.** Both lenses acknowledged black frame 19. Faceclaw sent operation 6 to each temple about 10 ms apart, and both temples reported one release with the framebuffer lease inactive in RAM. Both app links stayed connected through the wake cues. Both touch controllers decoded double-tap reports during the session, but after the release the Q25 saw no forwarded touch or wake event, no framebuffer reacquire, and no new visible frame. The wearer confirmed both lenses stayed dark after each cue. The only forwarded double-click in the capture was the earlier right tap that blanked the displays.

The separate wake takeover lease was inactive on both temples. The Q25 sent operation 2 and neither temple recorded an acquire. This run establishes the current behavior after framebuffer release. The deferred wake handshake with the wake takeover lease active remains open.

Both temples were reseated, read back, and returned to installed firmware. The original Q25 APK, lab and daily preferences, and Bluetooth capture setting were verified after cleanup. No firmware was flashed. [Trial 078 receipt](evidence/hardware-linux-q25-touch-wake-released-078.json)

## 22.23. Arm wake takeover before framebuffer release

Build the same standalone firmware as trial 078 with `--pair-index 79`. Use the same Q25 base and first apply its framebuffer release patch. Then apply the [wake takeover patch](firmware/standalone/hardware/android/q25-lab-arm-wake-before-release.patch). It waits for both wake-acquire writes before sending either framebuffer release. Repeat the same right-first pairing, sleep, bilateral black frame, separate left and right wake cues, and reseat. Confirm both connected app links, both operation 1 writes before the first operation 6 write, and no intervening wake lease release before cueing either wake. Capture field 102 wake notifications, CLAIM (operation 3), READY (operation 4), framebuffer reacquire (operation 5), and any new visible frame.

**Trial 079 reproduced the failure with wake takeover active.** Both eyes acknowledged black frame 24. The second wake acquire went out 13 ms before the first framebuffer release. Both links stayed up through both cues. When read back, each temple had accepted three wake acquisitions including renewals and one framebuffer release. Both wake takeover flags were active and both framebuffer flags were inactive. Both touch controllers decoded double-tap reports. After release and through the final wake report, the Q25 recorded zero touch or wake notifications, zero CLAIM, zero READY, and zero framebuffer reacquires. Both lenses stayed dark after each wake cue.

The physical poll currently only forwards decoded local and relayed touches with an active framebuffer lease. The fixture already routes an idle double-tap into the session wake offer and field 102 notification. Reuse that route in the physical connected path for the next isolated check. The OpenCFW touch and UART0 references remain useful for ingress and the inter-temple relay. Both of those paths already have physical coverage in the awake setup. Local fallback and deeper power-state wake remain open.

Both temples returned to installed firmware. The original Q25 APK, lab and daily preferences, and the Bluetooth capture setting were restored and verified. No firmware was flashed. [Trial 079 receipt](evidence/hardware-linux-q25-touch-wake-armed-079.json)

## 22.24. Route physical idle double-taps to Faceclaw wake

Build `8172a3376500bfcda2b8542ce3d278b61f231e06` with the trial 079 flags and `--pair-index 80`. Reuse the signed trial 079 Lab Mode APK with the armed wake release patches. The physical driver uses the fixture's wake offer for a decoded double-tap while the wake takeover lease is active and the framebuffer lease is released. The left temple sends that tap over UART0 and the right sends the field 102 wake notification. A pending nonce suppresses duplicate offers, and an expired offer clears for another connected attempt.

Pair right first, then left. Verify the visible Lab Mode frame on both lenses and move to the worn setup. Use a right double-tap to blank both lenses. Verify the wake lease is armed on both links and both framebuffer releases reached the controller before cueing the left wake. Verify its visible stereo recovery and nonce-matched CLAIM and READY. Blank and release again before cueing the right wake. Reseat after the second wake and read back both temples. Preserve the Bluetooth capture covering both cycles and restore the original app and settings.

**Trial 080 passed bilateral connected wake after framebuffer release.** Both wake offers traveled on the original right BLE link. The left gesture produced nonce 1 after black frame 19 and restored visible frame 20. The right gesture produced nonce 2 after black frame 36 and restored visible frame 37. The phone sent matching CLAIM and READY to both temples for each offer, reacquired both framebuffer leases, and acknowledged a visible frame on both eyes before READY. The first right-side CLAIM followed its offer by 10 ms for the left gesture and 14 ms for the right gesture. The first right-side READY followed by 2,269 ms and 2,286 ms respectively. The wearer confirmed that both lenses woke on each cue. Both app BLE links stayed connected through both cycles.

All four existing GPIO touch cases passed. This verifies the connected wake path with the diagnostic Lab Mode app arming wake takeover. Local fallback and the ordinary app's wake lease policy remain outside this check.

The left submitted one 13-byte UART0 record and the right accepted one wake gesture with zero CRC rejects. Both temples recorded two framebuffer releases. Both were read back and returned to installed firmware after a verified reseat. The original Q25 app, lab and daily preferences, and Bluetooth capture setting were restored. No firmware was flashed. [Trial 080 receipt](evidence/hardware-linux-q25-touch-wake-routed-080.json)

## 22.25. Verify connected touchpad wake with regular Faceclaw

Build `ea3ff9fe251a24ab6b25829783667a849409406a` with the 22.21 flags and `--pair-index 81`. Use the unchanged Q25 Faceclaw APK from before trial 080. Enable `developer.suspendEvenHubWhenScreenOff` in Lab Mode and set the display timeout to never. Keep both BLE links connected. Pair right first, then left, and verify a visible stereo frame. Wear the glasses and use a right double-tap to blank both lenses. Verify the mode-0 EvenHub shutdown request and check both framebuffer and wake lease states before cueing the left wake. Blank again and repeat the checks before cueing the right wake. Capture touch events, wake offers, CLAIM and READY, visible stereo acknowledgments, and any link changes. Reseat for RAM readback and restore the prior Lab Mode preferences.

**Trial 081 passed visible wake for both temples with the regular app.** Both lenses acknowledged black frames 16 and 30. Faceclaw sent a shutdown request on the right link in each cycle and kept both framebuffer leases active. Both shutdown acknowledgment waits timed out, and the original BLE links remained connected. The separate wake takeover leases stayed inactive. A source-tagged foreground double-click from the left restored visible frame 18 on both lenses, and one from the right restored visible frame 32. The app replayed the prelude after each tap. The wearer confirmed both lenses woke each time. The capture contained no wake offer, CLAIM, or READY. This verifies the regular app's connected recovery after the shutdown request. A firmware-acknowledged suspend and local fallback remain open.

RAM readback confirmed four framebuffer acquisitions including renewals, zero framebuffer releases, and zero wake acquisitions on each temple. Both temples returned to installed firmware after a verified reseat. The Q25 APK hash stayed the same and the original lab preferences, daily preferences, and Bluetooth capture setting were verified after cleanup. No firmware was flashed. [Trial 081 receipt](evidence/hardware-linux-q25-regular-app-touch-wake-081.json)

## 22.26. Acknowledge mode-0 shutdown and resume on the same links

Repeat 22.25 with the same installed Q25 app and Lab Mode settings. Build `89e6106aba1e3279e49c96e8ed71eca9d1c40d39` with `--pair-index 82` to reproduce the initial suspend change. Build `274124bcd779adc6687500166719b6951da33026` with `--pair-index 83` for the corrected test. The driver acknowledges the request's EvenHub magic, emits SYSTEM_EXIT, and pauses display work on the receiving temple until the prelude. The framebuffer lease and scene resources stay held. Verify the shutdown ACK and SYSTEM_EXIT in the BLE capture before each separate wake cue. Check the first compressed record on resume for a reset marker, then verify its ACK and the first visible frame on both lenses.

Trial 082 acknowledged shutdown and sent SYSTEM_EXIT, but the left double-tap failed to restore the UI. Faceclaw replayed the prelude and sent a compressed resume record on the original right link without a compression reset marker. The initial implementation had cleared its receive stream at shutdown. The right returned no display ACK before the resume timed out, and Faceclaw reconnected. The wearer reseated the temples and the trial was ended before the right wake cue.

**Trial 083 passed both acknowledged shutdown and wake cycles.** The corrected firmware retained the per-link compression stream. Both shutdown requests received matching ACK and SYSTEM_EXIT, and Faceclaw replayed the prelude after each double-tap. The first right resume records again had no reset marker and were acknowledged on the original link. Both lenses acknowledged visible frame 20 after the left wake and frame 33 after the right wake. The wearer confirmed two dark lenses and visible recovery in each cycle. Both BLE links and framebuffer leases stayed active throughout the corrected test. The four existing GPIO touch checks passed.

This covers logical EvenHub suspension while connected. MCU deep sleep, panel power-off wake, and local wake without the phone remain open.

Both trials restored the installed firmware, the previous Lab Mode preferences, and the Bluetooth capture setting. The daily preferences and the unchanged Q25 APK were verified. No firmware was flashed. [Trials 082–083 receipt](evidence/hardware-linux-q25-evenhub-suspend-wake-082-083.json)

## 22.27. Wake both lenses locally without phone links

Build `46c7aa28a540d0e0164f02de3f423bf222687bc4` using the pinned physical stereo toolchain and dependencies.

```sh
python3 firmware/standalone/hardware/stereo/build.py --output build/trial-084 \
    --zlib-source build/dock-compare/deps/zlib \
    --cordio-archive build/dock-compare/deps/cordio.tar.gz \
    --pair-index 84 --live-log --run-ticks 1200 --panel-crystal-delays \
    --no-forced-disconnect --awake-touch --touch-local-wake \
    --touch-wait-rx --touch-iom-trace --touch-wait-cmdact --peer-uart-trace
```

Turn off Bluetooth on the Q25 and verify the adapter is off. RAM-boot right, then left, using the pinned case recovery route. Verify the adapter is still off. Undock with both touchpads untouched and confirm both lenses start dark. Double-tap the left touchpad and watch for a green rectangle on each lens. Wait for both lenses to go dark again, then repeat on the right. Reseat and verify both case contacts. Confirm the adapter stayed off, read back each temple, and return both temples to installed firmware before restoring the Q25's Bluetooth setting.

**Trial 084 passed on both temples.** The wearer saw the green rectangle on both lenses after each double-tap and confirmed both lenses returned to black each time. Each temple recorded zero BLE connections, bonds, and disconnects, one local double-tap, one peer wake request, two pattern commits, and three powered-black commits including startup. The two pattern signatures matched. Each UART0 sent five bytes and accepted one wake frame with zero CRC rejects. The receive traces also counted UART errors and sync rejects outside the accepted frames. Four existing GPIO fixture cases passed.

The opt-in fallback reuses the fixture's wake state and relays across UART0 in both directions. The physical panels stayed powered during black. Panel-off and MCU deep-sleep wake, automatic fallback after a failed connected takeover, and long-run UART reliability remain unverified. Both temples were read back, installed firmware was restored, and Q25 Bluetooth was turned back on. No firmware was flashed. [Trial 084 receipt](evidence/hardware-linux-local-touch-wake-084.json)

### Prepare the connected takeover fallback check

December 2, 2026 host and build checkpoint. Run the sanitizer command from [Milestone 8](#8-android-settings-and-display-lease-controls). The control test covers fallback at 400 ms when the phone never claims a wake. The new case sends a valid CLAIM, withholds READY and verifies one fallback at 5,000 ms from claim. A late READY is ignored and a subsequent offer can start with a new nonce.

At this host checkpoint, the connected physical touch poll consumed the expired signal only to rearm the next double-tap. The local pattern build displayed only when the phone link was absent. An offline control pair built with `--pair-index 36 --audio-mtu-check --awake-touch --panel-crystal-delays --touch-local-wake --no-forced-disconnect --run-ticks 12000` and the pinned dependencies. The connected default application also built with `--application-image --persistent-bonds --pair-index 130` and selected the previously verified 2,400-baseline panel-luminance policy without a test flag. No hardware or phone settings changed.

For physical acceptance, keep both BLE links up and release the phone framebuffer leases while leaving the wake leases active. Suppress CLAIM for one double-tap, then allow CLAIM and suppress READY for a second. The failed takeover should display the local fallback once on both lenses without stealing the framebuffer if Faceclaw acquires it. Repeat with the other temple as the origin and run a normal CLAIM/READY control to check that it suppresses fallback. Require a fresh stereo acknowledgment on the same two links after the deliberate fault is cleared. [Host and build receipt](evidence/connected-wake-fallback-host-baseline.json)


### Exercise connected wake fallback on both temples

Build the opt-in physical RAM images from this checkpoint with pinned zlib and Cordio inputs. Use a fresh pair index even when repeating the same procedure. Keep the application image with its current features installed.

```bash
python3 firmware/standalone/hardware/stereo/build.py \
  --output "$trial" --zlib-source "$zlib" --cordio-archive "$cordio" \
  --pair-index "$pair_index" --audio-mtu-check --run-ticks 12000 --awake-touch \
  --no-forced-disconnect --panel-crystal-delays --no-head-up \
  --touch-wait-rx --touch-wait-cmdact --connected-wake-fallback
```

Use the [Q25 fault overlay](firmware/standalone/hardware/android/q25-lab-connected-wake-fault.patch) in a disposable checkout of the regular Faceclaw app at `6a3c3eab1f8b2a442ffb645fb1763216af05cf5c`. Rebuild the shared Kotlin AAR and the debuggable APK. Back up the original app and profiles, install the temporary APK, and put `no-claim` in the app-private `files/wake-fallback-bench.mode` before starting it. Select Lab Mode with `developer.suspendEvenHubWhenScreenOff` on, the Band disabled, and screen timeout off. Pair the left RAM identity first, then the right. Confirm that both acknowledge Home before undocking.

Double-tap right to sleep. Confirm the shutdown acknowledgment, then verify wake-lease acquisition and framebuffer release on both links. Double-tap left and right separately in `no-claim`, taking care to let the rectangle expire and both lenses go dark between taps. Change the marker to `no-ready` without restarting the app or breaking either link. Repeat for each temple and allow up to seven seconds for the rectangle. The connected local path uses the same green rectangle on both lenses and displays it for three seconds. The host deadline is 400 ms with no CLAIM and 5,000 ms from CLAIM without READY. Change the marker to `control` for the ordinary wake path and verify fresh bilateral Home acknowledgments, CLAIM and READY on the same links. Reseat both temples, collect the six-word fallback reports, restore the installed boots, remove the marker, and restore the original app and settings.


**Pair 037 reproduced both connected fallbacks.** Both touchpads triggered the rectangle on both lenses with no CLAIM. With bilateral CLAIM and no READY, the wearer confirmed the same rectangle after two left-side attempts and three right-side attempts. The HCI trace shows two offers in each fault phase. It does not identify why the extra physical attempts produced no additional offers. The right-temple control returned Home on both lenses, which stayed visible past ten seconds. The first fresh stereo frame was acknowledged by both temples 971 ms after the control offer. Both READY writes used its nonce and the original links, which stayed up across all five offers.

The right RAM report counted five touch offers and four expirations. Both temples reported four UART0 relays, four local visible commits and four local dark commits with the same visible signature. Both reported zero invalid touch frames. The first pair, 036, stayed awake because the only right touch report failed decoding without the qualified IOM5 waits. A retry build with extra IOM5 and UART traces exceeded the reserved RAM stack budget. Pair 037 used the waits and omitted those traces. Both case readbacks confirmed normal boot release and no flash writes. The original Q25 APK, profiles and HCI setting were restored. The sanitizer test passed and rebuilding the default persistent-bond application produced byte-identical images on both sides. [Pairs 036–037 receipt](evidence/hardware-linux-connected-wake-fallback-036-037.json)

**Follow-up after parity.** Count the physical double-tap decodes and first-attempt success by side for each fault window. Compare existing behavior with any change to touch gesture handling or fallback timing. Pair 038 recorded first-attempt success for all four fault cues.


### Enable connected wake fallback in standalone application images

Build both roles with the pinned dependencies and `--application-image --persistent-bonds --pair-index 130`. The application builder selects connected wake fallback with the usual touch timing, head-up classifier and synchronized luminance. Only a new connected double-tap offer can schedule this local pattern. A later head-up offer has its own origin. Fallback requires the phone framebuffer leases to be released and the wake leases to remain active.

Both default application images compiled with the fallback report present. The equivalent connected RAM recipe above also compiled with head-up enabled by omitting `--no-head-up`. The disconnected local wake control compiled byte for byte against the preceding offline fallback build. The session-control host test passed with address and undefined behavior sanitizers. [Build receipt](evidence/connected-wake-fallback-default-build.json)

**Pair 038 passed the integrated RAM check.** Build commit `3a0194cb78eaeb3c4b1dcd205c769fe5bd5a031a` with the connected RAM command above, omitting `--no-head-up` and using a fresh pair index. Use one double-tap per cue and observe for ten seconds without retrying. With CLAIM withheld and then with READY withheld, the first left and right double-taps each produced a rectangle on both lenses and both went dark again. The BLE capture contains two offers without CLAIM, two offers with bilateral CLAIM and no READY, and one normal offer with matching bilateral CLAIM and READY. All five offers used the original app links.

The last right double-tap restored Home. The right and left frame acknowledgments arrived 847 ms and 1,163 ms after the offer, a 316 ms gap. The wearer saw right first and confirmed Home stayed visible on both. Both temples counted four local visible and four dark commits with matching rectangle signatures. Both had zero invalid touch frames or UART touch overflows. The right IMU and light sensor sampled during the run, and no ambient brightness transition occurred. Both temples returned to installed Rev 45 and the original Q25 app, settings and logging were restored. No firmware was flashed. [Pair 038 receipt](evidence/hardware-linux-integrated-wake-fallback-038.json)

**Follow-up after parity.** Compare the same phone-rendered screen against a local scene on both temples, using a shared scheduled presentation time. Measure wake-to-visible latency and the actual optical gap between lenses. Pair 038 gives the initial phone-frame acknowledgment timing for comparison.


### Verify whether Rev 45 uses on-glasses wake word detection

December 2, 2026 source audit. Extract the embedded patch set from `app/g2/firmware/cfw-patches.ts` at private Faceclaw commit `4091ae29ae632226da280d869556b48c88ab934c`. It matches the lab app at `6a3c3eab1f8b2a442ffb645fb1763216af05cf5c`. Replay patches against the pinned Even 2.3.0.24 OTA from [19.3](#193-restore-regular-faceclaw-rev-45-in-blackwall), verifying old bytes, OTA hash, component CRCs and application bytes against the Trial 160 rollback image. Only the main application payload changed. The audio codec payload matched stock. Rev 45 redirects the stock Even AI display controller through the Faceclaw lease hook. In the phone app, `G2Event` decodes Even AI SID `0x07`, the dashboard handles `EVEN_AI_WAKE_UP`, and the shell starts hands-free voice input by default. Upstream describes the same glasses-originated “Hey Even” takeover. [g2flash feature description](https://github.com/jimrandomh/g2flash#modifications) · [Source audit receipt](evidence/rev45-wake-word-source-audit.json)

Rev 45 supports spoken wake. The owner deferred that feature for the standalone M22 sign-off. Pair 038 qualified touch wake and same-link stereo recovery. The modeled wake event verified the app route only. This audit neither ran an acoustic test nor established which processor performs Rev 45 keyword inference.

For the next physical check, keep Rev 45 installed and capture one spoken “Hey Even” from connected display standby without using a touchpad, Band or phone control. Require a glasses-originated `EVEN_AI_WAKE_UP` before the phone starts microphone capture, and record the display and voice action. Use a non-trigger phrase as the control. Then isolate the GX8002 standby notification on the standalone RAM pair. If the resident codec can report the keyword, forward it into the existing SID `0x07` path and verify hands-free capture on both original BLE links. Measure standby behavior separately from active mono capture. The [GX8002 vendor documentation](https://git.nationalchip.com/bux/ai_audio_docs/release/en/software/lvp/SDK%E5%BC%80%E5%8F%91%E6%8C%87%E5%8D%97/SDK%E5%BC%80%E5%8F%91_FAQ/%E4%BA%8C%E6%AC%A1%E6%A0%A1%E9%AA%8Clinux%E9%A9%B1%E5%8A%A8%E6%96%B9%E6%A1%88/) documents offline wake capability, with the G2’s implementation still to verify.

If reuse fails, [ESPHome microWakeWord](https://github.com/esphome/micro-wake-word-models#license) offers Apache-2.0 model weights for a standalone prototype. Its [pretrained Okay Nabu manifest](https://raw.githubusercontent.com/esphome/micro-wake-word-models/main/models/v2/okay_nabu.json) lists a 26,080-byte tensor arena. A different phrase can validate the runtime and audio path. Preserving “Hey Even” requires a model for that phrase. Establish total RAM, standby draw and wake behavior on the physical pair before default integration.


### Identify Rev 45 keyword model packaging

The local stock 2.3.0.24 and 2.3.2.14 codec payloads are byte-identical. Both are 326,092-byte FWPK version `0x203` containers with a 38,236-byte type 1 boot container and a 287,808-byte type 2 flash image. The declared offsets and CRC32s validate. The type 2 image contains GX8002B board, SNPU, BunKws, threshold and keyword-decoder diagnostics alongside a wake message for the stock phrase. No bare TFLite FlatBuffer identifier was found in either section. This is a signature scan and does not exclude a compressed or transformed input model.

[OpenCFW’s G2 driver reconstruction](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/main/g2/docs/reference/findings-hardware-drivers.md#gx8002-host-link-drivercodec-0x57ba880x57daxx-and-audio-thread-0x53c2be0x53ce72) identifies FWPK type 1 and 2 and traces the GX8002’s separate keyword event to Apollo over UART3 with GPIO29 signaling. The matching `LVP_MAX_DECODE` diagnostic tag in [NationalChip’s SDK](https://github.com/NationalChip/lvp_kws/blob/8bf9ee5cb6eeb226011e61c15fa4981b83b93bd5/lvp/vui/kws/max_decoder.c) uses the SNPU model outputs and a thresholded history window. The [vendor deployment guide](https://document.nationalchip.com/en/software/lvp/SDK%E5%BC%80%E5%8F%91%E6%8C%87%E5%8D%97/SDK%E5%BF%AB%E9%80%9F%E5%85%A5%E9%97%A8/NPU%E6%A8%A1%E5%9E%8B%E9%83%A8%E7%BD%B2%E6%8C%87%E5%8D%97/) describes generated model data and code compiled into codec firmware. Together these point to vendor-compiled codec-side inference with a separate decoder. The exact stock model serialization, training graph, and compiler settings remain unverified. This inspection did not extract or reuse stock weights.

**Follow-up after parity.** Train a detector for our own phrase. Compare both detectors under matched worn playback with held-out speakers, varied noise and ordinary conversation. Report missed triggers, false accepts per hour, wake-to-listening latency and standby draw. For our build, report model bytes, added firmware bytes and peak working RAM. Keep the stock size comparison open until the standalone stock model footprint can be measured separately from the full GX8002 image.

### Verify stock GX8002 convolution weight precision

Use the reconstructed command emitters from openCFW `v2.2.6.10` at `6ef58ebfabe35e8bcdb8009bdf503324093dc353` and the pinned NationalChip GRUS simulator at `0637b47c8fa0031f8f5651a903cd7d14716382fd`. The stock codec hash in openCFW's weight provenance matches the [Rev 45 audit](evidence/rev45-wake-word-source-audit.json). Replay only command records. The depthwise arithmetic control uses synthetic buffers.

```bash
out=$(mktemp -d)
for file in kws_conv_commands.c kws_conv_commands.h; do
  git -C "$opencfw" show "6ef58ebfabe35e8bcdb8009bdf503324093dc353:g2/src/codec/npu/$file" > "$out/$file"
done
git -C "$gxdnn" show 0637b47c8fa0031f8f5651a903cd7d14716382fd:grus/lib/libcmodel.a > "$out/libcmodel.a"
cc -Wall -Wextra -Werror -O2 -I "$out" firmware/standalone/tests/gx8002-conv-precision.c \
  "$out/kws_conv_commands.c" "$out/libcmodel.a" -lstdc++ -lm -Wl,--gc-sections -o "$out/conv-precision"
"$out/conv-precision"
```

**Passed at host scope.** All five standard convolutions lowered to 210 matrix-multiply tiles selecting byte-weight decode. The simulator selected 90 bitmap loads. Clearing the stock storage-mode bit in each command disabled byte decode and bitmap loads on all 210 matched tiles. The vendor's byte decode applies FP16 scale and offset before FP16 arithmetic. All four depthwise convolutions lowered to 480 tiles whose kernel reads weights as 16-bit values. Every tile returned exact FP16 results with synthetic weights of 1.0 and 2.0. Those two FP16 representations share the same low byte and produce different outputs. [Host test receipt](evidence/gx8002-conv-precision.json) · [NationalChip quantization guide](https://document.nationalchip.com/en/software/lvp/%E9%9F%B3%E9%A2%91%E7%AE%97%E6%B3%95%E5%8F%8ANPU%E5%BC%80%E5%8F%91/NPU%E5%BC%80%E5%8F%91%E6%8C%87%E5%8D%97/NPU%E9%87%8F%E5%8C%96%E7%B2%BE%E5%BA%A6%E8%AF%95/)

The stock-matched starting point for an independently trained phrase is native 8-bit weight storage for standard convolution and fully connected layers, with FP16 depthwise weights and FP16 arithmetic. The command stream is the compiled model program. The GX8002B accelerator and its firmware runtime execute it, and the audio frontend and keyword decoder handle its input and wake decision. These checks do not measure hardware standby draw or recognition accuracy.

### Compile the existing Hey Capri v2 checkpoint for GRUS

Host-only December 4, 2026. Use the local Wakesmith run `20261201-213058` and its TensorFlow streaming SavedModel. Export the six history tensors as explicit inputs and outputs and freeze the trained variables. Lower static splits and slices to Slice, remove the inference graph's control-only nodes, and omit TensorFlow 2-only attributes that carried default values. Split each time-axis depthwise kernel longer than 11 taps into shorter valid convolutions with appropriately offset inputs, then sum the results. The filter pieces preserve the original trained coefficients. The resulting float graph matched all 160 seeded feature chunks to within `2.24e-8` of the original SavedModel, with state carried between calls.

Compile `stream-explicit-grus.pb` using `gxnpuc` 1.6.2 under CPython 3.7.12 and TensorFlow 1.15.5. Use GRUS, NPU32, C output, `COMPRESS: true`, and `CONV2D_COMPRESS: true`. Supply the saved model's three-frame input and six state input shapes. Select the score and six state outputs. The compiler's weight report lists five standard convolutions and the classifier's fully connected layer. The depthwise filters remain on the native FP16 path. The local experiment under `build/hey-capri-grus.P1bPq2/` retains `export-stream.py`, `lower.py`, `grus-ops.py`, `stream-grus.yaml`, and `simulate.c`. Keep the exported graph, generated C header, and checkpoint local.

**Passed offline.** The compiler emitted 6,012 instruction bytes and 36,840 weight bytes, totaling 42,852 bytes. The comparable Rev 45 command and weight regions total 129,964 bytes. This build is 87,112 bytes smaller on that basis. The compiler reports 52,916 bytes when including its data allocation and 78,216 bytes when also including model input and output buffers. Those allocator totals use a broader basis than the stock commands-and-weights total. The pinned GRUS simulator completed all 160 streaming calls and replayed the six outputs as FP16 state for the next call. The maximum score difference from the original float SavedModel was `9.03e-5` on the synthetic feature set. The samples contained no wake phrases. Real wake accuracy, false accepts, physical runtime footprint, standby draw, and codec firmware integration remain open. [Offline compile receipt](evidence/gx8002-hey-capri-grus.json) · [NationalChip toolchain](https://github.com/NationalChip/gxDNN#npu-toolchain-and-api)

### Replay held-out Hey Capri v2 recordings on the compiled GRUS model

Use the compiled streaming model from the [native compile](#compile-the-existing-hey-capri-v2-checkpoint-for-grus) and the original Wakesmith `20261201-213058` `hey_capri_v2.tflite`. Use the two positive and four negative room clips listed in the private December 1 review's `HELDOUT.txt` files, plus all ten clips in the private comparison fixture directory. The fixture contains three positive and seven negative clips. Keep recordings and per-clip files local.

Run the local helper `build/hey-capri-grus.P1bPq2/replay-recordings.py` with the Wakesmith data root, native simulator executable, and a fresh local results path. It resamples to 16 kHz mono, adds 1 second of leading silence and 0.5 seconds of trailing silence, and computes one shared TFLM feature stream at 10 ms steps. It resets both models for each clip, feeds three feature frames per call, and scores the same five-output moving average at cutoffs 0.88 and 0.90.

**Passed offline.** Both models detected all five positives and triggered on none of the 11 negatives at both cutoffs. Both crossed 0.88 on the same 30 ms inference step for every positive. At 0.90 the native model crossed one step earlier on one clip and matched the other four. The highest negative peak was 0.648 for the original and 0.635 for GRUS. The original model reproduced all 14 peak scores from the December 1 comparison at recorded precision, then both models passed two additional fixture negatives. The sample is too small for a false-wakes-per-hour estimate and the replay does not test the glasses' live audio frontend or standby behavior. [Replay receipt](evidence/gx8002-hey-capri-recordings-replay.json)

### Run pretrained Okay Nabu on the standalone RAM pair

Use the Apache-2.0 pretrained v2 Okay Nabu model, the pinned TensorFlow Lite Micro runtime and the TensorFlow audio frontend. `build-wake-runtime.sh` checks the source revisions and model hash. The right temple feeds 16 kHz mono PCM from the existing GX8002 path into the local detector only during the acknowledged display-suspend interval. A match sends the existing Even AI SID 7 wake event. The codec stays open briefly while Faceclaw resumes and starts ordinary LC3 audio capture. The standalone test only arms the new phrase.

```bash
bash firmware/standalone/hardware/stereo/build-wake-runtime.sh "$runtime" "$tflm" "$tf_frontend" "$models"
python3 firmware/standalone/hardware/stereo/build.py \
  --output "$trial" --zlib-source "$zlib" --cordio-archive "$cordio" \
  --pair-index "$pair_index" --audio-mtu-check --run-ticks 12000 --awake-touch \
  --no-forced-disconnect --panel-crystal-delays --no-head-up --no-ambient-live \
  --touch-wait-rx --touch-wait-cmdact --audio-live "$lc3" --audio-newlib "$newlib" \
  --wake-word-runtime "$runtime"
```

Use regular Q25 Lab Mode with wake-word action set to Voice Input and display suspension enabled. Keep the local transcription endpoint and disable auto-submit for the trial. After the first bilateral Home frame, put the glasses to sleep with a right double-tap. Require the shutdown acknowledgment, wait for codec startup and model warm-up, then say “Okay Nabu” once with the pads and phone untouched. Require the right-temple wake event before the mic-enable command, a fresh frame on each lens, and wearer confirmation of Listening. Reseat for RAM readback.

**Pair 039 passed spoken wake and voice-input start.** The wearer said “Okay Nabu,” saw both lenses wake and reported Listening in the phone preview, followed by a delayed update on the lenses. One SID 7 notification arrived from the right temple. The first right and left frame acknowledgments arrived 426 and 549 ms after it. Faceclaw received the mic enable acknowledgment at 1,458 ms without reconnecting. Right-temple readback counted 1,104 feature slices, 368 inferences and one detection without a model error. On the host, both synthesized pronunciation variants triggered and the unrelated phrase did not.

After voice input started, Faceclaw reported 33 decoded groups and 39 missing groups. A display-frame ACK timeout then caused an app reconnect. The capture therefore qualifies the acoustic trigger and voice entry, with stable recording and presentation during spoken wake still open. Compare the spoken-wake route against the signed-off manual voice path and capture the left interval and display writes around mic enable before choosing a fix. Both temples returned to Rev 45 after readback. The Q25 profile and logging setting were restored and the temporary audio route was removed. No firmware was flashed. The right image took 243,564 bytes of the 258,048-byte ITCM load window. The default standalone application images rebuilt byte for byte. [Pair 039 receipt](evidence/hardware-linux-okay-nabu-wake-039.json)

## 22.28. Wake both lenses locally from panel power-off

Repeat the offline, worn procedure in 22.27 with firmware `377f47281d41c65cea13251d25d548a7eab48067`. Use a fresh output directory, `--pair-index 85`, and add `--touch-local-panel-off` to the 22.27 build flags. The temple MCUs stay awake. The build checks the JBD4010 buck and load-switch status at startup and before each wake. It runs the existing full panel startup, including the 480-row black commit before the offset sweep, and checks both rail statuses after the rectangle is committed. When the pattern expires, the build uses the normal panel stop path and checks the rails again after a 30 ms settle.

Confirm both lenses are initially dark with Q25 Bluetooth off. Give one left double-tap and check for a clean rectangle on both lenses. Wait for both to go dark, then repeat with one right double-tap. Reseat both temples and read back the PMIC, local wake, and UART0 reports. Confirm five rail-off checks and two rail-on checks on each temple, and zero BLE connections throughout. Restore installed firmware and the prior Bluetooth setting.

**Trial 085 passed on both temples.** Each double-tap showed a clean rectangle on both lenses, and both went dark again. Each temple recorded two rectangle commits, one local double-tap, and one accepted UART0 wake request. Each passed five rail-off checks at the expected points and two rail-on checks. The final sampled PMIC words were `0x4012` off and `0x4416` on for both temples. Both recorded zero BLE connections, bonds, and disconnects. UART0 also counted receive errors and sync rejects outside the accepted frames, with zero CRC rejects. Four existing GPIO fixture cases passed.

Both temples returned to installed firmware and Q25 Bluetooth was restored. No firmware was flashed. This validates panel power cycling and offline local wake with the temple MCUs awake. MCU deep-sleep wake remains open. [Trial 085 receipt](evidence/hardware-linux-local-panel-off-wake-085.json)

## 22.29. Isolate offline GPIO27 wake from Apollo510 core deep sleep

Start from the panel-off procedure in 22.28. Add `--touch-local-deep-sleep`. The right temple attempts sleep first with the left awake to receive its UART wake request. After the right double-tap, wait for both lenses to show the rectangle and return to darkness. The left then attempts sleep with the right awake. Cue the left double-tap only after both lenses are dark. Reseat for RAM readback and restore installed firmware and Q25 Bluetooth.

Count a deep-sleep gesture only if the touched temple returned with the Apollo510 `COREDEEPSLEEP` latch set, GPIO27 pending, and no simultaneous timer compare. The same temple must then decode the double-tap and both lenses must show a clean rectangle. The watchdog service compares against the resident crystal and is recorded separately from GPIO wake. This procedure isolates each temple's local wake and leaves simultaneous sleep of both temples and current draw for separate tests. [Apollo510 power registers](https://github.com/AmbiqMicro/ambiqhal_ambiq/blob/b0a4d121f15129441061a07a5706e6f1b2dcd108/docs/apollo510/pages/pwrctrl_regs.html#syspwrstatus)

Trial 086 used `d692f15e292c79086ba29a0339c2e0275c5deb5d` and `--pair-index 86`. The wearer saw a clean rectangle on both lenses after each cue and both returned to darkness. Each temple recorded one local double-tap, one UART0 peer wake, two rectangle commits and zero BLE connections. The sleep guard rejected entry on both sides before any WFI attempt. This repeated the panel-off wake result with the MCUs awake. Both temples returned to installed firmware, Q25 Bluetooth was restored, and no firmware was flashed.

Trial 087 used `6fb952694b1fa8b8c191e7dbeb61b89f96367269` and `--pair-index 87`. Run the right image with both temples seated, wait at least nine seconds after boot verification, and read back without touching the pads. The right guard recorded device power `0x08001fe0`, timer configuration `0x103`, and timer IRQ enable `0x1`. The OTP domain was on and compare A was enabled. No WFI attempt was made. The right returned to installed firmware and Q25 Bluetooth was restored.

**Trial 088 passed local wake from core deep sleep on each temple in turn.** Build `4c65775bb36d25401e4f156b3f8214ff607e8978` with `--pair-index 88`, the flags from 22.28, and `--touch-local-deep-sleep`. The probe temporarily gates an idle OTP controller while crypto is off, re-arms compare A on the existing crystal, retains TCM and SRAM, and restores OTP power after every return. Replay the two right-then-left visual cues above.

The right recorded 41 core-deep returns, of which 39 were timer returns and two were GPIO27 returns. The left recorded five core-deep returns, of which four were timer returns and one was a GPIO27 return. Each temple decoded its one local double-tap inside the GPIO27 wake window, accepted one peer wake over UART0, and committed two matching rectangles. The wearer saw both rectangles clean after each gesture and confirmed both went dark again. Both report zero BLE links and zero system-deep returns. Installed firmware and Q25 Bluetooth were restored. No firmware was flashed. [Trials 086–088 receipt](evidence/hardware-linux-local-core-sleep-086-088.json)

## 22.30. Wake a sleeping peer over UART0

Repeat 22.29 with firmware `b4b208d9a94d11c713b8bd3350b33b3a43aa43fb`, `--pair-index 89`, and `--touch-local-peer-sleep`. Both temples may enter core deep sleep before each gesture. Each temporarily switches its UART0 RX pad to a falling-edge GPIO2 input alongside its GPIO27 touch interrupt. The sender retries a CRC-checked wake request until the peer has restored the UART mux and acknowledged the request ID. The crystal timer remains armed for watchdog service and makes timer wakes distinguishable from GPIO wakes.

Keep Q25 Bluetooth off. Start with both lenses dark and let the glasses settle. Double-tap right, confirm the rectangle on both lenses, and wait for both to go dark. Repeat on the left, then reseat. For each direction require a GPIO27 core-deep wake followed by double-tap decode on the initiator, and a non-timer GPIO2 core-deep wake followed by the matching UART0 request and acknowledgment on the peer. Confirm zero BLE connections, no relay timeout, and successful RAM readback and restoration on both sides. [Apollo510 GPIO interrupt and pad documentation](https://contentportal.ambiq.com/documents/20123/2877485/Apollo510-SoC-Datasheet.pdf)

**Trial 089 passed in both directions with both temples armed for core deep sleep.** Each tapped temple recorded one double-tap after its GPIO27 core-deep wake. Its peer accepted one request after a GPIO2 core-deep wake and sent a matching acknowledgment. Each sender needed one request and recorded zero timeouts. Both lenses showed clean rectangles and returned to dark after each cue. Both temples recorded zero BLE connections and zero system-deep returns.

The left logged six GPIO2 core-deep returns, including one associated with a valid request. The right logged one GPIO2 return, associated with its one valid request, and had one final sleep entry without a recorded return when the RAM snapshot was taken. Neither side recorded a CRC reject. GPIO2 wake reliability over longer intervals and system deep sleep remain open. Both temples returned to installed firmware and Q25 Bluetooth was restored. No firmware was flashed. [Trial 089 receipt](evidence/hardware-linux-local-peer-sleep-089.json)

## 22.31. Check offline peer wakes during worn idle

Repeat 22.30 with firmware `09b0aa7b9b3635e7e6cb028e24bd80406dc5c72f` and `--pair-index 90`. Keep the Q25 disconnected. With the glasses worn, double-tap the right temple and confirm the stereo rectangle and return to darkness. Leave both pads untouched for at least 60 seconds after that confirmation. Check that neither display lights on its own. Then double-tap left, right, and left in that order, waiting for both lenses to return to darkness between cues. Reseat and collect both retained crystal traces.

Use each temple's first verified rail-off marker and the next wake transaction to bracket the worn idle interval. Exclude the GPIO2 edge that immediately precedes and qualifies the terminating request. An unmatched edge is a core-deep GPIO2 return that has no accepted request in that wake window. Count edges in the idle interval separately from events before the first gesture and after the last rail-off marker. Timestamps are local to each temple. The traces do not align to a common hardware clock.

**Trial 090 passed all four wake cycles and the worn idle check.** The host held the hands-off cue for 66.8 seconds. The left and right crystals independently measured 85.4 seconds from the first rail-off marker to the next wake transaction, including the cue and response time. Neither trace recorded an unmatched GPIO2 deep wake during that interval. The wearer saw no unprompted display output. Each temple decoded two double-taps after GPIO27 core-deep wake, accepted two peer requests after GPIO2 core-deep wake and recorded two matching acknowledgments. All four stereo rectangles were clean. Neither temple reported a timeout, CRC reject, or BLE connection.

The five unmatched GPIO2 returns recurred on the left after the last verified rail-off marker. The first was at least 5.2 seconds after both case contacts had been confirmed, using the last gesture cue as the earliest possible gesture time. The right recorded zero unmatched GPIO2 returns. The timing places the left events in the docked teardown period. The electrical cause remains unverified. Both temples returned to installed firmware and Q25 Bluetooth was restored. No firmware was flashed. [Trial 090 receipt](evidence/hardware-linux-offline-worn-idle-090.json)

## 22.32. Compare docked peer wakes by readback order

Reuse the exact Trial 090 RAM images and verify both SHA-256 values against its manifest. Use fresh output directories for each run. Keep both temples seated, both pads untouched, and Q25 Bluetooth off throughout. RAM-boot right then left for each run. After the second boot, leave the USB case idle for 65 seconds. Read back and restore installed boot on the right, then do the same on the left.

For the control, RAM-boot both temples again in the same order. Add the elapsed right readback time from the first run to the 65-second idle period, so the left is sampled at roughly the same time after boot. Read back and restore the left first, then the right. Compare the GPIO2 core-deep returns and the UART0 trace totals. Confirm no peer requests, display commits, or BLE connections on either run. Restore Q25 Bluetooth after both runs.

**Trial 091 reproduced the stray wakes on the second-read temple in both orders.** With right-first readback, the right trace recorded zero GPIO2 wakes and the left recorded four. With left-first readback, the left recorded zero and the right recorded five. Left readback began 76.17 and 76.06 seconds after the idle start, respectively. Each burst spanned about 4.8 seconds. The second-read temple had UART receive errors in each run, but neither temple accepted a peer frame or committed a pattern. Neither reported any BLE connections.

The order reversal ties this reproduction to the case readback and normal-boot teardown sequence. The procedure combined case routing, RAM readback, and installed-boot release, so the exact electrical trigger remains unverified. Both temples returned to installed firmware and Q25 Bluetooth was restored. No flash was written. [Trial 091 receipt](evidence/hardware-linux-docked-readback-order-091.json)

## 22.33. Verify docked system deep sleep and RAM retention on a timer

Keep both temples seated. Build the isolated power probe from `692a32a` with `firmware/standalone/hardware/power/build.sh <new-build-dir> system-wake`. From the pinned recovery checkout, run `hardware/power/run.py <new-build-dir> right --probe system-wake --image-sha256 <build-hash>` using the absolute path to the runner. Repeat on the left. The case routes and installed firmware are restored after each readback.

The probe temporarily gates the idle OTP domain and allowed peripheral domains, keeps ITCM, DTCM and shared SRAM retention enabled, and waits for compare A on the resident 32,768 Hz crystal. It requires the timer IRQ, an elapsed interval consistent with 2,048 programmed ticks, the Apollo510 system-deep and core-deep latch bits, and survival of five memory words. The Cortex-M55 retention configuration follows the Ambiq HAL and preserves the loader's cache setting. [Ambiq power registers](https://github.com/AmbiqMicro/ambiqhal_ambiq/blob/b0a4d121f15129441061a07a5706e6f1b2dcd108/docs/apollo510/pages/pwrctrl_regs.html#syspwrstatus) · [Arm Cortex-M55 Technical Reference Manual](https://documentation-service.arm.com/static/63190fc5ce77a54a32db3ac2)

Trial 092 returned on the timer with all five memory checks intact on both temples. The status was `0x60000003` on all four wakes, which recorded core deep sleep. Trial 093 requested `0x22` in the core low-power register where the resident setting was zero. Both temples then recorded `0xe0000003` for both wakes, including the system-deep latch. All four timer returns took 2,051 crystal ticks (about 62.6 ms), returned through exception 48, and preserved the vector word, stack word and three shared SRAM words. Both restored the original device power status and booted installed firmware. No flash was written. The normal-sleep probe still built byte-for-byte identically. This qualifies isolated timer wake and retention. Integrated touch, UART, and panel recovery after system deep sleep remain open. [Trials 092–093 receipt](evidence/hardware-linux-stimer-system-deep-092-093.json)

## 22.34. Wake both lenses from system deep sleep without the phone

Repeat 22.30 with the existing build flags and add `--touch-local-system-sleep`. Use a fresh output directory. This opt-in path holds UART TX idle-high while the device domains are gated. On return it restores the device power enables, UART0, touch IOM5, PMIC IOM7, and controller IOM6 before it resumes normal polling. It retains the memory policy from 22.29 and uses the Cortex-M55 retention request qualified in 22.33.

Trial 094 used `62a3b6848bec5e6c537effa718e7bd1d6fb55631` and `--pair-index 94`. With both contacts seated, boot only the right RAM image, wait 14 seconds after boot verification, and read it back. The right recorded five complete system-deep timer returns and five peripheral restores with zero errors.

**Trial 095 passed in both directions.** Build `2ef41b10eac978524387b524587c0d86f5515fb7` with `--pair-index 95`. Turn off Q25 Bluetooth, RAM-boot right then left, and verify both lenses start dark while worn. Cue a right double-tap and wait for both lenses to show the pattern and go dark again. Repeat on the left, then reseat and read back both temples. Require a system-deep GPIO27 return before each local double-tap, a system-deep GPIO2 return qualifying each peer request, a matching ACK in each direction, and zero timeouts. The two lenses showed clean matching rectangles after both gestures and shut their rails off again.

Both temples logged 55 system-deep returns and 55 successful peripheral restores. Each sent two requests, accepted one peer request, and received one qualifying ACK. The right had one additional sleep entry without a return when sampled. The left logged five unpaired GPIO2 returns in the full capture. The wearer confirmed two clean stereo wakes. Both readbacks showed zero BLE links and transport errors. Installed firmware and Q25 Bluetooth were restored. No flash was written. Extended system-deep standby, current draw, and connected sleep policy remain open. [Trials 094–095 receipt](evidence/hardware-linux-system-deep-stereo-094-095.json)

## 22.35. Check the real Neural Band System menu in regular Lab Mode

Build the connected RAM pair from `ea233c303492dc96bddb2287c697af77a5af63e4` with the 22.26 physical panel and touch flags and a fresh pair index. Use regular Faceclaw's Lab Mode, enable the Neural Band, and keep the saved native Band enrollment. Back up the three Lab Mode preferences and verify the daily preferences before changing the test profile. Establish and verify stereo before prompting a middle-finger pinch and hold. Check that the resulting overlay says **System** or shows **Return to Home**, remains on release, and closes on a quick index double-tap. Check both lenses and correlate the visible states with the app's display acknowledgments. Restore installed firmware and the prior profile after reseat.

Trial 096 used the unchanged regular APK with a fresh RAM pair. Faceclaw acknowledged the startup frame on both links and the wearer saw Faceclaw Home. The Q25's Band connection went to disconnected status 135 (`0x87`) while Android logged that it could not add the Band's resolvable private address to its background connection path. Restarting the Bluetooth adapter restored stereo and reproduced the Band rejection. No gesture was cued. Both temples returned to installed firmware, and the original APK and profiles verified. [AOSP GATT status definition](https://android.googlesource.com/platform/packages/modules/Bluetooth/+/cdb1c6dca4/system/stack/include/gatt_api.h)

Trial 097 temporarily installed a signature- and version-matched Lab Mode diagnostic built from the prepared regular Faceclaw checkout at `52e77e21`. On Android's status 135, it switched from background reconnect to scanning and requested a direct connection to the remembered Band. The scan found the Band and both temple displays acknowledged Faceclaw Home. The Band page stayed in **Setting up**, and the app never reported an authenticated Band session. A presence-only check found no sealed enrollment entry in regular Faceclaw and one in the separate lab package. The diagnostic required an existing regular-app enrollment and preserved the separate package's entry. Opening and dismissing the menu remain unverified. The original APK, profiles, and installed temple firmware were restored. No flash was written. [Trials 096–097 receipt](evidence/hardware-linux-regular-lab-band-096-097.json)

**Trial 098 passed the physical System menu and dismissal on both displays.** Before this run, the wearer reported that a full Band reset restored its connection. Regular Faceclaw used the unchanged APK and authenticated with the now-present enrollment in Lab Mode. The wearer confirmed Home on both lenses, held and released a middle-finger pinch, saw the System menu stay open on both, and returned to Home on both with an index double-tap. Faceclaw's timing trace routed the hold and release through the shell, and the native log tagged dismissal as a device index double-tap. Both temples acknowledged menu frames 2 and 3 and Home frame 4. The first menu frame took 11.6 seconds to acknowledge on the right and 18.0 seconds on the left from scheduling. Home frame 4 took 0.8 and 1.1 seconds respectively.

The wearer also reported that the index hold and all directional gestures worked. The timing export shows a standalone acknowledgment for the index hold, acknowledgments for left and right swipes, and an up swipe that reached the launcher with no surface change. The additional gestures were observed during the run without a separate scripted verification for each direction. Both temples returned to installed firmware, the prior Lab Mode and daily profiles verified, and no flash was written. [Trial 098 receipt](evidence/hardware-linux-regular-lab-band-menu-098.json)

## 22.36. Reproduce the first System menu delay and locate the Bluetooth bottleneck

Repeat 22.35 with regular Faceclaw APK `9a86eb319d9d323a92f048ebcd70fb9d0682cd950d611e369a21207b0566041a` and the connected RAM configuration from trial 098. Trial 099 used firmware source `1e9f8e3bbf8a7cf5a746b979064c6a4a7fbe2fcf`, pair index 99, and the existing sequential Q25 pairing runner. Build with `--live-log --run-ticks 1200 --panel-crystal-delays --no-forced-disconnect --awake-touch --touch-wait-rx --touch-iom-trace --touch-wait-cmdact --peer-uart-trace`. Keep the enrolled Band and the Lab Mode profile. After the wearer sees Home on both lenses, cue a two-second middle pinch and release, wait for stereo acknowledgment, then dismiss with an index double-tap. Repeat from Home without restarting the app or changing the screen in between. Record the wearer's view, Android's frame timing export, and `FaceclawComm` and `FaceclawBle` logcat output. Time each eye from scheduling to first write, last write completion, and presentation ACK. Count the write values and bytes from `writeFrames` for each lens. These counters measure Android-side writes. The radio completion times require HCI observation.

The wearer saw the first menu on the right, then the left. The second open looked much faster, and both dismissals restored Home. The first shell render painted and encoded its scene in 56 ms. Its scheduled frame took 11.678 s right and 17.664 s left. The app started right writes 6 ms after scheduling and waited 11.563 s to start the left. It submitted 380 GATT write values per eye for that frame. A follow-up and the second open had the same per-eye pixel checksums and used 34 right and 33 left writes each. The second open reached its right and left presentation ACKs in 0.999 s and 1.645 s from scheduling. The two dismissals took 1.124 s and 1.083 s to reach the last ACK. Trial 098 showed the same high write count and slow first open. Its unrelated index-hold frame used 410 right and 411 left writes and took 19.392 s to reach the last ACK. Both RAM readbacks reported seven presentation ACKs and zero transport errors. Installed firmware and the prior Lab Mode and daily profiles were restored without flashing. [Trial 099 receipt](evidence/hardware-linux-regular-lab-band-menu-099.json)

In the app source at `52e77e21c0ea7ba15100af6c79bcef182924aaea`, `GlassesSessionSend.writeMessage` feeds the standalone encoder an ATT MTU of 23 for Netsim, including when sending to physical temples. The physical firmware offers 64 and the Q25 exchanged 64 in [trial 021](#2142-trace-the-left-draw-band-and-cold-present-on-the-physical-q25). The encoder carries 9 bytes of a Faceclaw record per write at 23 and can carry 50 at 64. Each eye has its own persistent compression stream, so identical images can cost much less after the first send. The send queue stages the right eye before the left. A focused follow-up can use the negotiated MTU on the physical lab path, keep the 23-byte emulator path, and repeat the first-open and second-open measurements with the same firmware and verify both lens checksums. Capture the observed MTU and any transport errors in that comparison. The improvement from changing the cap remains unmeasured.

## 22.37. Compare negotiated ATT MTU against the fixed cap on the Q25

Build the connected RAM pair with the flags from 22.36. Trial 101 used firmware source `4a57ddd3e6d9dfcef34d70a3ec79bf8e385aa82b`, whose changes since trial 099 contain only notes and evidence, and fresh pair index 101. Apply the [Q25-only ATT MTU comparison patch](firmware/standalone/hardware/android/q25-lab-negotiated-mtu.patch) to prepared phone source `52e77e21c0ea7ba15100af6c79bcef182924aaea`. Rebuild the shared Kotlin AAR and prepared Android build with JDK 21 and `FACECLAW_ANDROID_BUILD_REVISION=4`. The patch uses the negotiated ATT MTU for each Q25 link in standalone Lab Mode. Other hosts still use the 23-byte lab cap, and normal display mode continues to use its existing negotiated MTU.

Verify the test package ID, version code 9018, and signing certificate against installed regular Faceclaw. Use an in-place APK update, back up the previous APK and profiles, and keep the stored Band enrollment. Use the same test as 22.36, including two System menu opens from Home with an index double-tap dismissal after each. Confirm the actual write MTU on each link from the app, collect the frame timings and device render acknowledgments, and match the per-eye content checksums to the fixed-cap control. Restore the original APK, settings, and installed firmware after reseat.

The initial trial 100 probe matched the underscored ADB device label instead of the Android model string. Both Android GATT callbacks reported MTU 64, but the probe used the fixed cap, confirmed by its 20-byte GATT values. The run stayed docked and was restored without cueing a gesture. Trial 101 matched the Android model string `Zinwa Q25` and logged both the negotiated and selected size from the standalone display path. Both eyes used 64. The rebuilt candidate and the original APK had identical manifest and application bundle entries.

Trial 101 reproduced both visible menu opens and dismissals. The wearer saw the right lens lead on the first open and reported both opens much quicker. The per-eye pixel checksums matched trial 099 for all seven frames. Timings below measure scheduling to the last presentation ACK.

| Frame | Fixed ATT 23 | Negotiated ATT 64 | GATT writes at 23 and 64 |
| --- | ---: | ---: | ---: |
| Startup Home | 8.712 s | 1.849 s | 372 to 76 |
| First System menu | 17.664 s | 3.022 s | 760 to 146 |
| First dismissal | 1.124 s | 0.540 s | 54 to 22 |
| System menu reopen | 1.645 s | 0.500 s | 67 to 22 |
| Second dismissal | 1.083 s | 0.421 s | 54 to 22 |

The first menu took 2.220 s on the right and 3.022 s on the left with 64-byte ATT. The gap between the lens ACKs fell from 5.986 s to 0.802 s. The shell's render-to-stereo-ACK time fell from 18.289 s to 3.588 s. The standalone send queue still begins with the right eye. An emulator rerun and validation on other phones remain open. The readbacks showed seven presentations and zero transport errors on each temple. The prior Q25 APK and profiles and the installed temple firmware were restored without flashing. [Trial 101 receipt](evidence/hardware-linux-regular-lab-band-menu-101.json)

## 22.38. Verify the regular Lab Mode MTU policy on Android Emulator

Regular Faceclaw commit `ccf49231dedb2461bb2bad8db7839e89fc733916` uses the negotiated ATT MTU per physical Android link. The Android Emulator's `ranchu` and `goldfish` hardware types still use the 23-byte standalone write cap. This policy is specific to the standalone Lab Mode display sender. Build the shared Kotlin Android AAR and regular Faceclaw debug APK using the [Android lab setup](TOOLCHAIN.md#android-input-lab). Start the read-only Android API 37 emulator with the Netsim port from [section 7](#7-real-android-app-prelude-and-reconnect-against-both-virtual-temples), then run:

```bash
python3 firmware/standalone/android-session.py --device emulator-5580 --hci-port 18893 \
  --apk "$apk" --zlib-source "$zlib" --regular-lab-mtu-check \
  --output "$(mktemp -d)/regular-lab-mtu"
```

The check enables regular Lab Mode with the two virtual temple addresses, verifies initial stereo output, forces both links down, and verifies stereo again after reconnect. Verify both advertised MTUs and write limits against the app's logs and the HCI packets in each session. Require pixel checksums from each Renode lens to match the Android app. The runner verifies the previous preference files after restoring them.

The Android API 37 `ranchu` emulator negotiated MTU 64 with both virtual temples in both sessions. The sender used 23 throughout. The HCI capture verified a maximum GATT value of 20 bytes on each link in each session, with no fragmented standalone writes. Both lenses acknowledged each frame, and all four captured lens images matched their expected checksums before and after reconnect. The disposable preferences verified after restore. The integrated APK did not run on the Q25 or physical glasses during this checkpoint. [Emulator receipt](evidence/android-regular-lab-mtu.json)

## 22.39. Repeat the System menu comparison on the Q25 with integrated Lab Mode

Use the regular Faceclaw APK built from `ccf49231dedb2461bb2bad8db7839e89fc733916` and verified on the emulator in 22.38. Sign a local copy with the installed Q25 app's signing identity and verify the package, version code, and certificate before the in-place update. Preserve the enrolled Band and back up the installed APK and both profiles. Build a fresh connected RAM pair with the flags in 22.36. Trial 102 used firmware source `5072a2b4591052b1997104f4c13f8eec405d9bf2` and pair index 102. The connected RAM source is unchanged from trial 101. Restore the installed firmware, APK, and prior profiles after reseat.

Repeat the trial 101 sequence. Verify Home and the 64-byte write setting on both links, then open the System menu twice with a middle-finger pinch hold and dismiss each with an index double-tap. Compare the first open and reopen by each eye's scheduling-to-presentation-ACK time, GATT write count, and frame content checksums.

Trial 102 confirmed that both Q25 links negotiated and used ATT MTU 64. The signed package retained the emulator-tested APK payload, and the Band authenticated with the stored enrollment. The wearer saw the menu on both lenses, right then left on both opens, and confirmed Home after each dismissal. The reopen was visibly faster. All seven frames matched trial 101's per-lens pixel checksums. The two menu opens used the same number of logged GATT writes as trial 101.

| Frame | Trial 101 final ACK | Trial 102 final ACK | Writes in both trials |
| --- | ---: | ---: | ---: |
| First System menu | 3.022 s | 3.031 s | 146 |
| System menu reopen | 0.500 s | 0.504 s | 22 |

The first open reached the right ACK at 2.219 s and the left at 3.031 s, a 0.812 s right-first gap. The reopen reached the right at 0.298 s and the left at 0.504 s. The app's shell-render-to-stereo-ACK times were 3.573 s and 0.850 s. Each temple reported seven presentations and zero transport errors. Both temples returned to installed firmware, and the original Q25 APK and profiles were restored. No flash was written. [Trial 102 receipt](evidence/hardware-linux-regular-lab-band-menu-102.json)

## 22.40. Compare stereo staging using the Faceclaw phone mirror

Apply the existing [stereo staging overlay](firmware/standalone/hardware/android/q25-stage-stereo-before-present.patch) to regular Faceclaw source `ccf49231dedb2461bb2bad8db7839e89fc733916` and rebuild the shared Android AAR and temporary debug APK with Android build revision 4. This puts all draw bands into the queue before either PRESENT. Keep the integrated per-link ATT policy. Run the regular Lab Mode emulator command from 22.38 with the candidate APK. Compare Android's raw PRESENT ACK and ordered frame callback separately from the virtual panel capture timestamps in the HCI trace.

For a docked Q25 comparison, use the RAM options in 22.36 and fresh pair indices 103 for the staged APK and 104 for the unmodified integrated APK. Verify the installed package and matching signature, back up and restore the original APK and profiles, and use each build's fresh Home as the starting state. With Faceclaw Lab visible on the phone and Touch mirror enabled, hold the phone mirror to open the System menu, then double-tap it to dismiss. Repeat once. On this Q25 the Android UI hierarchy identified a clickable mirror at `[0,109][720,649]`; a 1,750 ms stationary swipe and two quick taps at `(360,360)` exercised the normal app input handlers. Verify the expected menu and Home checksums after each action. Measure the interval between the two PRESENT sends, the interval between raw PRESENT ACKs, and the time to the last ordered frame callback. Both temples stay seated throughout.

In Android Emulator, both variants used ATT 23 and reproduced the app's expected frame checksums before and after reconnect. Staging reduced the virtual panel capture gap from 2.84 to 0.90 seconds on the first connection and from 2.54 to 0.79 seconds after reconnect. The corresponding ordered app callbacks were 10 ms and 2 ms apart with staging. Those callbacks can drain behind older outstanding records, so they cannot substitute for the virtual panel timestamps.

On the Q25, both variants used ATT 64. The staged trial 103 completed both menu cycles. Its first-menu PRESENT sends were 8 ms apart and its raw PRESENT ACKs were 165 ms apart. Trial 104 completed its first open with identical per-eye checksums. The control sent PRESENT 1,600 ms apart and the raw ACKs arrived 1,082 ms apart. The last frame callback was 3.015 s for staged and 3.273 s for control. Trial 104’s trace then recorded a synthetic swipe-left from an unconfirmed source, and the menu closed. The wearer reported the Band may have supplied that swipe. Its subsequent double-tap blanked Home, so the warm sequence from that run is outside the comparison.

Trial 105 repeated the control with an 800 ms mirror hold after the wearer removed the Band. It completed both opens and dismissals. All seven per-eye pixel checksums matched trial 103. These are phone and device acknowledgments from seated hardware, with no physical optical timing capture.

| Docked Q25 measure | Integrated control 105 | Staged candidate 103 |
| --- | ---: | ---: |
| First menu PRESENT send gap | 1,431 ms | 8 ms |
| First menu raw PRESENT ACK gap | 1,068 ms | 165 ms |
| First menu time to last frame callback | 3,270 ms | 3,015 ms |
| Reopen PRESENT send gap | 218 ms | 3 ms |
| Reopen raw PRESENT ACK gap | 185 ms | 15 ms |
| Reopen time to last frame callback | 561 ms | 484 ms |

Staging delayed the first right raw ACK from 2.202 s to 2.850 s while advancing the first left raw ACK from 3.270 s to 3.015 s. The control retry and staged candidate closed with seven presentations per temple and zero transport errors. Both temporary APKs and all RAM trials were restored, with no flash writes. The queue change remains an overlay for wear testing. [Trials 103–105 receipt](evidence/hardware-linux-docked-phone-mirror-stereo-staging-103-105.json)

## 22.41. Measure menu compression and qualify ambient-light sampling

### Bluetooth compression

Replay the saved stereo frames from the [Band press emulator test](#2127-identify-the-unresolved-replay-message-and-exercise-press-before-hold) with the host estimator. It reads the captured 4-bit output planes, models the phone's 32-row compact RLE bands and persistent zlib stream per lens, and counts ATT-64 writes including the five-byte Faceclaw record header. The estimator round-trips every compressed record and verifies that modeled partial draws reconstruct the same frame. It excludes return ACKs and controller overhead.

```bash
python3 firmware/standalone/compression-replay.py "$band_press_run"
```

For the first System menu, default DEFLATE used an estimated 129 stereo writes. Level 1 needed 158 and level 9 needed 128. The changed-region model needed 130. Dismissal used 20 writes with default full bands and 28 with changed-region bands. These are estimates for one archived workload, not live link results. Keep the existing DEFLATE level. Faceclaw's cross-message compression already captures repeated frame content. A better next candidate is retaining the existing scene and sending the menu overlay as drawing commands rather than resending its flattened pixels. This requires qualifying the subset of retained commands needed by the real menu. The flat standalone decoder currently requires contiguous full-width bands. [Faceclaw patch transport](https://github.com/jimrandomh/g2flash/blob/main/patches/message_transport.h) · [Compression receipt](evidence/compression-replay-system-menu.json)

### Brightness sensor

The RAM diagnostic uses the [OpenCFW ALS bus mapping](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/main/g2/docs/reference/findings-hardware-drivers.md) and the [TI register definitions](https://www.ti.com/lit/ds/symlink/opt3007.pdf). It powers the shared sensor rail on GPIO134, uses open-drain GPIO25 and GPIO26 on I2C address 0x45, and checks manufacturer and device IDs before writing the sensor config. It waits for a fresh conversion-ready flag before each read and restores and verifies the original writable config at the end.

Build with `bash firmware/standalone/hardware/power/build.sh "$probe" ambient`. Use the pinned recovery checkout and environment from [the physical guide](firmware/standalone/hardware/README.md#run-on-the-qualified-development-pair). Run `python3 "$firmware/standalone/hardware/power/run.py" "$probe" right --probe ambient --image-sha256 "$image_sha256"` through the pinned loader with both temples seated.

The right temple reported identity `0x54493001`. The probe confirmed continuous 100 ms mode as `0xc610`, captured eight conversion-ready samples of 0 to 0.08 lux in the open case, and restored `0xc810`. The case route returned to normal boot without a flash write. The light level was not varied under bench control, so the run establishes register and conversion access only. The standalone JBD startup sends drive-current field `0x46 = 0`. [The OpenCFW JBD driver](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/main/g2/src/apollo-main/drivers/display/uled-panels/jbd4010/jbd4010_panel.c) identifies that field as six-bit drive current. Faceclaw's existing [passive ALS contract](https://github.com/jimrandomh/g2flash/blob/main/patches/als_sensor.c) is a reference for reporting measured light to the phone and applying a common brightness policy to both eyes. In-use brightness and the perceptual change from the panel register remain unverified. [Ambient-light receipt](evidence/hardware-linux-docked-ambient-light.json)

## 22.42. Replay clipped menu commands and measure a monitor light stimulus

### Menu commands

Run `python3 firmware/standalone/menu-draw-replay.py "$band_press_run"` on the same capture as 22.41. The host replay compiles the actual standalone C scene renderer. It starts from the captured Home pixels, joins same-color changed spans into clipped fills, then replays open, dismiss, and reopen for each lens. It checks every output pixel after each transition. The replay estimates writes using persistent zlib, the five-byte record header, and the ATT-64 fragment capacity. It exercises the C DRAW parser and framebuffer writes on the host. It does not run the phone UI or the hardware transport.

| Captured menu action | Full bands | Clipped fills |
| --- | ---: | ---: |
| First open | 129 writes | 388 writes |
| Dismiss | 20 writes | 186 writes |
| Reopen | 20 writes | 380 writes |

The clipped fills reproduced both eye frames exactly. They are an expensive encoding of the flattened menu, which includes the dimmed Home backdrop and the text. A separate first-open model applied the menu's quarter-brightness factor to the existing Home frame, then encoded the remaining pixels as partial RLE bands. It reconstructed the captured menu in an estimated 113 writes, down from 129. The dimming operation and partial-band support still need firmware work. This model does not claim a new protocol or hardware performance. [Menu replay receipt](evidence/menu-draw-replay-system-menu.json)

### Monitor stimulus

Hold a fullscreen black or white window on the secondary monitor and leave the glasses fixed with the right pogo contacts seated. Wait for each plateau to settle before starting the short right-temple probe from 22.41. For each additional boot, give the image a fresh tag with `build.sh "$probe" ambient "$tag"` and pass the same decimal tag to `run.py --probe ambient --ambient-tag "$tag"`. The tag identifies the fresh RAM report and preserves the existing guard against stale results.

The first long sweep returned an invalid report after the RAM boot and was excluded. The short comparison used the verified eight-sample diagnostic with a different completion tag for each plateau. The monitor colors were stimuli at the display's existing settings. They do not specify a calibrated ambient light level.

The successful black–white–black run collected eight conversion-ready samples per plateau. Both black plateaus read 0 lux throughout. The white plateau read 0.16–0.24 lux. The probe restored the sensor config after every plateau and released installed firmware. The secondary stimulus window closed and no firmware was flashed. This verifies response to changing light at the seated sensor. It leaves the two-lens brightness output and behavior in brighter environments unverified. [Monitor response receipt](evidence/hardware-linux-monitor-ambient-response.json)

## 22.43. Drive both panels from the right ambient-light sensor

Use the [qualified recovery pair and bench environment](firmware/standalone/hardware/README.md#run-on-the-qualified-development-pair). Leave both temples seated in the open USB case and point the right temple's sensor at the secondary monitor. This optical setup previously gave about 0 lux on black and 0.16–0.24 lux on white.

```bash
bench=firmware/standalone/hardware/stereo
python3 "$bench/build.py" --output build/ambient-display/trial-109 \
  --zlib-source build/dock-compare/deps/zlib \
  --cordio-archive build/dock-compare/deps/cordio.tar.gz \
  --pair-index 109 --panel-crystal-delays --ambient-display
```

Run `hardware.py` from the pinned recovery checkout with its `tools` directory, the bench directory, and the pinned WebFlasher's `scripts` directory on `PYTHONPATH`. Set the second monitor to fullscreen black. Write `boot` to the trial's `phase` file and run `hardware.py` with the absolute path to the trial's `right` directory, then its `left` directory. Require the RAM image checksum, acknowledged boot selection, and restored case route for each before advancing the monitor. Three seconds after the left boot is verified, use white for five seconds, black for eight, white for five, then black until readback. Wait at least 62 seconds from left boot verification so both one-minute sessions can finish and the right can restore the sensor configuration. Write `readback` to the phase file and run `hardware.py` on right then left. Verify both return to installed boot. Close the stimulus window.

The right temple samples conversion-ready ALS results every 250 ms. It selects the brighter gain at 0.12 lux or above and selects the lower gain at 0.04 lux or below. It relays the level over UART0. Both panels use the same green rectangle and select a gain of 272 or 1024 on the existing 1024-point pixel scale. The panel drive-current field stays at its startup setting. The thresholds fit this monitor setup. General-purpose brightness tuning and Faceclaw app integration are separate checks.

Require five successful commits per panel in the order low, high, low, high, low, with the same payload signature for each level on both temples. Confirm the 480-row startup black, right-only sensor sampling, clean sensor configuration restoration, and no persistent flash. The timing variant records the right crystal ticks from relay start until its own commit is complete and the left's post-commit acknowledgment has arrived. This interval bounds both commits on one clock and includes panel transfer and UART processing.

**Trials 108 and 109 passed the docked panel-commit check.** The right sensor read 0–0.16 lux and supplied 239 fresh samples in each run. Both panels committed the same five gain levels with matching signatures for each level. In trial 109, each of the four changes was confirmed committed on both panels within about 53 ms of the right temple starting the relay (1,714 ticks at 32,768 Hz). The comparison measures panel command completion. The perceived brightness and visible inter-eye timing remain unverified because there was no optical capture aimed through both lenses. Both runs restored the sensor's writable configuration and released both temples to installed firmware. No persistent flash was written. Both default stereo images and the original right-only sensor probe rebuilt byte for byte against the baseline. [Trials 108–109 receipt](evidence/hardware-linux-docked-auto-brightness-108-109.json)

## 22.44. Schedule simultaneous brightness commits over UART0

Repeat the [docked monitor comparison](#2243-drive-both-panels-from-the-right-ambient-light-sensor) with the same geometry, black–white–black–white–black sequence, and timed readback. Use a fresh pair index, and add `--ambient-sync` to the build. For trial 110 the build command was:

```bash
bench=firmware/standalone/hardware/stereo
python3 "$bench/build.py" --output build/ambient-display/trial-110 \
  --zlib-source build/dock-compare/deps/zlib \
  --cordio-archive build/dock-compare/deps/cordio.tar.gz \
  --pair-index 110 --panel-crystal-delays --ambient-display --ambient-sync
```

Both temples write all 480 rows before exchanging clock timestamps. The right temple waits for left readiness, exchanges equal-size timestamp records over UART0, and schedules the panel's `0x97` command about 31 ms ahead. The left acknowledges its deadline in its own clock units. Each temple records when it issues and completes the command. The right uses the midpoint of the clock-offset interval for the schedule. Readback reports the signed left-minus-right issue and completion estimates and the interval allowed by the measured offset. The receipt includes two extra crystal ticks per side of the interval for timing granularity. It uses a fresh offset for each brightness change. It does not exercise UART loss, reset during commit, or panel scan-out timing.

Require both panels to commit five matching gains, including the initial low gain. Require four numbered acknowledgments and scheduled commit records on both temples, with an estimated completion gap within 2 ms over the measured offset intervals. Verify startup black, right-only sensor sampling, successful cleanup and installed boot on both temples, and zero persistent writes.

**Trial 110 passed.** The right sensor returned 240 fresh samples between 0 and 0.16 lux. Each panel committed the initial low gain and all four scheduled changes with matching payload signatures. Both temples issued and completed every panel commit on their scheduled crystal tick. The midpoint estimate was zero skew for all four changes. The widest estimated interval for left-minus-right completion was −1.221 to +1.191 ms, rounded outward. The previous trial's 53 ms was a relay-to-confirmation interval, so it did not measure inter-panel skew. This trial measures command timing on the two panels. Visible scan-out and perceived brightness still need optical measurement. Both temples returned to installed firmware, the sensor's writable configuration was restored, and no persistent flash was written. The default pair rebuilt byte for byte against the pre-change build. [Trial 110 receipt](evidence/hardware-linux-docked-timed-brightness-110.json)

## 22.45. Run synchronized auto-brightness on a live Faceclaw frame

Use the regular Q25 Lab Mode build and sequential pairing procedure from [22.39](#2239-repeat-the-system-menu-comparison-on-the-q25-with-integrated-lab-mode). Keep the Band out of the input loop. Back up the installed APK and both profiles. Leave both temples seated in the open case with the right ambient sensor aimed at the secondary monitor. Open the stimulus window at fullscreen black before pairing.

```bash
bench=firmware/standalone/hardware/stereo
python3 "$bench/build.py" --output build/regular-lab-worn/trial-111 \
  --zlib-source build/dock-compare/deps/zlib \
  --cordio-archive build/dock-compare/deps/cordio.tar.gz \
  --pair-index 111 --live-log --run-ticks 1200 --panel-crystal-delays \
  --no-forced-disconnect --ambient-live
```

Use a fresh trial identity when replaying. The live build uses the UART0 poller, so leave off `--awake-touch` for this check. Wait for both Home presentation acknowledgments before applying the lighting stimulus. Hold black another three seconds, then alternate white for five seconds, black for eight, white for five, and black. Leave the Home frame in place during the four transitions. After three more seconds, hold the Touch mirror as in [22.40](#2240-compare-stereo-staging-using-the-faceclaw-phone-mirror) and verify that both lenses acknowledge the System menu. Close Faceclaw to release both BLE links, let the right temple restore the ALS config, read back both temples, and restore installed firmware, the original APK, and the prior profiles. Close the monitor window.

Brightness changes use the committed front buffer for each eye and preserve the current scene gain as a multiplier. Capture the scheduled commit timestamps as in [22.44](#2244-schedule-simultaneous-brightness-commits-over-uart0). Check four gain changes on both temples, repeatable low and high panel payload signatures within each eye, the normal per-eye Faceclaw Home and menu acknowledgments, and zero transport errors. This comparison uses the monitor thresholds from 22.43.

**Trial 111 passed.** Regular Faceclaw on the Q25 acknowledged Home on both temples before the cycle and the System menu on both afterward. On the live Home frame, both panels completed all four scheduled brightness changes on their scheduled ticks. The widest estimated completion interval was about −1.221 to +1.191 ms, rounded outward. Each temple produced a consistent payload signature per brightness setting and three Faceclaw presentation ACKs with zero transport errors. The right temple recorded 152 fresh samples between 0 and 0.16 lux and restored its sensor configuration. The phone APK and profiles were restored, and both temples returned to installed firmware without flashing. Visible brightness and optical timing were outside this capture. [Trial 111 receipt](evidence/hardware-linux-q25-live-brightness-111.json)

### Select the OpenCFW reference brightness curve

Add `--ambient-reference-curve` to the live build to use the [OpenCFW documented nominal curve](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/main/g2/docs/reference/findings-hardware-drivers.md). The standalone option scales the decoded sensor reading with the documented build-default `lux_base` of 78953, then uses the six nominal curve rows to select 35, 50, 70, or 100 percent. Both temples apply the selected percentage to the current scene gain. The per-unit factory multiplier, extreme-dark rule, pitch gating, and ramping are outside this option.

The reference variant compiled for both temples. Host checks covered each level transition, gain conversion, the maximum 32-bit input, and the trial's 0 to 0.16 lux endpoints. The reference curve maps both monitor endpoints to 35 percent. A wider lighting range and an optical measurement through the lenses are still needed to validate the brightness levels for daily use. The default and trial 111 monitor builds reproduced both original image hashes after adding the selectable curve.

## 22.46. Check the reference curve with a flashlight while worn

Use the Q25 Lab Mode and RAM-only procedure from [22.45](#2245-run-synchronized-auto-brightness-on-a-live-faceclaw-frame). Add `--ambient-reference-curve` to the build, and use a fresh trial identity. Trial 112 built both images from `499ed5b` with pair index 112. Leave the secondary monitor black during preparation. Verify both Home presentation acknowledgments before taking the glasses out.

With Home visible on both lenses, cover the right sensor for three seconds with the flashlight off. Uncover the sensor and aim the flashlight at it from the side for about five seconds. Ask the wearer whether both lenses brighten, whether one leads, and how large the change looks. Turn off the light and cover the sensor again for about five seconds. Ask whether both lenses dim together and whether the baseline returns. Reseat, verify both contacts, close the temporary Lab Mode session, and read back both temples before restoring the original phone APK and profiles. Record the selected percentages, sensor range, scheduled commit timing, and wearer observations. The flashlight is an uncalibrated stimulus.

**Trial 112 passed the worn synchronization check for the 35% and 50% levels.** The wearer saw a small increase on both lenses together with the flashlight on and reported barely perceptible dimming together when the light was removed and the sensor covered. The right sensor collected 636 conversion-ready samples from 0 to 20.88 lux. With the default multiplier, the 70% setting starts at 25.46 lux, so this stimulus exercised the first two levels. Each temple counted 14 scheduled commits. The trace retained the first 12 pairs, which alternated between 50% and 35%. Their worst estimated panel-command completion gap was about 1.3 ms after accounting for timer offset uncertainty. The percentage is a pixel-gain setting. Luminance through the lenses and the 70% and 100% settings remain unverified. Both temples reported zero transport errors and returned to installed boot. The right sensor's writable configuration, the Q25 APK, and both profiles were restored. No flash was written. [Trial 112 receipt](evidence/hardware-linux-q25-reference-curve-flashlight-112.json)

## 22.47. Compare the daily brightness and lux journal with the reference curve

On November 30, 2026 the Daily Faceclaw logger on the Q25 recorded 1,515 fresh right-temple samples with approximate lux readings from 0 to 35.6. The median interval between rows was 2.442 seconds, with gaps when reports were unavailable. Brightness analysis uses the 487 rows where Faceclaw requested a visible display and automatic brightness was active. Their median light reading was 2.8 approximate lux.

Replay the nominal OpenCFW curve against the journal's `als_raw` column, which holds the firmware's already-converted ALS value. Apply the documented thresholds directly to that value. The standalone flashlight trial used the raw sensor register and the default multiplier before applying those thresholds. The two captures use different input units.

| Nominal OpenCFW level | Rows with display requested visible | Median Daily Faceclaw target |
| --- | ---: | ---: |
| 35% | 76 | 34% |
| 50% | 409 | 75% |
| 70% | 2 | 100% |
| 100% | 0 | — |

Of the visible rows, 360 were between 2 and 5 approximate lux and had a median Daily target of 78%. The temple's reported setting had a median of 35% and matched the latest app request in only six of 487 visible rows. Treat these fields as separate command and setting telemetry. The journal does not measure panel luminance or establish how bright a particular user found the image. This capture covers the low and common indoor range, with sparse evidence for the reference 70% band and none for 100%. Raw records stay local.

### Prepare the indoor curve for a RAM-only Lab Mode check

Add `--ambient-indoor-curve` to the `--ambient-live` build from 22.45. This selects an opt-in adjustment inside the reference curve's existing 50% band. It retains the reference 35%, 70%, and 100% bands. Using the default sensor multiplier, the tuned targets are 62% at 2.0 approximate lux, 65% at 2.2, and 70% from about 2.5 through 5.0. The cap keeps the curve monotonic at the start of the existing 70% band. Daily's median targets were 66% in 2.0–2.4 lux, 73% in 2.5–2.9, and 96.5% in 4.5–4.9. A closer match above 70% would require changing the brighter reference band or choosing a different upper transition.

Both trial 113 images built. The host check verified monotonicity through one million raw values, exact agreement outside the original 50% band, and the tuned points above. The wearer deferred hardware testing. Neither the phone nor glasses was changed. For the next run, select the built-in Lab profile, load both images in RAM, and require the normal bilateral Home acknowledgment. Start with the right sensor shaded, gradually introduce light until the adjusted levels are exercised, then shade it again. Record both temple commit levels, timing, and wearer observations. Restore installed firmware and the previous phone profile.

The daily journal does not identify where a reading was taken. It recorded two visible samples in the 70% reference band and none in the 100% band. The high daily targets in those two samples show the existing app reaching its cap. They do not determine useful standalone brightness in bright light. To extrapolate the transition to the upper levels, pair readings from sustained brighter conditions with wearer assessments or lens luminance measurements.

**Trial 113 passed the worn synchronization check.** Both RAM images reproduced byte for byte from `b739466`. The installed Q25 app acknowledged Lab Mode Home on both eyes. With the right sensor shaded, then exposed to reflected flashlight light and shaded again, the wearer reported both lenses brightening and dimming together with no perceptible delay. The trace recorded the same seven commits on both panels, including the tuned 62% level and the 70% cap. Every measured panel-command completion gap was within about 1.3 ms after accounting for timer offset uncertainty. The right temple made 628 fresh readings and reached 53.68 lux at the raw sensor, which is distinct from the converted curve input. Both temples reported zero transport errors and returned to installed firmware. The right sensor configuration and both Q25 profiles verified after restoration. No flash was written. The trial verifies synchronized transitions and wearer-visible changes. Matching Daily's perceived brightness and validating the 100% band remain open. [Trial 113 receipt](evidence/hardware-linux-q25-indoor-curve-113.json)


### December 1 daily journal bright-range comparison

The Q25 export contained 5,277 rows, including an exact copy of the 1,515 rows from the November 30 export. Analyze the 3,762 appended rows and retain the 1,661 where both `display_requested_visible` and `faceclaw_auto` are true. The new rows have a median spacing of 2.442 seconds. The CSV SHA-256 is `e68409acc1bd3e6a2114a8692af6dfe26730d7365e7926d36a341a08fb51e1eb`. The raw export stays local.

| Approximate lux in the journal | New visible auto rows | Current standalone gain | Median Daily target |
| --- | ---: | ---: | ---: |
| 5.0–9.9 | 33 | 70% | 99% |
| 10.0–20.0 | 1 | 70% | 100% |
| 20.1–49.2 | 12 | 70% | 100% |
| 100.1 and up | 0 | 100% | — |

For replay, feed the already-converted `als_raw` into the curve thresholds. To verify the same result with `ambient_indoor_percent()`, pass the least integer sensor centilux with `floor(centilux * 78953 / 1000000) == als_raw`. The curve used for this comparison reaches 70% at 2.5 approximate journal lux and first selects 100% at 100.1. The logger displays `als_raw / 10` as approximate lux.

All 12 new visible rows above 20.0 approximate lux came from one consecutive 26.87-second stretch. Daily's target was 100% on all 12, its logged request was 100% on 11, and the reported temple setting was 35% throughout. The maximum observed value was 49.2 approximate lux. A brighter ramp is ready for a controlled Lab Mode comparison starting in the 5–10 range. Compare the same visible frame at 70% and a higher gain at repeatable light levels, and check readability through both lenses above the current 100% threshold before adopting a new default. The journal measures app behavior and reported settings. Lens luminance and a suitable upper transition remain unverified.

### Sample installed Rev 45 in the current room light

After releasing both temporary RAM boots, restart regular Faceclaw in the saved Daily profile and verify Connected. Use its brightness journal to select fresh right-temple reports with automatic brightness active and the display requested visible. Keep the lighting fixed, record when the glasses are confirmed worn, and repeat with the right sensor cleared. Record approximate lux, app-requested brightness, and the temple's reported setting separately. Preserve the prior journal marker and keep the raw CSV local.

**December 2, 2026.** Installed Faceclaw-patched Rev 45 reported 2.0–2.2 approximate lux in the initial window, with the wearer position unconfirmed. Daily Faceclaw requested 59%. The confirmed-worn window read 0.0 approximate lux, and the repeat after the wearer cleared the right temple sensor read 0.0–0.1. Daily requested 20% in both worn windows. The temple-reported setting stayed at 15 across all three windows. Each window had four fresh reports spanning about 7.3 seconds. The readings are telemetry for the current position and lighting. Lens luminance was outside this check. The wearer reseated both temples after sampling. [Rev 45 room-light receipt](evidence/hardware-q25-rev45-room-light-dec02.json)

The wearer requested this sample because Rev 45 looked substantially brighter than the standalone RAM firmware in the same room lighting. Record that as a visual observation. The room-light windows contain only Rev 45 telemetry. The standalone curve controls pixel gain, so comparing its percentages directly with the Daily request does not quantify the visible difference.

**Low-light follow-up.** Compare Rev 45 and standalone RAM on the same temple pair with the same static frame, sensor orientation and room lighting. Record each build's light reading and brightness setting, then check which standalone gain comes closest to Rev 45 through both lenses. Use a fixed-exposure optical measurement if available. Compare the settled brightness after auto adjustment so the standalone startup gain does not affect the result.

### Compare Rev 45 against the standalone low-light gain range

Use the same temple pair and room lighting, and keep the right light sensor uncovered. On installed Rev 45 in Daily Faceclaw, open the System menu and compare the selected **Return to Home** label on both lenses. Capture a fresh visible auto-brightness journal window. In Lab Mode with the RAM pair, open the System menu again and keep it visible throughout the gain changes. Require both render acknowledgments, then read back both temples after the wearer reseats them.

The December 2 RAM pair was built from `7d62012` and the pinned physical stereo dependencies. For the diagnostic build only, change the right-side poll in `physical-ambient-live.inc` to keep calling `ambient_sample`, use its target for the first 45 seconds from the first visible frame, then override the target with 50, 65, 80 and 100 in consecutive 20-second intervals, holding 100 after the fourth step. Keep the bilateral scheduled commit and the existing error handling. The verified Rev 45 recovery route requires `--audio-mtu-check`. This run also used `--audio-open-trace --audio-latency-zero --audio-live LIBLC3 --audio-newlib SYSROOT --run-ticks 12000 --awake-touch --no-forced-disconnect --panel-crystal-delays --ambient-reference-curve --ambient-indoor-curve --ambient-live --wear-report --imu-probe`. Verify an unused pair index on the Q25 and preserve both app profiles.

**Result.** Rev 45 logged four visible automatic readings at 0.0 approximate lux, with a 20% Daily request and a reported temple setting of 15. Both RAM panels confirmed the 35% settled auto gain and all four override levels. The right ALS recorded 0–16 raw centilux across the run. The wearer saw subtle changes and equal brightness on both lenses. Even 100% pixel gain looked dimmer than Rev 45. The same menu label was visible on both builds, with different menu placement and backgrounds in the two profiles. An identical raster and optical luminance remain unverified. Both temples returned to installed Rev 45 through the pinned route with zero flash writes. [Physical gain comparison receipt](evidence/hardware-q25-rev45-ram-low-light-gain-dec02.json)

**Next calibration check.** Match the display layout and compare a fixed grayscale target with a fixed exposure. Include standalone A4 pixel codes and the panel's luminance or drive configuration so the test can distinguish framebuffer scaling from panel output.

### Compare identical A4 grayscale input on Rev 45 and standalone

Use a temporary, version-matched APK from private Faceclaw commit `6a3c3eab`. Gate the target on a private bench marker. At the common `storeDesiredComposite` input, substitute a 640 × 480 L8 raster whenever the display is visible and clear the shell overlays, depth and deferred draws. Preserve the regular send path in both profiles. On black, put fifteen 28 × 168 vertical bars at `x = 64 + 32 × level`, `y = 156`, with gray `17 × level` for levels 1 through 15. The common 4-bit packer skips code 8 and maps the last two bars to code 15. Both paths receive the same packed raster and the entire nonblack region fits within standalone's 576 × 288 transport crop.

Take the installed Rev 45 reference first in Daily Faceclaw with auto-brightness settled. Confirm the A4 target's bilateral PRESENT acknowledgment and collect a fresh visible journal window while the wearer holds the comparison position with the right sensor uncovered. Then build the standalone RAM pair from `08a548a` using the verified Rev 45 route and connected flags from the preceding gain comparison. In the diagnostic copy of `physical-ambient-live.inc`, keep ambient sensor sampling and select 100 unconditionally after successful sampling, retaining the normal two-panel synchronized commit. Confirm both expected crop hashes and render ACKs, cue the same position and lighting, wait five seconds, and compare the bars on both lenses. On reseat, verify the 100% panel transfer signatures before releasing both RAM boots and restoring the original signed app.

**December 2, 2026.** The Q25 queued the identical target in both profiles. Rev 45 acknowledged PRESENT on both lenses. Its four worn auto readings were 0.0 approximate lux, with a 20% Daily request and a reported temple setting of 15. Both RAM lenses acknowledged the crop hash `d1b05c65`. Readback confirmed the 100% commit and the independently calculated A4 transfer signature `42ba005d` on each panel. The wearer saw all bars on both builds and described standalone as uniformly dimmer, with equal brightness on both lenses. This rules out standalone framebuffer gain as the cause of the residual gap. Rev 45's final panel transfer, panel drive, and optical luminance remain unmeasured. Compare the two panel-stage paths while keeping the test raster fixed. Both RAM boots were released to verified installed Rev 45 without writing flash, and the original Q25 APK and profiles verified. [Exact grayscale receipt](evidence/hardware-q25-rev45-ram-exact-gray-dec02.json)

### Isolate the JBD4010 luminance register with a matched frame

The pinned Rev 45 application implements a low-brightness branch that keeps the current code at zero and interpolates panel luminance from 333 toward a calibrated maximum. Static inspection tied the branch to the JBD4010 configuration and runtime setting paths. These send luminance with command `0x36` and current with `0x46`. The final framebuffer preparation uses a GPU blit on packed pixel pairs. The actual Rev 45 panel payload and per-eye register values under the prior worn reference are still unmeasured. The standalone starts with luminance 333 and current zero, then applies software gain while packing the A4 transfer. [OpenCFW brightness conversion](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/drivers/display/display-driver/display_driver_brightness_convert.c) · [JBD panel datasheet](https://devzone.nordicsemi.com/cfs-file/__key/communityserver-discussions-components-files/4/JBD013VGA-4010-Datasheet_5F00_V2.21c_5F00_for_5F00_jg_2800_1_2900_.pdf)

Reuse the version-matched diagnostic APK and exact A4 target from the preceding check. In the diagnostic standalone pair, pin pixel gain to 100% as before. During the usual JBD4010 startup, send `0x014d` (333) through `0x36` on the left and `0x0960` (2,400) on the right, most significant byte first. Keep current zero and leave the rest of the startup sequence the same. Read luminance with `0x37` and current with `0x47` after the startup commit. Record completed reads separately from the values, and confirm both panel payload hashes equal `42ba005d`. With both render ACKs present, ask the wearer to compare one eye at a time under the same room lighting and reseat for RAM readback. Use a fresh temporary pair and verify the normal Rev 45 release and original phone APK and profile afterward.

**December 2, 2026.** The wearer saw both sets of dim bars and described the right lens at the 2,400 command as significantly brighter and close to Rev 45. Both temples acknowledged the same crop and committed the expected `42ba005d` A4 transfer at unity gain. Both current reads returned zero. Luminance reads completed and decoded to 666 and 4,800, exactly twice the commands, consistent with a one-bit PIO receive alignment error. The result isolates a material panel-luminance effect. Absolute luminance, the exact Rev 45 code and a bilateral calibration remain open. Both temples were released to installed Rev 45 with no flash writes. The original Daily APK and profiles verified. [Physical luminance receipt](evidence/hardware-q25-jbd-luminance-ab-dec02.json)

### Verify aligned JBD4010 reads and bilateral luminance at 2,400

Use the exact grayscale APK and the worn Rev 45 reference from the preceding checks. Build the connected RAM pair with `--panel-luminance-probe --awake-touch --panel-crystal-delays --ambient-live --ambient-indoor-curve --audio-mtu-check --no-forced-disconnect --run-ticks 12000` and the pinned dependencies. Trial 032 retained the same audio and IMU flags as the preceding grayscale pair. The probe initializes both displays at luminance 2,400, retains current zero, and pins pixel gain to unity. At startup it reads `0x37` once using the old MSPI turnaround and once with `CTRL.ENTURN` clear. It also reads `0x47` with turnaround disabled. The six readback words give the commanded luminance, corrected luminance, corrected current, completion flags, delayed luminance and the MSPI configuration. Other panel reads keep their existing timing. [Apollo510 MSPI register definitions](https://github.com/zephyrproject-rtos/hal_ambiq/blob/main/CMSIS/AmbiqMicro/Include/apollo510.h)

**December 2, 2026.** Both temples read 2,400 with turnaround disabled and 4,800 with the extra clock. Both returned current zero and committed the same `42ba005d` pixel payload. The wearer found the lenses equally bright, with dim bars still visible and a slight brightness difference below Rev 45 that they did not expect to notice in normal use. The probe rebuilt both tested RAM binaries byte for byte, the ordinary connected binaries remained byte-identical, and the build rejected a persistent image using the probe flag. Both temples returned to installed Rev 45 with zero flash writes, and the original Q25 APK and settings verified. This fixes read alignment in the RAM probe and establishes a usable low-light comparison point. It leaves the production brightness policy and optical calibration for later. [Bilateral luminance receipt](evidence/hardware-q25-jbd-luminance-bilateral-dec02.json)

### Integrate panel luminance into synchronized auto-brightness

Use the default connected standalone RAM build with `--awake-touch --panel-crystal-delays --audio-mtu-check --no-forced-disconnect --run-ticks 12000`, the pinned dependencies, and a fresh trial identity. The indoor ALS thresholds and five-point intermediate deadband are preserved. The driver starts at luminance code 2,400 and maps the indoor curve to 2,400–4,800 while leaving current at zero and keeping the normal scene gain independent. The upper endpoint is provisional. The pinned Rev 45 image has an uncalibrated luminance ceiling of 7,100 and a separate current-code cap of 36. The driver enforces these as build-time limits on its configured curve. The JBD4010 data sheet lists 7,109 for the configured refresh selector. Use the prior exact grayscale target and the same shade, reflected-light, shade cycle. [JBD4010 refresh and luminance limits](https://devzone.nordicsemi.com/cfs-file/__key/support-attachments/beef5d1b77644c448dabff31668f3a47-05f87c73bd55469190088c82f879d748/JBD013VGA-4010-Datasheet_5F00_V2.21c_5F00_for_5F00_jg_2800_1_2900_.pdf#page=23)

Trials 033 and 034 both read back identical luminance codes on both eyes up to 3,692. They lost visible output when light increased. Restaging the frame alone in 034 did not resolve the blanking. Trial 035 staged the same frame again and used the live update order found in the pinned Rev 45 image. At the shared deadline it enables register writes, disables scanning, updates luminance, current and status, then enables scanning and commits the frame. It allows one millisecond before register readback. The test verifies the combined sequence. The failures do not isolate which individual command or delay was required.

**December 2, 2026.** Trial 035 passed the worn shade, reflected-light, shade cycle. The wearer saw the bars stay visible and both eyes brighten and dim together. Both panels started at 2,400 and read back all 12 matching updates. The final three were 2,400 → 4,800 → 2,400. Their A4 signature remained `42ba005d`. The recorded command-completion skew was bounded by 1.160 ms, including clock-offset uncertainty. Optical timing and upper-range calibration remain open. The fixed-luminance readback probe rebuilt byte for byte. Both RAM boots returned to Rev 45 with no flash writes. The original Q25 APK and profiles verified. [Synchronized panel luminance receipt](evidence/hardware-q25-live-panel-luminance-dec02.json)

## 21.60. Recheck connected sleep and stereo recovery with the refreshed Q25 app

Repeat [22.26](#2226-acknowledge-mode-0-shutdown-and-resume-on-the-same-links) with the regular Q25 app from private Faceclaw commit `f8346a63`. Trial 114 used firmware `087e56f` and pair index 114. Build with `--live-log --run-ticks 1200 --panel-crystal-delays --no-forced-disconnect --awake-touch --touch-wait-rx --touch-iom-trace --touch-wait-cmdact --peer-uart-trace`. Back up both phone profiles, enable `developer.suspendEvenHubWhenScreenOff` only in Lab Mode, and leave the Band disabled in that profile. Pair sequentially and require both Home acknowledgments before the wearer starts. Use a right double-tap for each sleep. Require the matching mode-0 shutdown acknowledgment and SYSTEM_EXIT before testing a left double-tap wake, then repeat with a right double-tap wake.

**Trial 114 passed both connected cycles in a single RAM build.** The wearer confirmed both displays went dark and clean Home returned after each wake. The shutdown acknowledgments arrived in 72 and 73 ms. Full stereo Home was acknowledged 1,355 ms after the left wake event and 1,315 ms after the right wake event. Both original BLE links held through both wakes. Each temple reported seven presentations and zero transport errors. The Q25 restored its original profiles and Bluetooth capture setting while retaining the refreshed APK. Both temples returned to installed firmware with no flash writes. Physical wear detection and head-up wake, as well as connected MCU deep sleep, remain open. [Trial 114 receipt](evidence/hardware-linux-q25-hmr-connected-wake-114.json)

## 21.61. Verify physical wear reports and check head-up wake

Repeat the connected build recipe in 21.60 with `--wear-report` and fresh pair index 115. Use the regular Q25 Lab Mode with connected display suspension enabled. Before cueing touch, ask the wearer to put on the glasses, take them off without touching the pads, and put them back on. Require the decoded on/off/on proximity sequence in RAM and the matching right-temple wear notifications in the phone's packet trace. Use a right double-tap to enter acknowledged connected sleep. With the pads untouched, cue a head-up gesture, then check for a physical event, a wake offer, and visible stereo. Use a separate left wake tap as a control.

**Trial 115 passed physical wear detection.** Both touch controllers decoded on/off/on, and the right temple delivered that sequence to the Q25. The wearer saw the displays stay on when taking the glasses off. After acknowledged sleep, looking up left both lenses dark. There was no head-motion notification or wake offer. Both BLE links stayed up through the look-up check. The physical IMU is still missing from the standalone wake path. The existing emulator head-up fixture injects its event. [OpenCFW IMU hardware reference](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/main/g2/docs/reference/findings-hardware-drivers.md)

The left double-tap control reached the phone and drew a right resume frame. The left presentation acknowledgment timed out, so Faceclaw reconnected and acknowledged stereo on the next frame. The trace saw no controller disconnect before the control event. This capture does not establish a recurrence of the older supervision timeout. Installed firmware and the previous Q25 profile were restored without flashing. [Trial 115 receipt](evidence/hardware-linux-q25-wear-head-up-115.json)

## 21.62. Verify IOM4 acceleration and physical head-up wake

Use the regular Q25 Lab Mode app from trial 114 with connected display suspension enabled and the Band disabled in the lab profile. Build the trial 118 RAM pair from `1ffebd9`:

```sh
python3 firmware/standalone/hardware/stereo/build.py \
  --output build/regular-lab-worn/replay-118 \
  --zlib-source build/dock-compare/deps/zlib \
  --cordio-archive build/dock-compare/deps/cordio.tar.gz \
  --pair-index 118 --live-log --run-ticks 1200 --panel-crystal-delays \
  --no-forced-disconnect --awake-touch --touch-wait-rx --touch-wait-cmdact \
  --wear-report --imu-probe --head-up-axis x-
```

Follow the [physical bench guide](firmware/standalone/hardware/README.md) for RAM loading, sequential pairing, and readback. For the sensor-only benchmark, omit `--head-up-axis x-` and use a fresh pair index. Hold level, look up, and return to level, five seconds per pose. For the wake test, confirm Home on both lenses and hold level for five seconds to establish the baseline. Double-tap the right temple, verify both displays are dark and confirm the mode-0 shutdown acknowledgment and session exit. Look up without touching either pad and hold for five seconds. Confirm Home on both lenses, return to level, reseat both temples, read back the counters, and restore normal boot and both Q25 profiles.

**Trial 116 stopped on the first IOM4 transaction.** Trial 117 explicitly enabled the I²C submodule and reset its FIFO, read identity `0x81`, and captured 31 accelerometer samples with zero IOM errors. Decoding the pose samples as signed little-endian values gave a repeatable negative X change when the wearer looked up. The trial 118 classifier uses that direction with a wear gate, a level baseline, and four consecutive samples above threshold.

**Trial 118 passed connected physical head-up wake.** The wearer reported that the screen turned on and displayed Home. Both lenses acknowledged the original Home checksums on the same two BLE links. The right and left acknowledgments arrived 1,267 and 1,435 ms after the head-up notification, including one intervening black frame. The Q25 received one head-up event and one return-to-level event. The right temple logged 1,179 reads and zero IOM errors, and verified restoration of its original IMU settings. The tested images matched a rebuild from `1ffebd9`. Both normal boots, the Q25 profiles, and Bluetooth capture settings were restored without flash writes. The classifier is opt-in and was tested with one wearer and a connected, logically suspended display session. Repeated head-up wake across varied poses, connected MCU deep sleep, and false-wake behavior remain open. [Trials 116–118 receipt](evidence/hardware-linux-q25-iom4-head-up-116-118.json)

## 21.63. Check head-up starting poses and false wakes

Repeat the RAM build and Q25 Lab Mode setup in 21.62 with pair index 119. Keep both BLE links connected and require an acknowledged dark frame, mode-0 shutdown ACK, and session-exit event before testing a sleeping display. Let the wearer hold each starting pose for five seconds while Home is visible, then double-tap the right temple without changing the pose. Cue each movement separately and compare the wearer's observation with the head-motion and frame events.

**Trial 119 reproduced two false wakes.** From a level baseline, a left glance and a gentle chin dip followed by a return to level produced no wake. A slight tilt toward the right shoulder woke both lenses. In a separate sleep cycle with the chin down as if reading, lifting only to level also woke both lenses. Both false wakes were logged as physical head-up events.

Intentional look-up restored Home on both lenses from straight ahead and while facing slightly right. The first attempt facing slightly left stayed dark after the reading-pose false wake, with no intervening head-down event. A left double-tap restored Home on both lenses. Returning briefly to the reading pose produced head-down, and the same left-facing look-up passed in a new sleep cycle. This sequence is consistent with the classifier's raised state persisting across suspension and suppressing another head-up event.

All six sleep cycles had matching shutdown acknowledgments and session exits. Both BLE links held through the movement checks. Each lens acknowledged 19 frames, and the right temple logged 3,087 IMU reads with zero IOM errors. Both installed boots and the original Q25 profiles and capture setting were restored without writes to flash.

Keep the classifier opt-in. The next RAM check should distinguish actual upward pitch from shoulder roll and require an above-level pose when leaving a chin-down baseline. Replay the missed wake after a prior raised state to check rearming, then repeat the same physical cues. [Trial 119 receipt](evidence/hardware-linux-q25-head-up-poses-119.json)

## 21.64. Reject false head-up wakes and rearm on suspend

Repeat the build and setup in 21.62 from `489c236` with pair index 120. The classifier uses the measured axes of the right-temple mounting to project gravity into pitch and roll. It checks the absolute pitch above level, upward travel from the last awake pose, and lateral movement. Four consecutive qualifying samples trigger a wake. Each new suspension resets the one-wake latch even if the previous wake had no head-down event. The host replay passed the retained pitch samples, simulated roll, debounce, and rearm with no intervening head-down.

Repeat the movements in 21.63. Start level and cue the left glance, gentle nod, and right shoulder tilt while asleep. Then cue a deliberate look-up. Sleep again from the reading pose, return only to level, and raise farther in the same sleep cycle. Test intentional look-up from slightly left and slightly right in separate cycles. For the stale-state check, wake by looking up gradually, hold the raised angle and double-tap the right temple, then raise slightly farther after both lenses go dark. Confirm the second shutdown and the next head-up without an intervening head-down. Afterward, reseat both temples and read back their state.

**Trial 120 passed the connected RAM check.** The glance, nod, shoulder tilt and reading-to-level transition kept both lenses dark. Deliberate look-up restored Home on both lenses from straight ahead, after the reading-to-level transition, and while facing slightly left and right. In the final pair of cycles the phone received two head-up events, each followed by stereo Home, with a new acknowledged shutdown and no head-down between them. Both BLE links held through all eight sleep and wake cycles. The second head-up in the final pair arrived 840 ms after the shutdown acknowledgment. Stereo Home was acknowledged 1,264–1,472 ms after each phone head-up event. The right IMU completed 3,124 reads with zero IOM errors. The tested pair matched a rebuild from the recorded commit. Both installed boots and the previous Q25 profiles and capture setting were restored without a flash write. The classifier remains opt-in, with this run covering one wearer and connected logical display sleep. [Trial 120 receipt](evidence/hardware-linux-q25-head-up-classifier-120.json)

## 21.65. Enable head-up wake in the connected standalone build

Build with the Trial 120 flags in 21.62 and 21.64, omitting `--wear-report --imu-probe --head-up-axis x-`. The connected physical build selects the calibrated right-temple classifier when awake touch and crystal panel delays are enabled. For an isolated sensor benchmark on the current builder, add `--no-head-up --no-ambient-live --imu-probe`. The local touch display and offline wake builds keep their existing defaults.

At build scope, rebuilding pair index 120 with the new defaults produced byte-identical left and right images to the wearer-tested Trial 120 pair. The manifest records the implicit wear and IMU settings. The IMU-only override compiled with IMU readback and no head-up classifier. The offline system-deep probe compiled without the default wear report or IMU. The hardware behavior of the default images is covered by [Trial 120](evidence/hardware-linux-q25-head-up-classifier-120.json). This checkpoint did not load or flash firmware.

## 21.66. Verify connected MCU core deep sleep and look-up wake

Use the connected build in 21.65 from `9aea35e`, with pair index 121 and `--connected-sleep`. On later builders with the brightness default, add `--no-ambient-live` to reproduce the tested pair. This probe waits for acknowledged EvenHub sleep on the right and a committed black frame on the left. It retains the BLE transport and IMU domains. The crystal compare limits each sleep interval, after which the right can sample the IMU and classify a look up. The Apollo510 reports core and system sleep separately. [Ambiq Apollo510 datasheet](https://contentportal.ambiq.com/documents/20123/2877485/Apollo510-SoC-Datasheet.pdf/6f7b4ae1-6630-d80c-1e17-ec7445b0509e?download=true&t=1780184793760#page=23)

Establish stereo Home on the regular Q25 Lab Mode app with display suspension enabled. Wear the glasses level, double-tap the right temple, and verify black on both lenses plus the shutdown acknowledgment and session exit. Cue look-up with the pads untouched. Confirm Home visually and by both frame acknowledgments, and check for disconnects. Reseat, read both temple counters, and restore installed boot and phone settings.

**Trial 121 verified one connected MCU core-deep interval per temple.** Each logged 319 crystal ticks, about 9.7 ms, with the core-deep latch set and the system-deep latch clear. The right report counted the return before its head-up event, and both reports counted a return before the final presentation. The wearer saw Home return. The Home frame was acknowledged on both original BLE links, 1,218 ms on the right and 1,365 ms on the left after Faceclaw received head-up. The OTP preflight rejected subsequent sleep attempts on both temples. The exact preflight subcondition, repeated core-deep entry, motion-triggered interrupt wake, system deep sleep while connected, and current draw remain unverified. Both normal boots and prior Q25 settings were restored without flashing. [Trial 121 receipt](evidence/hardware-linux-q25-connected-core-sleep-121.json)

## 22.48. Use the tuned brightness curve in connected testing

In the original Trial 113 pixel-gain implementation, the physical connected build selected the indoor curve with `--awake-touch --panel-crystal-delays` and no brightness selector. Both lenses started at 62% pixel gain while the right light sensor obtained a reading. [The current default uses panel luminance](#integrate-panel-luminance-into-synchronized-auto-brightness). The tuned 35–100% indoor curve then applies to both eyes through the UART0 clock-synchronized commit. The shared UART receiver holds touch events that arrive during a brightness handshake and delivers them afterward. The isolated live and docked brightness probes keep their explicit selectors. Use `--no-ambient-live` to return to the previous fixed gain for a controlled comparison.

For a seated RAM check, start regular Faceclaw Lab Mode with sequential pairing. Verify both lenses acknowledge Home. Wait five seconds for the first brightness adjustment, use the phone touch mirror to open and dismiss the System menu, then confirm both lenses acknowledge Home again. On readback compare the two brightness event sequences and faults, check that the ALS configuration was restored, and verify normal boot and the original Q25 settings.

Trials 122 and 123 acknowledged Home, System menu, and Home on both lenses. They made no scheduled brightness commit. The right read the sensor, but dispatch of the left PREPARE request had been added to the fixture receive loop instead of the physical receive loop. Trial 124 moved that dispatch to the physical loop. It also waits through the initial stereo transfer and retries before arming a commit if the left is late.

**Trial 124 passed the seated brightness and menu checks.** Both lenses moved from the startup gain to the same 35% low-light gain on their scheduled crystal deadline. The right sensor recorded 132 samples in the 0–0.08 lux range and restored its writable configuration. Both lenses acknowledged four Faceclaw frames, covering Home, the System menu, and return to Home. No transport errors or UART touch queue overflows were recorded. The builds with and without the deep-sleep probe compiled. The brightness opt-out rebuilt the original Trial 120 pair byte for byte. Trial 124 restored both normal boots and the previous Q25 settings without flashing. [Trials 122–124 receipt](evidence/hardware-linux-q25-brightness-default-122-124.json)

**Brightness calibration remains unfinished.** The 62% startup value and the curve values are pixel gains. Daily brightness matching, the 100% high-light band, perceived luminance, and brightness updates during a worn touch gesture remain to be qualified.

## 21.67. Retain busy OTP during repeated connected core sleep

Repeat the Trial 121 build with pair index 125 from `efae394` and `--connected-sleep`, leaving live brightness at its default indoor curve. The RAM report captures device enable, device power and OTP status on the first blocked gate. It distinguishes an enable mismatch, a powered crypto domain and the OTP controller's read-only busy bit. Leave OTP powered whenever that guard trips and continue testing core sleep. Only gate the OTP domain when the original guard allows it. The build never writes OTP contents. [Ambiq OTP controller status](https://github.com/AmbiqMicro/ambiqhal_ambiq/blob/b0a4d121f15129441061a07a5706e6f1b2dcd108/docs/apollo510/pages/otp_regs.html#PTMSTAT)

Use the same Q25 Lab Mode hold procedure as 21.66. Repeat the right double-tap and look-up cycle twice with both links connected and confirm bilateral Home after each. Reseat and read back both temples. Require multiple core-deep returns through the final wake, matching frame acknowledgments and no reconnect. Check the ALS gain commits and configuration restore, then verify normal boot and phone settings.

**Trial 125 passed repeated connected core sleep and both physical look-up cycles.** The right temple reproduced the OTP guard on attempt two, and the left encountered it on attempt one. The only blocking condition on both was `PTMSTAT.BUSY`, with OTP enabled and powered. The status describes controller activity. The capture does not identify which internal operation made it busy. The left recorded 3,101 hardware-confirmed core-deep returns and the right recorded 1,972. Of those, 1,509 left and 819 right retained powered OTP. No system-deep returns or sleep faults were recorded. Both original BLE links held through both recoveries and the wearer saw Home return twice. The default auto-brightness path recorded a matching 35% scheduled adjustment on both lenses with zero brightness faults. The images matched a rebuild and the default without the sleep probe reproduced Trial 124. Both normal boots and the previous Q25 settings were restored without flashing. Power draw and a direct IMU interrupt wake remain unverified. [Trial 125 receipt](evidence/hardware-linux-q25-repeated-core-sleep-125.json)


### Brighter default ramp and deferred Lab Mode comparison

Use the default connected RAM build from this section with `--no-forced-disconnect`, the pinned Cordio archive and zlib checkout, and a fresh trial identity. The curve keeps the existing response through 5.0 approximate journal lux, including the 35% floor. It ramps from 70% at 5.0 to 90% at 7.5 and reaches 100% at 10.0. These breakpoints are provisional. They preserve the previously tested indoor levels and bring the upper curve closer to the Daily targets in the December 1 journal. The left temple accepts the new intermediate levels over the existing synchronized UART0 path, and small intermediate gain changes use the existing five-point deadband.

The host check passed the 35% floor, all three upper anchors, gain conversion and monotonicity over the first million raw centilux values plus the maximum input. It verified the previous response through 5.0 approximate lux and the unchanged nominal reference curve. Both connected RAM images built with `--pair-index 129 --awake-touch --panel-crystal-delays --no-forced-disconnect`. Their SHA-256 values are `558c9a5780558753050160a47e95f2f328b76c32f470280df8f863154e9c7934` on the left and `6409e57015cfed5e1b839aa0b199a315e36aa154826dfd1a21f76bc83eadaee0` on the right. Hardware execution is deferred.

The wearer reported comfortable brightness throughout the day in Daily Faceclaw. Available bench lighting could not reproduce the upper readings, so defer the worn check. Compare 70%, 90%, and 100% on the same visible Lab Mode frame at a fixed light level using a RAM-only build that supplies those fixed targets through the synchronized path. Check readability and glare through both lenses, then run the automatic ramp with repeatable light levels to verify the transition in each direction. Comfort and upper-range calibration remain open for standalone.

## 21.68. Install the standalone development application through the case

Build the development pair using `firmware/standalone/hardware/stereo/build.py --application-image --pair-index 126` with the pinned zlib checkout, Cordio archive, and a fresh output directory. The linked vector table is at `0x438000`. The build uses the connected touch, head-up and brightness defaults and has no RAM trial cutoff. It keeps bonds in memory, so a power cycle can require a fresh pairing. The RAM-only core-sleep probe is a separate build.

Run `firmware/standalone/recovery-handoff.py` using the pinned Blackwall, Renode and recovery bootloader with each candidate's `--application` and `--physical-elf`. Require the recovery handoff, startup report, and transport entry with zero architectural faults and memory violations. This model check stops at transport entry. Physical BLE and display checks follow the install.

Confirm the present applications match the pinned Rev 45 application and the OTA flags are clear. For the authorized case install, source the physical bench paths, enter the pinned recovery checkout, add its `tools` directory to `PYTHONPATH`, and run `firmware/standalone/hardware/stereo/install.py install right --pair PAIR --rollback REV45 --out AUDIT` using absolute paths. The script verifies the complete bootloader, full Rev 45 preinstall CRC, and exact bytes in the local backup of the aligned prefix. The writer verifies the candidate body before committing its vectors. It then reads back the full written range and checks the bootloader and OTA flag again before releasing the temple. Use a new output directory with `verify-boot right` to verify flash and the post-boot transport report before proceeding to the left. Repeat both steps on the left. If verification fails and the recovery bridge still works, use `rollback SIDE` with the same pair and verified Rev 45 artifact to restore the overwritten prefix and recheck the complete Rev 45 CRC.

Use regular Faceclaw Lab Mode to pair the two installed development identities sequentially and verify Home, an acknowledged right double-tap suspension, and a physical look-up that restores stereo. Capture the visible result and controller link continuity. Restore phone profiles and Bluetooth logging after the trial.

**Trial 126 passed Milestone 21.** With explicit authorization, both temples received the custom standalone application, right first, through the USB case. Both preinstall applications matched the full Rev 45 CRC. The right writer verified all 51,552 bytes and the left verified its 48,516-byte image with 12 original alignment bytes retained. There were no writes outside those application prefixes. Both recovery bootloaders matched the pinned bytes, both OTA flags remained clear, and both images cold-started the transport through the normal flash entry with zero recorded faults. The installed images reproduced byte for byte from `2a6d6b0`. Both temples paired in Q25 Lab Mode. The wearer confirmed stereo Home, a dark display after right double-tap, and Home again after a physical look-up. Both BLE links held through the recovery. The Q25 profiles and Bluetooth capture setting were restored, and standalone remains installed. Rev 45 is the rollback target. Rollback was not invoked in this run. [Trial 126 receipt](evidence/hardware-linux-q25-application-install-126.json)

### Installed image size and resource limits

| Resource per temple | Left | Right | Current build limit |
| --- | ---: | ---: | ---: |
| Application image | 48,516 B | 51,552 B | 3,956,736 B in the main slot, ending before the OTA flag |
| Static RAM sections | 557,450 B | 558,314 B | 633,856 B across the five linked regions, including stack capacity |
| Address space between the end of BSS and stack top | 4,788 B | 3,924 B | 11 KiB working region shared with data and BSS, with at least 3 KiB reserved for stack |
| Front display | 165,888 B | 165,888 B | 192 KiB |
| Staging and scene | 182,320 B | 182,320 B | 192 KiB shared |
| Inflate workspace | 49,168 B | 49,168 B | 64 KiB |
| Panel transfer buffer | 153,602 B | 153,602 B | 160 KiB |

Static RAM comes from the ELF sections and excludes the runtime stack. These are allocations and linker ceilings. CPU duty cycle, peak stack use, BLE utilization and battery draw remain Milestone 23 measurements. The Apollo510 device maxima are 250 MHz, up to 4 MB nonvolatile memory and 3.75 MB of TCM and system RAM. The current application uses its listed partition and memory regions. [Ambiq Apollo510 product brief](https://contentportal.ambiq.com/documents/20123/2877485/Apollo510-SoC-Product-Brief-A4.pdf#page=2)

The Rev 45 application image is 3,829,648 bytes per temple. This scoped install left the original bytes beyond the standalone image and its alignment in place. No additional storage region was created.

## 21.69. Re-pair and exercise the installed standalone pair after reset

Use the unchanged Trial 126 images. With both temples seated, repeat `install.py verify-boot` on each side. This uses read-only flash verification and releases normal boot through the case. Confirm the application prefix, bootloader and transport startup. Use the built-in Q25 Lab Mode with the Trial 126 identities, leaving the regular Faceclaw identities and Band enrollment alone.

**Trial 127 reproduced a re-pairing failure after reset.** Both installed images booted with transport ready and zero reported errors. The Q25 connected to the right temple, discovered services, and reported a missing key before bonding could complete. Its native Bluetooth configuration still had key entries for both temporary standalone identities, even though the framework helper did not see the right identity as bonded. This build keeps temple-side keys only for the current boot.

**Trial 128 recovered pairing on the same flashed images.** With Q25 Bluetooth stopped, remove only the native bond records for the two manifest identities, then restart the adapter and use the sequential two-consent procedure. Both bonds completed. Use the phone touch mirror to open the System menu and double-tap to dismiss it. Require both temples to acknowledge Home, System menu and Home. Leave the temples seated and hold without input for at least 185 seconds after Home returns. Reopen and dismiss the menu to verify fresh stereo on the same links. Finish by restoring temporary phone logging and settings. Keep OpenCFW installed until the owner explicitly confirms that testing is done.

**The seated hold reproduced the paired timeout.** Both links dropped with HCI reason `0x08`, left first at 160.914 seconds after bilateral authentication and right 102 ms later. The first drop was 143.827 seconds after the final stereo Home acknowledgment. The app attempted to reconnect, but the post-hold menu produced no stereo acknowledgment. The wearer was not asked to verify the menus. Both temporary Q25 profiles and logging settings verified after cleanup. OpenCFW remains installed on both temples. [Trials 127–128 receipt](evidence/hardware-linux-q25-installed-reset-and-idle-127-128.json)

## 21.70. Compare the installed seated timeout with undocked idle

Repeat the read-only case boot verification and scoped Q25 bond reset in 21.69. Use the same installed Trial 126 pair and Lab Mode settings. Pair sequentially, confirm Home, and use the phone touch mirror for System menu and return to Home. Cue the wearer to undock and leave the controls alone. Start a 185-second hold with both contacts confirmed open. Verify the case state during the hold. Afterward, send a fresh System menu while the temples are still out, compare each lens acknowledgment to its current expected checksum, and ask the wearer whether the menu is visible on both. Reseat, verify both contacts, and restore the temporary Q25 settings. Keep the firmware installed.

**Trial 129 did not reproduce the dropout while worn and undocked.** Both contacts opened 33.380 seconds after bilateral authentication. The right temple reported on-head after undock, and the app rendered two transition frames before the verified hold. All 14 case samples had both contacts open. The 185-second hold had no disconnect and no intervening presentation. Both lenses acknowledged the fresh System menu 235.349 seconds after authentication, or 201.969 seconds after the first confirmed both-out sample. Its per-eye checksums differed from the seated menu reference, so that preset check expired. The app recorded the acknowledgments for the actual menu frame, and the wearer confirmed it appeared correctly on both lenses. HCI recorded no disconnect between authentication and the menu. Trial 128 dropped both links while seated starting at 160.914 seconds after authentication. This comparison associates the failure with the seated condition in these runs. The case, wear state, and RF geometry changed together. Both contacts were verified on reseat. Q25 settings were restored. No firmware was written and OpenCFW is still installed. [Trial 129 receipt](evidence/hardware-linux-q25-installed-undocked-idle-129.json)

## 21.71. Toggle Q25 Bluetooth with the installed temples powered

Use the Trial 126 images and the Q25 Lab Mode profile from 21.69. If the prior session has stale keys, clear only the two development bonds and establish a clean baseline with sequential pairing. Confirm both temples acknowledge a stereo frame. Keep both temples seated and powered. Disable Bluetooth on the Q25, wait for the adapter to report OFF, enable it, and wait for ON. Leave Faceclaw running for at least 28 seconds. If it does not reconnect, reopen Faceclaw without changing either bond or profile. Require successful HCI encryption on both links, no new SMP pairing, bilateral Faceclaw authentication, and acknowledgments from both lenses for a new System menu frame triggered by the phone touch mirror. Verify both case contacts and restore temporary Q25 settings.

**Trial 130 required reopening Faceclaw.** The app did not reconnect automatically within the 28-second wait. After reopening, both links encrypted using the existing bonds with no new SMP exchange or Android bonding attempt. Both lenses acknowledged Home at 39.204 seconds after adapter ON and a fresh System menu at 47.713 seconds after adapter ON. This was verified in the controller trace and frame acknowledgments. No wearer observation was taken. Both temples stayed powered through the toggle. The boot-local keys were not tested across a second temple reboot in this trial. Trial 127 already showed missing-key failure after a temple reset. The Q25 settings were restored, and OpenCFW remains installed. [Trial 130 receipt](evidence/hardware-linux-q25-installed-adapter-reconnect-130.json)

The phone app's adapter restart recovery is a separate follow-up. Observe the adapter ON event with Faceclaw open, reissue the connection attempt for the existing Lab Mode pair, and repeat this check without restarting the app.

## Physical bond persistence for the next development image

The [Milestone 17 emulator check](#1710-standalone-session-and-device-lifecycle-acceptance) already exercises the Cordio restore sequence. The physical stereo generator substitutes boot-local RAM for the emulator's retained-memory backend, including in the installed application image. Keep the existing Cordio pairing and restore flow and give each temple its own physical storage backend.

1. Verify the physical MRAM map and the documented write granularity and programming procedure before reserving any bytes. Reserve an explicit region in the application layout that the recovery bootloader, stock retained tail, OTA flags, and vendor data do not use. Add linker and installer bounds checks and define how Rev 45 rollback handles the new region and erases the development keys.
2. Keep the installed temple identities stable. After successful bonding, save the local identity association and the peer identity type, address, IRK, and LTK that Cordio uses. Validate the record version and integrity before use. Write a replacement atomically with a commit marker written last and retain the last valid record across an interrupted replacement. Limit writes to bond changes. Keep key bytes out of diagnostic logs and receipts.
3. At startup, load the valid record before enabling advertising, restore the controller resolving list, and use Cordio's saved-LTK reply on reconnect. A missing, invalid, or erased record must take the normal pairing or explicit forget/re-pair path. Verify this path and an interrupted record write in fixtures before a new flash.
4. On the next authorized development flash, pair once in Q25 Lab Mode. Reboot each temple independently, then power-cycle both. Leave the phone's test bonds and profile intact. Require encrypted reconnect on both with no new SMP pairing request or consent prompt, successful Faceclaw authentication, and a fresh stereo frame accepted by both lenses after every reboot. Verify the explicit forget path with the two test bonds only. Record pass or failure with timestamps and firmware hashes, without recording keys.

## 21.72. Restore the pinned Rev 45 application through the USB case

With owner authorization, use the Trial 126 candidate pair and the pinned full Rev 45 application with `install.py rollback`. Verify the right temple before proceeding to the left. Require exact readback of the restored application prefix, a matching CRC across the complete Rev 45 application, and the pinned bootloader and clear OTA flag. Confirm that the case bridge releases normal boot and restores each route.

**Trial 131 restored Rev 45 on both temples.** The right restored 51,552 bytes. The left recovered after a case UART timeout before the first temple transaction, then restored all 48,528 aligned bytes. Both complete Rev 45 application checksums passed. Both bootloaders and OTA flags passed readback, both case routes returned to 1.2.57, and the bridge confirmed normal boot release. This check did not exercise the stock UI or change Q25 pairings. [Rollback receipt](evidence/hardware-linux-rev45-rollback-131.json)

**Trial 160 restored Rev 45 from the installed Trial 140 development pair.** The right temple matched the immutable development image but reported display startup error 1 in the initial runtime preflight. Read-only recovery checks then verified both Trial 140 image prefixes, pinned bootloaders, clear OTA flags and Rev 45 bytes beyond the write range. Run `install.py rollback SIDE --pair TRIAL_140_PAIR --rollback REV45 --out AUDIT` right first. Both temples restored and verified the full 65,536-byte development prefix, including the reserved development journal area. Both complete Rev 45 checksums passed. Both recovery routes returned to normal boot and the case reported both temples seated. The rollback did not modify the Q25 profile or pairings. [Trial 160 receipt](evidence/hardware-linux-rev45-rollback-160.json)

## 21.73. Restore journaled bonds after emulated temple reset

Use the pinned Android onboarding APK and Blackwall transport from [17.9](#179-encrypted-reconnect-after-virtual-temple-resets), with this journal build. Boot a fresh read-only API 37 AVD. Run the transport with `--cordio-bond-fixture` and the Android checker with `--expect-encrypted --expect-retained-bond --expect-standalone-ready`. Wait for Android and the lab APK to be ready before starting the bounded transport session. Verify the controller resolving list is restored before advertising, then require an LTK reply, controller encryption, and Faceclaw authentication for each rebooted temple. Fail the reconnect check on a new SMP Pairing Request.

The store has two versioned, CRC-checked slots per temple. It writes an updated bond to the other slot and publishes the valid tag last. The loader selects the newest valid generation. A torn or corrupted replacement falls back to the prior valid slot. The firmware skips duplicate writes. The physical build uses the same record handling with a boot-local backing buffer. Blackwall supplies the emulated retained storage. Neither firmware nor traces print key bytes for this check.

**Both virtual temples reconnected using their saved bonds.** The reset trace showed resolving-list restoration, advertising, LTK replies, and encryption on each temple. The app authenticated both again without a new Pairing Request. The optional stale-bond recovery phase later timed out at rediscovery after the bounded transport session ended. This run did not verify a post-reboot stereo frame. Both physical application builds compiled and kept the volatile backend. No development image was flashed. [Emulator receipt](evidence/android-cordio-bond-journal-reboot.json)

The host check exercises duplicate suppression, generation selection, incomplete and corrupted slots, and a missing bond. Build it with:

```bash
cc -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections \
  firmware/standalone/cordio-bond-store-test.c firmware/standalone/session-controls.c \
  -o /tmp/faceclaw-bond-store-test
/tmp/faceclaw-bond-store-test
```

The [physical bond persistence plan](#physical-bond-persistence-for-the-next-development-image) remains open at the MRAM programming and rollback boundary. Prefer a linker-reserved region inside the development install span so it can be backed up and restored with the pinned Rev 45 bytes. Qualify the exact application-mode programming routine, alignment, commit granularity, and safe readback on the Apollo510 before enabling it. Keep both peer records and the trial identity isolated from daily pairings.

## 21.74. Exercise the Apollo510 MRAM bond backend through reset

Build the physical development pair with `hardware/stereo/build.py --application-image --persistent-bonds --pair-index 130` and the pinned Cordio and zlib inputs from 21.68. The application linker reserves `[0x447f80, 0x448000)` for two 64-byte slots. The flat image initializes the complete 64 KiB development prefix with a blank journal. The installer checks the journal layout, verifies the entire prefix on initial install, excludes the mutable journal only from subsequent code readback, and restores the pinned Rev 45 bytes across the entire prefix on rollback. A host simulation ran the recovery writer's vector-last ordering against both candidate images and verified that a populated journal was overwritten and the full Rev 45 image restored byte for byte.

The firmware invalidates the destination slot's 16-byte header, programs its 48-byte body, then commits a valid header. The Apollo510 backend bounds every write to the journal, stages the input in shared SRAM, preserves the interrupt mask and ROM power request, and checks each programmed granule by readback. The ROM entry, alignment, power and control cleanup are based on the official [AmbiqSuite Apollo510 HAL](https://github.com/AmbiqMicro/ambiqhal_ambiq/tree/9fa0890b7020a52fa5840d4afc561fbf8091420f/mcu/apollo510/hal). The host two-slot checks from 21.73 also passed.

For the emulator, repeat 21.73 with both `--cordio-bond-fixture` and `--cordio-bond-mram` on `transport-smoke.py`. Start the disposable Android AVD and install the pinned onboarding APK before starting the bridge. Use `android-discovery.py --expect-encrypted --expect-retained-bond --expect-standalone-ready` on that AVD. The Blackwall fixture models the normal Apollo510 ROM entry and rejects incorrect scope, alignment, source memory, interrupt state or ROM readiness. Both firmware builds use the same programming code. The ROM model lives in this repo and is enabled only for this check.

The physical acceptance check remains a new authorized development install, one Lab Mode pairing, an independent reboot of each temple and then a bilateral power cycle. Require encrypted reconnect without pairing again and a fresh stereo frame. Silicon ROM timing, actual power-loss behavior and the post-reboot stereo check are still open. Rev 45 remains installed.

**Both virtual temples passed.** Each completed three bounded ROM programming calls at first pairing. After the two guest resets, Android restored encryption and Faceclaw authenticated both links without a new SMP Pairing Request or an additional MRAM write. Both physical development images built with the same backend. [Trial 132 emulator and host receipt](evidence/android-apollo510-mram-bond-reconnect-132.json)

## 21.75. Distinguish a BLE pairing from a saved bond

The bond store reports three boot-local counters. `committed` counts fully written and verified records. `failed` counts a rejected save or programming failure. `unchanged` counts a request whose record already matches the active bond. The hardware readback records these separately from `physical_bonds`, which counts completed encrypted pairings with captured keys. Only collect the write counters from the pairing boot. A fresh boot starts them at zero. The report contains no key bytes.

Run the host check from 21.73. Its simulated programmer fails the invalidation, body, and commit calls in separate runs. Each failure must increment the failure counter and leave the prior record usable. A successful retry must increment the commit counter. The test also covers duplicate writes and corrupt records.

Rebuild both temple images using the application build in 21.74. For the volatile control, omit `--application-image --persistent-bonds` and add `--awake-touch --no-forced-disconnect --panel-crystal-delays`. Repeat the emulator check in 21.74 and inspect `BOND_STORE` in the bridge log. The expected first-pair snapshot per temple is one commit and zero failures. A saved-key reconnect after reset must complete with no additional ROM writes. The hardware candidate still requires an authorized flash. Rev 45 remains installed.

The physical build now selects Cordio address type, pairing counters and bond storage through C build flags. The preparation script no longer rewrites the Cordio sources or injects connection counters and restart policy into the transport source. The transport loop calls one phone-link teardown helper that preserves the existing order of Cordio notification, ACL and session reset, display blanking and advertising restart.

### Application cleanup priorities

- Move hardware-specific HCI, identity provisioning, startup and panel behavior out of Python source rewrites and into explicit firmware modules. Apply one subsystem at a time so the physical and emulator builds can be checked after each move.
- Split the transport loop by responsibility. Isolate controller ingress and ATT dispatch from display presentation, wake and input handling while preserving their current service order.
- Group the development and bench build options into named profiles and measure real stack high-water usage before tightening resource limits. The MRAM build has 4,812 bytes between BSS and stack top on the left and 3,948 on the right, with 3,072 bytes reserved by the linker on each. These are layout measurements. The right side has 876 bytes of layout headroom above that reserve.

**The counters and teardown refactor passed host builds and Android against Blackwall.** Both virtual temples reported one save and zero failures at pairing, then reconnected with encryption after guest reset without another pairing or ROM write. The MRAM, volatile RAM, live-log RAM and non-live transport variants built. The Android fixture retried a transient UI snapshot failure during pairing. [Trial 133 receipt](evidence/android-bond-store-diagnostics-133.json)

## 21.76. Replace the HCI and panel source rewrites

The transport selects its existing physical HCI backend during compilation and keeps the board-specific controller wake, GPIO and timing choices in the C source. The physical display is now a checked-in compilation unit. It shares the PMIC and pin sequence with the board probe and shares the band decoder with the virtual display. This replaces the preparation script's copies of the board probe and display source with normal includes. The hardware and virtual backends are selected when building.

Build the MRAM, volatile RAM and live-log RAM image pairs from 21.74 and 21.75 and compare each flat binary with its pre-refactor counterpart. For the live-log build use `--pair-index 130 --live-log --no-forced-disconnect`. Build the board probes using `hardware/panel/build-edge-probe.sh` with `offset`, `power`, `emission` and `prime-canvas`. Compare the control and offset sweep, powered-black/off, emission toggle and startup-black canvas output byte for byte. The non-live transport baseline can be checked with `transport-smoke.py --build-only`.

**The application and probe binaries matched.** Both roles matched for the MRAM, volatile RAM and live-log RAM builds. All five board probe binaries and the non-live transport matched the pre-refactor images.

### Guest stack watermark

Repeat the live Android and Blackwall check from 21.74 with `--measure-stack` on `transport-smoke.py`. This opt-in guest paints the space between BSS and stack top before the first C frame. The observer reports the deepest overwritten word before reset and at the end, using `STACK` events that contain counts only. A watermark estimates stack touched by the exercised path. It cannot account for untouched space reserved by a frame. These measurements apply to the virtual pairing and reconnect path. Physical peak usage during combined display, radio, touch and sleep activity remains open.

**Both virtual temples passed the reconnect check.** Each touched 1,520 of 4,140 stack bytes in the first pairing boot and 1,448 in the post-reset reconnect boot. Android restored encryption without fresh pairing on either side. The instrumented image was used only in the emulator. Rev 45 remains installed. [Trial 134 receipt](evidence/android-physical-build-cleanup-stack-134.json)


## 21.77. Verify saved bonds on the installed G2 pair

Build the two 64 KiB images from `7bd4659` with the [MRAM command in 21.74](#2174-exercise-the-apollo510-mram-bond-backend-through-reset). With both temples seated, follow [21.68](#2168-install-the-standalone-development-application-through-the-case) for `install right`, `verify-boot right`, `install left` and `verify-boot left`. Use the pinned full Rev 45 image and new audit directories. Confirm the case routes restore normal boot and the Q25 has no existing bond for either development identity.

Pair the two test identities once in regular Faceclaw Lab Mode with the [sequential Q25 runner in 21.69](#2169-re-pair-and-exercise-the-installed-standalone-pair-after-reset). Enable the Q25 HCI trace before pairing. Using the same pair and rollback image, repeat `install.py verify-boot SIDE --pair PAIR --rollback REV45 --out AUDIT` on one side at a time with Faceclaw running. The bridge enters the selected recovery boot, reads the preceding boot's bond counters from retained RAM, verifies the immutable application prefix, then releases the flashed application. Require a successful HCI Encryption Change for each rebooted side, no new SMP Pairing Request or Response, fresh Faceclaw authentication, and acknowledgments from both lenses for the same fresh frame. If the app stops retrying, reopen it without clearing the bonds and record the retry. Obtain the raw binary trace through the non-PTY `adb shell -T` capture and keep it local.

For the combined check, stop Faceclaw and use the same verified recovery route for both sides, right then left. Start Faceclaw after both have booted. Keep the Bluetooth adapter on and leave the saved Lab Mode identities intact across the two boots. Restore the previous phone profile and HCI logging setting at teardown.

**Trial 135 passed saved-bond reconnect on the physical pair on December 1, 2026.** Both scoped application writes matched all 65,536 bytes, preserved the bootloaders and left the OTA flags clear. Each temple recorded one completed pairing and one MRAM commit with zero write failures. The right-side reboot recovered without reopening Faceclaw. The left-side reboot required reopening Faceclaw after its retry stalled. Both stages re-encrypted both links without new SMP pairing and acknowledged a fresh stereo frame. After back-to-back recovery boots with Faceclaw stopped, both links encrypted and acknowledged Home 5.911 seconds after app launch. The wearer saw Home on both lenses. The two boot-local reports sampled before the combined run showed zero new pairings and zero bond commits since their individual reboots.

Between stages, a Q25 adapter restart stalled before GATT connection. The case's bilateral reset command returned its expected banner and Faceclaw recovered after reopening, but the left readback still contained its first-boot bond commit. Use the verified per-temple route for the combined check. Simultaneous reset, measured power removal and hardware forget/re-pair remain open. The development pair remains installed. [Trial 135 receipt](evidence/hardware-linux-q25-persistent-bond-reboot-135.json)


## 21.78. Reconnect after the charging-case restart with Faceclaw open

Keep the installed MRAM development pair from Trial 135 and its saved Q25 Lab Mode bonds. Start a non-PTY Android HCI capture and app log, then require bilateral authentication and a fresh Home acknowledgment before cueing the wearer. With both temples seated, use Even's documented charging-case restart by unplugging and reconnecting the case USB power three times within seven seconds. Confirm alternating white and orange on the case indicator. Keep the Q25 Bluetooth adapter on and Faceclaw open throughout the measured interval. Check that the same app process receives both encryption changes, bilateral authentication and a fresh Home acknowledgment without SMP pairing packets. Check the lenses after recovery. Reseat and use the pinned `verify-boot` route to collect `physical_reencrypted`, `physical_disconnects`, `physical_present_acks` and `bond_store_report` from the preceding application boot. Restore the original phone profile and HCI logging setting.

**Trial 136 passed unattended encrypted stereo recovery after the charging-case restart.** Both Q25 links timed out twice around the case sequence. The same Faceclaw process restored encryption, authenticated both temples and received both Home acknowledgments after each interruption. The last ACK arrived 6.005 seconds after the first pair of disconnects completed and 9.725 seconds after the second. The wearer saw Home on both lenses. No new SMP pairing exchange appeared. An adapter restart during setup required a verified recovery boot of both temples before establishing the baseline. The adapter and app process stayed up during the measured interval.

The case indicator and reset-sensitive RAM counters provide evidence of a firmware restart. Electrical power loss on the temple supply rails remains unverified. The development application remains installed. [Trial 136 receipt](evidence/hardware-linux-q25-case-restart-reconnect-136.json) · [Even case restart procedure](https://support.evenrealities.com/hc/en-us/articles/17132180024975-G2-Battery-Level-Shows-in-the-App)


## 21.79. Forget the Q25 Lab Mode bonds and try to pair again

Use the installed MRAM pair from Trial 135. Compare the two pinned trial identities with the Daily profile before removing them. Stop Android Bluetooth and remove exactly those two sections from its bond configuration. Verify the resulting file against the scoped removal before restarting Bluetooth. Keep both temple journals intact. Use `install.py verify-boot` on each side to check the installed application and start the temples cleanly. Capture Android HCI and run the address-scoped Q25 pairing helper. Require a fresh Pairing Request and Response, encryption, two successful Android bonds and fresh Lab Mode Home acknowledgments from both temples. Try each side independently if the normal sequential runner stops on the first failure.

**Trial 137 reproduced a fresh pairing failure after phone-side forget.** The Android API helper exited before removal and both trial records were still present. The scoped fallback verified the removal of exactly the two trial sections. The captured attempts reached GATT, started Faceclaw authentication and delivered a fresh SMP Pairing Request. The firmware did not return a Pairing Response. No fresh bond or stereo Home was verified. The installed application and its saved temple records were preserved, and the prior phone profile and logging settings were restored.

**Trial 138 reproduced the same failure with the Q25 awake and unlocked.** After Trial 137 left the two phone bonds absent, temporarily extend the screen timeout and use ADB to wake and dismiss the keyguard. Sample power and keyguard state throughout both sequential attempts. All 71 observations showed awake and unlocked. Each temple received one fresh Pairing Request and sent no Pairing Response. The original screen timeout, profiles and capture setting verified after cleanup. OpenCFW stayed installed. [Trial 138 receipt](evidence/hardware-linux-q25-awake-forget-repair-138.json)

The leading code hypothesis is in `cordio_session_auth()` and `cordio_session_smp()`. A matched saved identity can take the fast security-request path before an ephemeral pairing key is prepared. The SMP ingress handler requires that key before it forwards packets. See [21.80](#2180-repair-a-saved-peer-that-starts-fresh-pairing) for the Blackwall comparison and the physical RAM check. [Trial 137 receipt](evidence/hardware-linux-q25-forget-repair-137.json)


## 21.80. Repair a saved peer that starts fresh pairing

In Blackwall, use the read-only Android emulator and MRAM transport from [21.74](#2174-exercise-the-apollo510-mram-bond-backend-through-reset). Add `--expect-phone-forget` to the discovery check. It first verifies saved-key reconnect across a guest reset, forgets the two Android bonds in Settings with both temple journals untouched, then pairs again and repeats the encrypted reboot check. Capture the replacement commit counters from the guest trace.

**The December 1 Blackwall baseline did not reproduce the physical symptom.** The original guest code passed fresh pairing and encrypted reconnect after reboot. After phone-only forget, the controller reported unresolved random peer addresses where the saved-key control had used the peer identity. Both new bonds committed. That path never exercises fresh pairing from a matched saved identity.

On the physical pair from Trial 135, build with the same pinned inputs and `--seed-ram-bonds --pair-index 130 --awake-touch --panel-crystal-delays --no-forced-disconnect --run-ticks 1800 --touch-wait-rx --touch-wait-cmdact`. Load only into ITCM. The firmware reads the existing MRAM journal into its volatile store and reports how often a matched peer starts fresh pairing. Clear only the two trial addresses from the Q25 before the test. Collect Bluetooth metadata and read both RAM reports through the case. Release to the installed pair, remove any temporary phone bonds for those same addresses, and restore the prior phone profile, screen timeout and HCI capture setting.

The first seeded RAM build initialized an ephemeral key when its saved peer sent a fresh Pairing Request. It sent a Pairing Response and reached the DHKey check on the right. The right then sent Pairing Failed with reason `0x0b` on the captured attempt. The corrected build keeps the resolved identity for looking up the bond and supplies the over-the-air addresses from the enhanced connection event to Cordio for fresh Secure Connections pairing. The saved-key path still begins without generating an ephemeral key.

**Trial 139 passed fresh pairing from the saved identity and encrypted stereo in RAM.** Both physical temples prepared exactly one fresh pairing from the saved peer and committed one replacement in their volatile copy. The first sequential run verified both bonds but stalled when the app attempted to reconnect. An app-driven concurrent attempt produced frame acknowledgments on both sides with encryption on only one side. The final sequential run paired both sides, then reopened Faceclaw after its first connection attempt stalled. The HCI trace recorded a new encrypted link per side without a further SMP Pairing Request. Faceclaw authenticated both links and received matching Home acknowledgments. The wearer saw Home on both lenses and reseated the pair. The installed application remained in place. The installed validation follows in [21.81](#2181-verify-mram-bond-replacement-after-an-installed-upgrade). [Trial 139 receipt](evidence/hardware-linux-q25-seeded-forget-repair-139.json)


## 21.81. Verify MRAM bond replacement after an installed upgrade

Use the previous MRAM images from [Trial 134](#2176-replace-the-hci-and-panel-source-rewrites) and the candidate from [Trial 139](#2180-repair-a-saved-peer-that-starts-fresh-pairing). With both temples seated, verify both previous installs with the pinned Rev 45 recovery image and the `verify-boot` operation. After authorization, run `install.py install SIDE --pair CANDIDATE --upgrade-from PREVIOUS --rollback REV45 --out AUDIT` on the right and then the left. Verify normal boot after each upgrade. The upgrade writes the 65,408-byte immutable application prefix in vector-last order. It verifies the prior image, the complete written range, the bootloader, the clear OTA flag, and the journal checksum before and after the write. The 128-byte journal is outside the backup and write range. The Rev 45 rollback operation still restores the full prefix.

Use regular Faceclaw Lab Mode and the two development identities. Keep the Q25 awake. Clear only those two phone records and leave the preserved temple journals in place. Pair in sequence and require Android to report both bonds, then require encrypted bilateral Home. Stop Faceclaw and invoke `verify-boot` for each temple, collecting the boot-local pairing and save counters before releasing normal boot. Require one successful commit per side with zero failed writes. Reopen Faceclaw on the same phone bonds after both boots. Require encryption on both links, zero new SMP Pairing Requests, fresh bilateral Home acknowledgments and the wearer check when available. Restore the prior phone settings and keep the resulting development bonds available for the next Lab Mode session.

**Trial 140 passed persistent bond replacement and encrypted stereo after reboot.** Both upgrades verified all 65,408 written bytes, preserved the original journal checksums, and passed normal boot with the recovery bootloaders unchanged and OTA flags clear. The right upgrade process stopped after the writer acknowledged 26,624 body bytes. Normal case firmware returned. The replacement transaction verified the intact original vectors, the acknowledged candidate bytes, the unchanged original tail, and the one potentially in-flight writer block against the two pinned images before completing the vector-last write. The left upgrade completed on its first attempt.

Android freshly paired both temples in sequence. Faceclaw needed one reopen before the first stereo Home. Readback recorded one new bond and one successful MRAM commit per temple with zero write failures. After both recovery boots, the first Faceclaw launch on the same Q25 bonds restored encryption on both links and acknowledged a fresh Home frame without any new SMP pairing exchange. The wearer saw Home on both lenses and reseated both temples. [Trial 140 receipt](evidence/hardware-linux-q25-installed-bond-replacement-140.json)

### Follow-up after parity

#### Direct Neural Band connection

The physical baseline is Neural Band to Android to the two G2 temples. Android handles gesture classification and app actions. [Trial 098](#2235-check-the-real-neural-band-system-menu-in-regular-lab-mode) verified the wearer-visible menu path. The [R1 fixture](#1814-encrypted-accessory-reconnect-and-android-fixture-acceptance) verified that the virtual right temple can maintain an encrypted accessory link alongside both phone links and forward ring events to Android. Direct Neural Band enrollment, protocol support and physical link coexistence on G2 remain unverified.

Start with a gesture-only workload and local wake or a local menu action. Compare the current phone relay with a direct connection to the right temple using the same gestures, display timing and brightness. Capture battery draw separately on the phone, right temple and Band where measurable. Compare idle and active use, gesture-to-display latency, missed gestures, and stereo link stability. For phone-owned actions, also test straight-through forwarding to the existing Faceclaw route. Treat a phone power saving, a total energy saving, and phone-independent wake as separate hypotheses. Defer continuous motion, pointing and handwriting to their own workloads.

## 22.49. Check physical microphone pickup through Apollo PDM0

Keep both temples seated and place the glasses near the right PC speaker. Use the pinned Linux recovery checkout and the installed development images from [Trial 140](#2181-verify-mram-bond-replacement-after-an-installed-upgrade). The PDM runner checks the case, recovery bootloader, clear OTA flag, immutable installed application prefix for the selected side, and probe image before selecting a one-time ITCM boot. Readback releases the temple to its installed application. The probe samples the PDM0 mono-left lane in 32 quarter-second windows and stores sample counts, extrema, FIFO flags, and two frequency measurements. It sends no audio over Bluetooth.

From the firmware checkout, with the [physical bench environment](firmware/standalone/hardware/README.md) set up, generate the test stimulus and select the analog stereo sink from `wpctl status`.

```bash
firmware_root=$PWD
probe=$(mktemp -d)/pdm
bash firmware/standalone/hardware/power/build.sh "$probe" pdm
probe_sha=$(sha256sum "$probe/faceclaw.bin" | cut -d' ' -f1)
python3 - "$probe/tones.wav" <<'PY'
import math
import struct
import sys
import wave

rate = 48_000
with wave.open(sys.argv[1], "wb") as audio:
    audio.setparams((2, 2, rate, 0, "NONE", "not compressed"))
    for frequency in (0, 1000, 0, 1750, 0):
        frames = bytearray()
        for sample in range(rate):
            ramp = min(1, sample / 480, (rate - 1 - sample) / 480)
            right = round(4000 * ramp * math.sin(2 * math.pi * frequency * sample / rate))
            frames.extend(struct.pack("<hh", 0, right))
        audio.writeframes(frames)
PY

export PYTHONPATH="$FACECLAW_RECOVERY/tools:$PYTHONPATH"
cd "$FACECLAW_RECOVERY"
python3 "$firmware_root/firmware/standalone/hardware/power/run.py" "$probe" right \
    --probe pdm --image-sha256 "$probe_sha" --installed-image "$right_installed_image" \
    --tone-file "$probe/tones.wav" --tone-sink "$analog_sink"
```

For acoustic acceptance, require the two frequency peaks to occur in order about two seconds apart with lower amplitudes in the surrounding quiet windows. A completed report and correct FIFO rate qualify the peripheral timing. The codec I2S channels, physical microphone count per input path, real LC3 encoding, and downstream Faceclaw voice capture need their own hardware checks.

**Trial 141 verified FIFO timing. Acoustic pickup remains open.** Both right-temple PDM edges and the left temple’s reference edge produced all 32 windows with no FIFO errors. The right runs measured 3,906–3,908 samples per 250 ms and the left measured 3,920–3,921. After the first window’s startup transient, every sampled window had extrema of −1 and 0 and neither test frequency rose above the analyzer’s reporting floor. The `pdm-rail` variant enabled the shared GPIO134 sensor supply on the right during capture. It also showed no tone and stopped yielding samples during window seven, with the crystal timer still advancing. The `pdm-right` variant selected the opposite PDM edge on that same temple.

Two early attempts received only 13 of 16 case UART header bytes during readback. Reopening the normal case console for fresh contact telemetry before requesting the bridge restored repeatable readback. The right temple’s legacy RAM board cookie was stale under this boot path. The working runner establishes the side from the case route and checks the exact Trial 140 bootloader and immutable side-specific application prefix before selecting the RAM boot. Both temples were released to installed OpenCFW. [Trial 141 receipt](evidence/hardware-linux-pdm-acoustic-141.json)

Confirm the codec pin routing before trying the GX8002-to-I2S0 path. Public board research describes the codec as the I2S clock master and Apollo I2S0 as the slave receiver. The required board mux and a bounded capture of either tone from that path remain unverified. [G2 audio hardware notes](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/main/g2/docs/reference/findings-hardware-drivers.md) · [Apollo510 PDM HAL](https://github.com/zephyrproject-rtos/hal_ambiq/blob/aadddfa0412cfe931d507515448ba2a84c998933/mcu/apollo510/hal/am_hal_pdm.c)

### Confirm PDM pickup with its microphone supply

The published G2 PDM driver enables GPIO143 before starting the peripheral. The earlier GPIO134 comparison exercised the shared sensor supply. Reuse the Trial 141 command with `pdm-powered` as the build target and `--probe pdm` for readback. The image temporarily drives GPIO143 high and restores the saved GPIO state before stopping. Compare the right temple with playback against a second run without the two tone arguments. Run the left temple with its matching installed image. Exclude the first 250 ms from acoustic comparisons to allow the PDM filter to settle. [Pinned upstream PDM driver](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/b83261fc80b8cf805959b57137645cb6e8484913/g2/src/apollo-main/drivers/codec-host/drv-pdm/drv_pdm.c)

The same upstream revision specifies I2S0 slave routing for the separate GX8002 stream. GPIO100 is BCLK, GPIO102 is WS, and GPIO101 is DATA. The function selector is 9 on all three. Apollo should receive those signals from the codec. The UART3 pin pair still needs confirmation before running a version query or enabling codec output. [Pinned G2 I2S board function](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/b83261fc80b8cf805959b57137645cb6e8484913/g2/src/apollo-main/drivers/codec-host/codec-i2s/codec-i2s-clock-enable/enable.c)

**Trial 142 detected both tones on each temple.** The right temple completed 32 windows and its two post-startup peaks were 64.02 and 48.50 PCM counts, eight windows apart. In the right control with no playback, both bands peaked in the same window at 7.82 and 11.94 counts. The first left run detected both frequencies before its FIFO stopped filling during the fifteenth window. A repeat completed all 32 windows and detected both tones again. The reason for the initial left cutoff remains open. This qualifies one PDM input lane per temple under a docked speaker stimulus. The separate I2S capture, individual microphone routing, encoding and live Faceclaw voice path remain open. Both temples returned to installed OpenCFW. [Trial 142 receipt](evidence/hardware-linux-pdm-powered-142.json)

### Identify which microphone inputs feed the voice stream

Even documents four physical microphones, a single 16 kHz stream, and signed 16-bit mono PCM at the SDK boundary. The SDK format establishes compatibility for the app. The physical Rev 45 check below measures the transmitting link and acoustic response at four positions. Individual capsule contributions remain open. [Even G2 hardware description](https://www.evenrealities.com/en-MT/blogs/even-insider/how-we-shaped-even-g2-from-the-outside-in) · [EvenHub SDK overview](https://hub.evenrealities.com/docs/get-started/overview) · [EvenHub audio API](https://hub.evenrealities.com/docs/enterprise/evenhub#microphone-audio)

OpenCFW's recovered drivers describe separate GX8002 I2S and Apollo PDM paths. The pinned g2flash patch describes two microphones per temple and a stock codec callback with two interleaved S16 samples per frame at 16 kHz. It describes the recovered stock fallback analyzing that pair for signal-strength ratio and direction, then averaging it for mono LC3. Its optional raw PCM extension exposes the temple pair before the average and carries timing metadata for phone-side alignment. The patch cites firmware 2.2.6.10 and 2.3.0.24. The recovered path provides a reference for the standalone implementation. Individual microphone mapping, channel order and cross-temple participation under installed Rev 45 remain open. [OpenCFW audio drivers](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/main/g2/docs/reference/findings-hardware-drivers.md#audio-capture-drivers-drivercodecdrv_gx8002bc-driverpdmdrv_pdmc-drv_pdm_productionc) · [Pinned g2flash microphone patch](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/mic_control.c#L8-L36)

Trials 156–159 took audio from the right GX8002 through I2S0, averaged the two signed halfwords of each received word and encoded the resulting mono PCM. Trials 142 and 143 established acoustic pickup on one PDM input lane per temple and both analyzed lanes of the right I2S receiver. Individual capsule contribution and the stock interleaved sample layout remain unverified on our bench. The simulator timing test injects already encoded LC3 and supplies no microphone-routing evidence. [Live capture implementation](firmware/standalone/hardware/stereo/gx8002-live.c) · [Live capture receipt](evidence/hardware-linux-q25-live-mic-156-159.json) · [Simulator timing receipt](evidence/android-mic-timing-stereo.json)

#### Verify the Rev 45 PCM path in Renode

The CPU-only fixture runs the exact application image restored in Trial 160. It runs the image's C data initializer, then feeds four 800-frame interleaved S16 buffers to the stock codec dispatcher. The fixture stubs the RTOS clock and captures the completed notification at the BLE send boundary. The microphone bus, radio, and second temple are outside this fixture. [Emulator receipt](evidence/renode-rev45-mic-path.json)

All 800 encoder-input samples in each case matched the sum of the two channels after dividing each signed sample by two with truncation toward zero. Rev 45 produced five 40-byte LC3 frames in each 205-byte notification. Host liblc3 decoded all four groups as 800 samples of 16 kHz mono. Swapping the channels preserved the LC3 audio bytes and flipped the direction for the two-sample lag from +17° to −17°. With a stock callback registered in codec slot 0, the dispatcher delivered the full 3,200-byte interleaved buffer byte for byte and bypassed the mono encoder. This verifies the pre-mix callback that the raw PCM extension uses. The extension's live forwarding and the participation of all four physical microphones in the stock voice stream remain open.

```bash
python3 firmware/standalone/rev45-mic-emulator.py --renode "$renode" \
  --rev45 "$rev45" --output "$(mktemp -d)/rev45-mic.json"
```

#### Check the stock peer record and distinguish the raw extension

The pinned Rev 45 image registers inter-temple record `0x010c` to the unmodified stock audio handler. In Renode, a one-byte input and a 1,537-byte input with the same first byte produced the same one-byte type-8 audio queue message. Changing only that first byte changed the queued value. This confirms the record carries peer audio control on this build. The two-channel LC3 encoder test above takes its input before BLE and confirms the local mix. Other physical routing remains unmeasured. [Renode receipt](evidence/renode-rev45-mic-path.json)

The g2flash commit used to build Rev 45 registers a PCM callback on each armed temple and sends that temple's interleaved `SM` frame to its BLE notification facade. The callback limits the PCM payload to 1,600 bytes, sets the truncation flag if necessary, and issues one facade call. It has no record-splitting or per-temple retransmit loop. A 3,200-byte two-channel callback therefore supplies at most 400 of its 800 sample pairs to that call. Successful forwarding of both pairs and packet handling on the physical links remain open. The separate Glassly fork added an opt-in four-channel LC3 path that relays the right pair to the left through `0x010c` and uses one phone link. That implementation is separate from our pinned Rev 45. [Rev 45 g2flash source](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/mic_control.c#L286-L342) · [Glassly relay source](https://github.com/tetramo-labs/g2flash/blob/ed131d1db14acf74c79380fb5dca699111dd2072/patches/mic_control.c#L618-L651)

#### Next physical microphone checks

1. Record a Rev 45 reference on the Q25 with both BLE links connected and Voice Input set to the glasses. Keep Rev 45 installed. Log the transmitting temple, packet counters and timestamps, and the decoded mono audio. Use the [local capture fixture](#decode-the-synthetic-microphone-stream-in-regular-faceclaw) and leave raw audio and HCI logs in the bench output directory.
2. With the glasses and source held in a repeatable position, record a quiet control and play the same short tone at each of the four microphone positions in turn. Repeat the positions in reverse order. Compare tone energy and any reported direction against the controls, and record which link delivered the audio. A response near a microphone position shows acoustic pickup in that trial. If sound leakage prevents attribution to an individual capsule, leave the mapping open and plan a RAM-only capture of the two pre-mix channels per temple.
3. After the reference, compare the standalone live microphone in RAM on the same two Q25 links while stereo writes are paused and active. Hold the input, app route and BLE settings steady, and verify the presence or absence of display writes in the sampled windows. Compare firmware counters, Android HCI arrivals, and app decode counts. Report missing counters and gaps over 90 ms separately. The [simulator comparison](#compare-microphone-timing-during-stereo-writes) is the fixture baseline. Finish the wearer speech check once the physical route and pacing are repeatable.

#### Capture installed Rev 45 audio at four microphone positions

**Passed December 2, 2026.** Regular Faceclaw Daily on the Q25 acknowledged microphone enable and disable and decoded 120 quiet groups in six seconds. HCI showed both temple links, with the 205-byte voice notifications arriving on the left link. The quiet and all four tone windows contained 622 groups total, with consecutive counters, zero LC3 decode errors and a maximum arrival gap of 72 ms. The decoded 16 kHz mono stream contained the 1 kHz tone at every tested position. Median 1 kHz amplitude was 3.49 PCM counts in quiet, 1,186.41 and 1,336.33 near the two left openings, and 2,467.74 and 915.80 near the two right openings. These are brief, uncalibrated position measurements. Acoustic leakage and changes in orientation leave individual capsule contribution and cross-temple mixing unresolved. The reverse-order repeat remains open. [Physical baseline receipt](evidence/hardware-q25-rev45-mic-baseline-dec02.json)

Keep Rev 45 installed and connect both saved temple links to regular Faceclaw. Temporarily enable full Bluetooth snoop on the Q25 and reconnect before measuring so the capture includes address-to-handle mapping. Use the local transcription route for app capture and record the quiet Voice Input acknowledgments and stats. Copy the snoop file to a private temporary path on the phone before pulling it with ADB. Remove that temporary copy. The stock build kept delivering audio notifications between voice dialogs. For each tone, timestamp playback against the phone clock and extract the complete incoming ATT notifications with a 205-byte value on the known temple links. The stock handle in this run was 0x0864. Decode the first 200 bytes as five 40-byte LC3 frames, use byte 204 as the rolling counter, and compare 1 kHz amplitude in the interior of the tone against the quiet window. The receipt records direction metadata as reported by firmware. Restore the Daily voice settings and snoop state when finished. Keep raw audio and HCI captures local.

### Verify the GX8002 control link and I2S receive

Use the pinned Trial 140 right-temple image and the same bench setup as the PDM check. Build the target `codec` and use `--probe codec` for a version-only query. The codec uses Apollo UART3 function 5 on GPIO69 (RX) and GPIO73 (TX), at 115200 baud. The silicon pin map establishes the direction of the two pads. The upstream board source supplies the pair and the codec power sequence uses GPIO134, GPIO143 and GPIO146. The query uses command `0x0102`. Validate the header and body CRCs and the version reply command `0x0202`. The reply has its own sequence counter. [Pinned G2 UART board data](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/b83261fc80b8cf805959b57137645cb6e8484913/g2/src/apollo-main/hal/S1-drivers-hal-ble-data/board_data.c) · [Ambiq Apollo510 pin and register definitions](https://github.com/zephyrproject-rtos/hal_ambiq/blob/aadddfa0412cfe931d507515448ba2a84c998933/CMSIS/AmbiqMicro/Include/apollo510.h)

For capture, choose build target `codec-i2s` for 32-bit slots or `codec-i2s-16` for 16-bit slots. Use `--probe codec-i2s` and the resulting image hash. Add two seconds of silence before the Trial 141 stimulus to allow the codec to start before the tone windows. Keep both temples seated and use the same right PC speaker. The load is one-time ITCM and the runner checks the installed prefix and bootloader before starting. The probe opens DMIC, enables codec output, samples the two I2S0 receive lanes for eight seconds and requests output-off. Verify the `0x010f` acknowledgment in both directions, the ordered frequency peaks on each lane, and the empty FIFO during the 250 ms check after stopping. The codec replies to output control with `0x010f` on this unit.

Live Faceclaw input requires a sustained codec capture plus LC3 encoding and the existing mixed-audio notification. Verify the negotiated right-link ATT MTU too. The 205-byte notification value requires at least 208 bytes of ATT MTU, and the standalone mixed path already suppresses it below that size. The fixture supports 220. [Mixed microphone fixture](#187-android-mixed-microphone-transport)

**Trial 143 passed the right-temple GX8002 control and acoustic receive checks.** UART3 returned codec version 0.0.2.3 with verified header and payload CRCs. The DMIC open and I2S output-on and output-off commands were acknowledged. Both receive lanes detected 1 kHz and 1.75 kHz two seconds apart in the 32-bit slot run. After output-off the FIFO stayed empty for 250 ms. The DMIC close command returned no acknowledgment. Both the codec GPIO state and the recovery case route were restored and the temple was released to its installed application.

The polling probe observed about 15.89 kHz on WS and delivered about 7.94 kHz per receive lane. Its low word halves ranged from −7 to 0. The 16-bit slot comparison delivered a similar FIFO cadence with zero signal in the analyzed high halves. Production-rate receive and full word packing remain open. The two receive lanes do not identify the physical microphone elements. [Trial 143 receipt](evidence/hardware-linux-gx8002-i2s-143.json)

### Measure the GX8002 quiet control

**Trial 144 passed the matched no-playback check.** Repeat the Trial 143 32-bit-slot capture with the same RAM image and both temples docked, omitting `--tone-file` and `--tone-sink`. The owner reported light PC fan noise. Discard the first 250 ms for filter startup. Both lanes completed all 32 windows. The median quiet window peak was 90 and 92 PCM counts. The maximum was 135 and 202 counts. Neither lane showed the ordered test-tone pattern. Across both lanes, Trial 143's peaks were 52.4–52.9 dB higher at 1 kHz and 58.9–60.5 dB higher at 1.75 kHz. These are relative peak comparisons in the two measured bands. The test used no calibrated acoustic reference. The I2S FIFO stayed empty for 250 ms after the output-off acknowledgment. The case route was restored and the right temple returned to installed OpenCFW. [Trial 144 receipt](evidence/hardware-linux-gx8002-i2s-quiet-144.json)

### Measure the GX8002 DMA cadence and encode LC3 on the temple

Use the Trial 143 pinned right-temple bench setup. In Trial 145, `codec-i2s-untagged` omitted the channel-register read and continued to receive one data word per wire frame in total. Use `--probe codec-i2s` for that comparison. The sustained word-order probe used build target `codec-i2s-words`, `--probe codec-i2s --i2s-word-stream`, and the Trial 143 tone file. It matched 79,300 words to 79,301 WS rising edges and detected both frequencies before the codec stopped producing WS after about five seconds. The reason for that early stop remains open.

Build and run `codec-i2s-dma` for the bounded DMA probe. Without a programmed watermark, the DMA stayed pending and wrote no words despite active WS. Setting `RXUPPERLIMIT` to Ambiq's documented 32-sample watermark produced four full 800-word blocks in 1,703–1,704 crystal ticks each, about 52 ms from receiver reset. Each block saw 826–827 wire frames including the watermark tail. The ordered PCM path is approximately 15.89 kHz. The two groups in the earlier polling report are interleaved subsets of those words. [Pinned Apollo510 I2S HAL](https://github.com/zephyrproject-rtos/hal_ambiq/blob/aadddfa0412cfe931d507515448ba2a84c998933/mcu/apollo510/hal/am_hal_i2s.c)

Run `bash firmware/standalone/hardware/power/build-lc3.sh OUT NEWLIB_SYSROOT LIBLC3_CHECKOUT synthetic` and use `--probe lc3` with the resulting image hash. This bench used the signed Arch ARM newlib package `4.6.0.20260123-1` extracted to a temporary sysroot with no system installation. The runner decodes using Linux `liblc3.so.1`. Trial 146 produced five 40-byte LC3 frames from a synthetic 1 kHz signal. The decoder returned all 800 samples and the settled tone energy fraction was 0.9988.

Run the same build command with `codec` as the final argument and `--probe codec-i2s-lc3` with a four-second steady 1 kHz right-channel tone. Trial 147 encoded the third DMA block using nominal 16 kHz PCM and 10 ms LC3 frames. The first run selected the upper halfword only and decoded near silence. The trace showed that the active signal can land in either halfword when the receiver is restarted. The successful run averaged the two halves, encoded all five frames in 52–55 crystal ticks each, and decoded 800 samples with a dominant 1003 Hz tone and a 0.9936 tone energy fraction. The output-off check stayed empty and installed OpenCFW was released. This probe resets capture between blocks. Continuous DMA and live Q25 transport remain separate gates. [Pinned liblc3 release](https://github.com/google/liblc3/tree/96a3af0beb5487aca3b98a4b992a539a1f6d80d1) · [Trials 145–147 receipt](evidence/hardware-linux-gx8002-lc3-145-147.json)

### Queue consecutive I2S DMA blocks while encoding

Build `codec-i2s-queued` and use `--probe codec-i2s-dma`. This uses two alternating buffers and leaves the receiver enabled between blocks. Trial 148's first attempt received one full block and reached completion while the next-descriptor latch was still occupied. Clearing the DMA completion status and waiting for the latch to clear before reusing the buffer produced four full blocks in one capture. After the initial watermark interval of about 52 ms, the next three blocks each completed in about 50.4 ms.

Use `build-lc3.sh OUT NEWLIB_SYSROOT LIBLC3_CHECKOUT codec-queued` with the same steady tone and `--probe codec-i2s-lc3`. While the fourth DMA job ran, the right temple encoded five frames from the third block. The fourth block also completed with 800 words and within the same 50.4 ms interval. All 800 decoded PCM samples arrived at the PC and the dominant tone was 1003 Hz. This qualifies four consecutive blocks in the bare-metal probe. Longer continuous capture alongside active BLE and display deadlines remains open. The probe released installed boot. [Trial 148 receipt](evidence/hardware-linux-gx8002-queued-dma-148.json)

### Verify sustained queued microphone DMA

Use the Trial 143 bench setup with both temples docked. Build `codec-i2s-queued-long` using the power probe build script and run the right temple with `--probe codec-i2s-dma --i2s-long-dma`, the image hash and the pinned installed image. Require 128 consecutive full 800-word blocks, an output-off acknowledgment and an empty FIFO after stopping.

**Trial 150 passed.** The right temple captured 102,400 words in 211,298 crystal ticks (6.448 seconds) with zero short blocks. The five-second cutoff from Trial 145 did not reproduce with queued DMA. The output-off acknowledgment and empty FIFO check passed, and the probe released the right temple to installed OpenCFW. This was a docked capture with no controlled speaker playback. Sustained LC3 encoding and BLE delivery alongside Faceclaw remain open. [Trial 150 receipt](evidence/hardware-linux-gx8002-sustained-dma-150.json)

### Qualify the Q25 audio ATT MTU

The right link must negotiate at least 208 bytes before it can carry the 205-byte mixed-audio value. For a RAM preflight, add `--audio-mtu-check` to the physical stereo build with `--seed-ram-bonds --pair-index 130` and the pinned stereo dependencies. The probe raises only the right ATT ceiling to 220 and records the central's offer and effective MTU in readback.

**Trial 149 did not reach MTU exchange.** In both regular-app attempts the Q25 opened Daily and made no Lab connection attempts. The direct Android GATT attempts found the selected address unbonded or timed out waiting for a callback. More importantly, every right RAM readback reported transport startup error 1. The display entry point rejected the legacy board cookie and returned before BLE startup. This is consistent with the stale cookie already observed in Trial 141. Before further hardware runs, establish board identity with the verified case route, bootloader and immutable installed application checks used by the microphone probe. The trial released every RAM load to installed firmware and restored the Q25 settings. [Trial 149 receipt](evidence/hardware-linux-q25-audio-mtu-149.json)

### Encode a sustained microphone capture on the temple

Reuse the Trial 150 bench setup and the compiler, newlib and liblc3 pins from Trial 146. Build with `build-lc3.sh OUT NEWLIB_SYSROOT LIBLC3_CHECKOUT codec-queued-long`. Run the right temple with `--probe codec-i2s-lc3 --i2s-long-dma`, the image hash, the pinned installed image and a nine-second 1 kHz right-speaker tone. This probe retains one encoder context across all blocks and captures the final five encoded frames for host decoding.

**Trial 151 passed.** The right temple captured all 128 DMA blocks in 6.448 seconds and encoded 640 frames without an encode error or a short DMA block. The longest measured LC3 frame took 53 crystal ticks, about 1.62 ms. The PC decoded 800 samples from the final five frames and recovered the speaker tone with a 1008 Hz dominant peak and a 0.9947 tone energy fraction. The codec acknowledged output-off, the FIFO stayed empty and installed OpenCFW resumed. This qualifies on-temple capture and encoding for the measured run. The test did not exercise live BLE audio or speech recognition. [Trial 151 receipt](evidence/hardware-linux-gx8002-sustained-lc3-151.json)

### Verify physical Q25 ATT with a pinned RAM board identity

Build the pair with `--audio-mtu-check --seed-ram-bonds --pair-index 130 --awake-touch --panel-crystal-delays --no-forced-disconnect --run-ticks 12000` and the pinned stereo dependencies. For each selected RAM temple, pass its Trial 140 application to `hardware.py SIDE_DIR --installed-image INSTALLED_IMAGE` during boot and readback. The runner checks the selected case route, recovery bootloader and side-specific immutable application before loading RAM. This audio-only build uses that preflight for board identity and retains the usual PMIC initialization.

Prepare the temporary Q25 helper with `pair-q25.py TRIAL_DIR --prepare`. With regular Faceclaw stopped and the RAM trial in its boot phase, run `pair-q25.py TRIAL_DIR --audio-mtu`. This asks Android to negotiate ATT on the right address without starting a pairing request. Require at least 208 bytes, an unchanged Android bond state, and matching temple readback. Read back the right temple, release its installed boot and reopen Faceclaw.

**Trial 152 passed the direct GATT check.** The right temple reached BLE startup step 11 with zero transport errors. Android and the temple both reported 220 bytes effective, with a 517-byte central request. Android's bond state was unchanged. A separate regular-app attempt confirmed BLE startup on both temples but the app made four Daily connection attempts and zero Lab attempts. Both installed boots and the original Q25 settings were restored. Faceclaw receipt and decoding of live audio remain open. [Trial 152 receipt](evidence/hardware-linux-q25-audio-mtu-152.json)

### Verify physical LC3 notifications with Q25 GATT

Use the Trial 152 build and loader with `--audio-replay LC3_GROUP`. Generate the 200-byte group by importing `encode_lc3_tone()` from `firmware/standalone/android_input_check.py` and writing its return value to a local file. Prepare the same Q25 helper, stop regular Faceclaw, then run `pair-q25.py TRIAL_DIR --audio-replay` during the right RAM boot. The helper subscribes to control and render, sends the two EvenHub audio-control messages, and checks notification length, sequence and stop acknowledgment. Save its output locally. Each `audio_group=` line contains a Base64 value. Check that its first 200 bytes equal the fixture, its next four bytes are zero and its final byte is the counter. The PC can decode the five 40-byte LC3 frames per group at 16 kHz.

**Trial 153 passed.** The Q25 Android GATT helper received 20 consecutive 205-byte values, with counters 0–19 and exact LC3 payload matches. Readback confirmed one start, one stop, 20 notifications, 220-byte ATT and zero transport errors. Host liblc3 decoded 16,000 samples and recovered the 1 kHz tone with a 0.9986 energy fraction. The original bond state was unchanged and installed firmware resumed. This was a synthetic tone through physical BLE to Android GATT. Regular Faceclaw receipt and live microphone input remain open. [Trial 153 receipt](evidence/hardware-linux-q25-audio-replay-153.json)

### Decode the synthetic microphone stream in regular Faceclaw

Use the Trial 153 replay pair and the Trial 152 identity-verified loaders for both temples. Unlock the Q25 and use Faceclaw's native **Enter lab mode** action with the trial addresses. Wait for both app authentications, matching Home acknowledgments and 220-byte right ATT. Reopen the app after the native profile switch.

Trial 154 reached stereo and confirmed the app route. The Q25's selected on-device Moonshine model was incomplete. Voice Input returned before sending mic enable, and the right temple recorded only the cleanup disable. For Trial 155, reuse `transcription_fixture()` from `firmware/standalone/android_voice_check.py`. Forward the fixture's ephemeral loopback port to the Q25 using a scoped `adb reverse` mapping. While Faceclaw is stopped, set only the test profile's `voice.provider` to `whisper-server` and `voice.whisperServerUrl` to that loopback address. Launch the native Lab profile, tap **Voice input** on the phone, and capture the `FaceclawVoice` packet counters and the right RAM report. Remove the port mapping and use the native **Exit lab mode** action to restore the prior Daily screen. Verify the saved app preferences as well.

**Trial 155 verified decoding in regular Faceclaw.** The app acknowledged mic enable and requested the model list from the local fixture. The right temple sent 20 synthetic groups. Faceclaw decoded 19 groups with no decode errors or queue drops. It reported one missing group, 18 late intervals, a maximum gap of 225 ms and 19 right-arm diagnostic flags. The app currently expects the left arm for that diagnostic while still decoding right-arm packets. The fixture received no WAV upload. Both installed boots and the prior Q25 app preferences were restored. Live microphone capture, real-time pacing and transcription remain open. [Trials 154–155 receipt](evidence/hardware-linux-q25-faceclaw-audio-replay-154-155.json)

### Stream live right-temple microphone audio to the Q25

Use the Trial 152 verified board preflight and build arguments. Replace the synthetic replay option with `--audio-live LIBLC3_CHECKOUT --audio-newlib NEWLIB_SYSROOT` using the same liblc3 and ARM newlib pins as Trial 146. Only the right RAM image includes the live GX8002 and LC3 path. The loader verifies the installed side before selecting the one-time boot. The driver starts codec output on Faceclaw mic enable, uses two queued 800-word DMA buffers, and keeps one 16 kHz encoder state across packets. It stops output, restores the saved peripheral configuration, and clears capture on disconnect. The test uses the right PC speaker with the nine-second 1 kHz tone from Trial 151.

Start playback when running `pair-q25.py TRIAL_DIR --audio-replay` for a single-link control with the new live image. The helper emits Android callback arrival timestamps in nanoseconds and saves the corresponding Base64 audio groups to the local console capture. Require 20 consecutive packet counters, an ACK for mic stop and no gap over Faceclaw's 90 ms late threshold. Decode the five 40-byte frames from each group at 16 kHz and verify that the speaker tone is present. Use `--audio-fast-link` for the matched single-link high-priority and 2M PHY request. The original Trial 156 helper incorrectly failed after receiving its target 20 because one additional group was already in flight during mic stop. The current helper waits for the stop acknowledgment. The temple had acknowledged output-off.

Use the native Lab Mode Voice Input and the loopback fixture from Trial 155 for regular Faceclaw. Wait for matching Home acknowledgments and play the same tone before tapping **Voice input**. Use `q25-ack-snoop.py TRIAL_DIR --audio-timing` on the scoped Bluetooth capture to extract packet counters and times without printing payloads. Compare with the app's `FaceclawVoice` counters in the same time window and the temple's RAM readback. Restore the app profile, Bluetooth trace and both installed boots after the check.

**Trials 156 and 159 passed the single-link timing check.** Each delivered 20 consecutive live LC3 groups to the Q25 and recovered the 1 kHz tone with host liblc3. The maximum arrival gaps were 81.7 ms and 76.7 ms. Trial 159 confirmed 2M in both directions and saw the stop ACK. **Trials 157 and 158 delivered live audio to regular Faceclaw with both displays active, and missed the timing target.** Each produced a valid non-silent 16 kHz mono WAV at the local fixture. In Trial 158, the temple produced a DMA block every 50.23–50.54 ms with no short blocks. At the app's counter snapshot, the Android HCI trace already showed 27 arrivals, 30 missing counters and 26 gaps over 90 ms. The HCI median gap was 120 ms and the maximum was 136 ms. Faceclaw decoded 27 packets with zero decode errors or queue drops. The gaps are present before the app decoder. High priority and 2M alone did not reproduce them on one link. Dual links and stereo work have not yet been separated. The wearer speech check remains open. [Trials 156–159 receipt](evidence/hardware-linux-q25-live-mic-156-159.json)

### Compare physical standalone microphone timing with display writes paused and requested

December 2, 2026. Both original Rev 45 application checksums passed before loading a fresh volatile RAM pair, using the archived live LC3 configuration with an unused pair index and RAM bond seeding disabled. The audio-MTU builder’s scratch copy relaxed the seed requirement, retaining the verified-board flag and 220-byte right ATT. The scratch loader checked the pinned full Rev 45 application and bootloader checksums before selecting the ITCM image. No MRAM write was used. Both new test bonds completed in sequence. Regular Faceclaw Lab Mode authenticated both lenses and rendered Home. [Physical timing receipt](evidence/hardware-q25-standalone-mic-cadence-dec02.json)

Use the same three-second right-speaker tone as the Rev 45 reference and hold the right temple at the lens-end position for both captures. Hide the clock and keep Home static. Native Transcribe captured 23 groups with 24 missing and 22 late before a display ACK timeout. To isolate the display workload, use the existing Android audio helper on the already connected right GATT link, with the Lab app still holding both links. Discover the existing services without requesting a new MTU or PHY. Send stop, wait 1.2 seconds, then start audio so the codec state is fresh. Play the first tone without inputs. For the second tone, scroll the launcher after playback begins. Use the same microphone stream across the two windows. Capture Q25 HCI and count completed incoming LC3 values and outgoing display writes by link. Trigger mic stop at the end and release both RAM boots. The temporary GATT client is used to control audio. The matched timing and host LC3 checks do not depend on the app’s decoder.

| Physical window | Audio groups | Missing counters | Gaps over 90 ms | Median / maximum gap | Display writes left / right |
| --- | ---: | ---: | ---: | ---: | ---: |
| Paused | 16 | 17 | 15 | 120 / 167 ms | 0 / 0 |
| Stereo requested | 19 | 25 | 18 | 120 / 135 ms | 0 / 5 |

The same two HCI links held throughout both measured 2.3-second windows. The sampled windows recovered the 1 kHz tone with zero host LC3 decode errors. Both lenses were scheduled in the active case. Only the right writes reached HCI, and the app later timed out awaiting the frame. The test reproduced the 120 ms cadence with zero display writes and established that active stereo traffic is unnecessary for the gaps. Sustained bilateral rendering under capture remains open. The right RAM readback reported 1,180 submitted LC3 groups from 1,180 completed DMA blocks with no short blocks. Recorded DMA periods were approximately 50.0–50.8 ms. Keep the captured controller arrivals separate from the firmware submission count. Both temples were released to installed Rev 45 and the Q25 profile and Bluetooth capture setting were restored.

### Match right-temple audio submissions and ACL credits to Q25 arrivals

**Passed December 2, 2026 at physical RAM scope.** The same 1 kHz tone ran with both Q25 Lab Mode links connected and zero display writes in the measured window. The firmware handed all 31 LC3 notifications for counters 0–30 to the right controller, with median submission spacing of 50.339 ms. Each submission completed over SPI in at most 2.502 ms. The Q25 received 16 of those counters at a median of 120 ms and a maximum gap of 135 ms. Within the temple's first-to-last submission interval, the controller returned 12 one-packet ACL credits with a median interval of 119.995 ms. Submitted packets awaiting a credit rose from 1 to 19. The full retained trace had 141 events and no omissions. The comparison locates the slowdown downstream of SPI submission and associates it with the controller's completion cadence. Credit accounting does not expose buffer occupancy, radio retries, or which packets were dropped over the air. [Physical correlation receipt](evidence/hardware-q25-right-mic-tx-credits-dec02.json)

Rebuild the [physical cadence pair](#compare-physical-standalone-microphone-timing-with-display-writes-paused-and-requested) with a fresh RAM identity and add `--audio-tx-trace`. The flag affects the right live-mic build. Use `hardware/stereo/hardware.py SIDE_DIR --rev45-image FULL_REV45_BIN` for the verified RAM boot and readback. The loader checks the pinned full installed application and recovery bootloader checksums. Start and stop the microphone with the same right-link bench client while the regular Lab Mode app holds both links. Keep Home static, replay the baseline tone and use `q25-ack-snoop.py --audio-timing` to verify both links and zero display writes. The readback result includes the right trace in `physical_session.audio_tx_trace`. Match kind 1 entries with incoming Q25 notification counters and compute completion intervals from kind 4 entries. The crystal counter uses 32,768 ticks per second. Compare intervals on their respective clocks. The compact entries retain the first 176 events and count omissions separately. Check retention before using the result. The first run retained aggregates but returned zero-filled entries from the inflate SRAM region. The repeat kept the compact entries with the boot-retained counters and preserved the audio stack allocation.

### Test a one-packet microphone credit limit in RAM

**Q25 capture and aggregate temple readback recorded December 2, 2026.** Add `--audio-credit-limit 1` to the [physical TX trace build](#match-right-temple-audio-submissions-and-acl-credits-to-q25-arrivals). When the right-link outstanding ACL count reaches one, the bench firmware skips the newly produced mic group and advances the source counter. This keeps the audio capture running while the controller returns credits. The gate applies to mic submissions and leaves control traffic through. The trace logs the policy skips as kind 6. Use the same tone, Lab Mode profile, static Home and right-link bench client. Verify both links and zero display writes over the 2.3-second comparison window. [Credit-cap receipt](evidence/hardware-q25-right-mic-credit-cap-dec02.json)

The Q25 received 13 mic packets at a 150 ms median gap and 180 ms maximum, versus 16 packets at a 120 ms median and 135 ms maximum in the uncapped reference. All 13 packets decoded and recovered the 1 kHz tone. The capped phone trace has 26 missing counters. The later aggregate readback showed 95 produced groups, 65 policy skips and 30 mic submissions over the full capture. The raw case response retained those counters, but most per-packet entries were invalid after the extended dock hold. Attribution of individual missing counters in the tone window remains open. The cap did not improve the Q25 arrival cadence.

The pair was initially held in Lab Mode at the owner's request. After both links dropped while docked, the owner approved readback and the handoff to the next RAM image. Both case routes were released. Rev 45 remained installed throughout. The raw captures stay local.

### Test zero peripheral latency on the right microphone link

**Physical Q25 RAM check recorded December 2, 2026.** Rebuild the uncapped [right TX trace](#match-right-temple-audio-submissions-and-acl-credits-to-q25-arrivals) with a fresh RAM identity and add `--audio-latency-zero`. Use the same 3-second 1 kHz tone, speaker placement, and right-link bench client with both Lab Mode links connected and no display writes. On mic enable the right temple requests zero peripheral latency while preserving the 15 ms interval and 5 s supervision timeout. Verify the successful HCI Connection Update Complete before the tone and correlate the same 0–30 counter span. Android accepted the update 819 ms before tone onset. Both links stayed on LE 2M with no transitions in the measured window. The left latency stayed at one. [Zero-latency receipt](evidence/hardware-q25-right-mic-latency-zero-dec02.json)

The right temple submitted 31 groups at 50.354 ms median spacing. The Q25 received 16 at 120 ms median and 135 ms maximum, matching the uncapped reference, with zero decode errors. Within the submission span, the right controller returned 12 single-packet credits at 120.056 ms median. Pending credit accounting rose from 1 to 19. Eliminating peripheral latency alone did not improve cadence under these conditions. Compare right-only and dual-link captures next with the same right-link interval, latency, PHY, and MTU. Both case routes were released after readback. No flash writes or dedicated Rev 45 return test were performed.

### Set the Milestone 22 microphone scope

Qualify one 16 kHz mono voice stream for Faceclaw. The current standalone implementation averages the right temple's two codec lanes into that one stream. Stereo or multichannel audio and cross-temple audio routing are deferred. Keep two-display stereo recovery, repeated mic start/stop and wearer speech as separate acceptance checks.

### Compare live mic with one and two BLE links

**Physical Q25 RAM check recorded December 2, 2026.** Use the uncapped [zero-latency image recipe](#test-zero-peripheral-latency-on-the-right-microphone-link) with a trial identity free on the Q25. Keep the Faceclaw app closed during this isolated transport check. Use the address-scoped Q25 GATT bench client to connect the left as an idle link and connect the right with ATT 220, LE 2M and the control and render notification subscriptions from `PairAudioReplay`. Start the mic once and wait for the right HCI update to the 15 ms interval and zero peripheral latency. Play the same 3-second 1 kHz tone, disconnect only the left GATT, then wait for controller-level disconnect before replaying the tone. Use the same right connection throughout. Score the 2.3-second window from 400 to 2700 ms after each tone starts. Verify that only the link count changes between windows and that no display writes occur.

The first bench run delivered all 45 groups in the dual-link window at 45.5 ms median and 76 ms maximum spacing. The right temple submitted those groups at 50.354 ms median and its controller returned 44 credits in that same submission interval at 45.013 ms median. Pending accounting peaked at two. The left idle link was at 40 ms. This setup did not reproduce the regular Faceclaw dual-link slowdown. In the attempted single-link window, Android reported the left GATT closed before the HCI disconnect, and the restarted mic produced no packets. Readback showed two capture starts, one output start, one successful output stop and failure code `DMIC_OPEN` on the second start. That run did not yield a valid right-only sample.

The unattended repeat kept both temples seated and the speaker setup fixed. It delivered 46 consecutive groups in each window with zero decode errors. The dual-link median and maximum gaps were 46 and 75 ms. The right-only values were 45 and 63 ms. HCI confirmed the same encrypted right link, LE 2M, ATT 220, a 15 ms interval and zero peripheral latency in both windows. The controller confirmed the left disconnect 3.354 seconds before the second tone. The mic produced 319 DMA groups in one successful start/stop cycle. The retained right trace matched the dual window and filled before the right-only window. The slower regular Faceclaw session also had an encrypted right link with the same settings. Its left link was at 15 ms with peripheral latency one and ATT 64. The first idle-left bench condition used a 40 ms link. [Controlled comparison receipt](evidence/hardware-q25-right-mic-link-ab-dec02.json)

A second unattended pass requested high connection priority and the 64-byte ATT exchange on the left, matching the left 15 ms interval, peripheral latency one, ATT 64 and LE 2M from the slower regular Faceclaw run. With both links connected, the right controller accepted all 39 firmware submissions in the matched span at 50.385 ms median spacing. The Q25 received 19, with 20 missing counters and a 120 ms median arrival gap. Sixteen credits returned in the submission span at 119.995 ms median and pending accounting reached 24. After the left controller-level disconnect, the same encrypted right link delivered all 47 groups at 47 ms median and 72 ms maximum. Faceclaw stayed closed throughout and no display writes were sent. The matched dual-link profile reproduces the slowdown before app decoding.

A third pass requested only high left connection priority. HCI saw the same left 15 ms interval and peripheral latency one, with no left ATT MTU exchange in the measured connection. With both links up, Android received 19 of 41 groups submitted at 50.354 ms median spacing. There were 22 missing counters, a 120 ms median arrival gap and a 136 ms maximum. The controller returned 17 credits in the matched span at 120.026 ms median. After the left link disconnected, the same right connection delivered 45 consecutive groups at a 45 ms median and 62 ms maximum. The larger left ATT MTU is unnecessary to reproduce the failure. The left interval and peripheral latency changed together between the healthy and slow configurations. Test a slower idle left profile during voice capture with both links connected, then restore the display profile and check a fresh stereo frame.

### Keep mono voice on both connected BLE links and restore stereo display

**Passed December 2, 2026 at physical RAM scope.** Use the [zero-latency live-mic build](#test-zero-peripheral-latency-on-the-right-microphone-link) from `a10f0ce`, pair index 110, with the temples seated. Back up the Q25 profiles and use regular Faceclaw Lab Mode with its normal Voice Input and a local transcription fixture. Require both Home presentation acknowledgments. Attach an address-scoped Android GATT client to the existing left connection. After Voice Input starts the right mic, call `requestConnectionPriority(CONNECTION_PRIORITY_BALANCED)` on the left. Verify the HCI update to 40 ms with peripheral latency five and keep the right at 15 ms with zero latency. Wait for the display to settle and replay the same right-speaker 1 kHz tone. Stop voice from the phone mirror, require the mic disable ACK and the fixture's mono WAV, then request `CONNECTION_PRIORITY_HIGH` on the left. Verify the left HCI update back to 15 ms with peripheral latency one. Long-press the phone mirror and compare the next frame's expected and acknowledged checksums on both lenses. Use the same two controller link generations throughout.

The settled 2.3-second tone window contained 46 consecutive right mic groups with a 46 ms median and 75 ms maximum arrival gap, zero decode errors and zero display writes. Across the full capture the app counted three missing groups before or during the profile transition. The post-update controller capture saw 159 consecutive groups with a maximum gap of 76 ms. The app uploaded a 4.4-second, 16 kHz mono WAV containing the tone. After restoring the left display profile, both lenses acknowledged fresh frames 6 and 7. The first fresh frame's acknowledgment ages were 353 ms right and 849 ms left. The original controller links remained up through display verification. This was a bench-driven priority change. Automatic priority switching, repeated mic starts, concurrent display updates during capture, and wearer speech remain open. [Physical receipt](evidence/hardware-q25-mono-slow-left-restore-dec02.json)

The [pre-start repeat](#slow-the-left-link-before-mic-enable) checks startup packet loss after moving the same priority switch ahead of mic enable.

### Slow the left link before mic enable

**Passed December 2, 2026 at physical RAM scope.** Repeat the [connected mono check](#keep-mono-voice-on-both-connected-ble-links-and-restore-stereo-display) from `1b57e03` with fresh pair index 109. Keep both temples seated with the same speaker tone and the regular Q25 Lab Mode app. After both Home ACKs, attach the address-scoped GATT test client to the left, request balanced priority and wait for a successful controller update to 40 ms with peripheral latency five before tapping Voice Input. After the microphone stop ACK and local WAV upload, restore high priority and require 15 ms with latency one before accepting a new stereo frame. Capture all right audio notifications from the first mic enable to stop, including the startup counter.

The Q25 confirmed the slow left profile 4.166 seconds before the mic enable ACK. The right temple produced 88 groups and HCI received all 88 from counter 0 through 87, with a 47 ms median gap and 89 ms maximum. The prior mid-recording switch missed three counters. In the pre-start run the app decoded 87 groups before its final snapshot with zero reported misses, late packets, queue drops or decode errors. Its local endpoint accepted a 16 kHz mono WAV. Display traffic from the Voice Input startup UI overlapped part of the tone and both sides acknowledged it. After restoring the original left profile, Faceclaw staged a fresh frame from the voice flow. Both lenses acknowledged frame 5 on their original links, at 300 ms right and 613 ms left from their app frame starts. This was a bench-triggered profile change and one physical recording cycle. Automatic switching, repeated mic starts, sustained display traffic during recording and wearer speech remain open. [Physical receipt](evidence/hardware-q25-mono-left-prestart-dec02.json)

### Verify GX8002 shutdown order and repeat the mic start

**Shutdown passed and restart remains open.** Use the [zero-latency RAM audio build](#test-zero-peripheral-latency-on-the-right-microphone-link) with the same 1 kHz tone. Hold both Q25 links with the left idle at 40 ms and the right at 15 ms, latency zero, ATT 220 and LE 2M. With the address-scoped GATT bench client, enable the mic, capture the tone, disable the mic, wait three seconds, then repeat the same commands without disconnecting. Score the Q25 notification counters and read the right temple's mic and DMIC-close reports. The direct client removes the voice dialog from the restart check.

The output-off-first control captured a clean tone. It received no UART bytes for DMIC close, and the second start stopped at `DMIC_OPEN`. The revised driver sends DMIC close before output-off, following the [OpenCFW audio thread](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/apollo-main/drivers/codec-host/audio-thread-codec/thread_audio.c). The codec acknowledged close in a 20-byte response with command `0x020d` and status one, then acknowledged output-off. The first tone window contained 46 consecutive groups, with a maximum gap of 76 ms. The right temple received the second enable and again failed at `DMIC_OPEN`. The second window contained zero groups, while both controller links stayed up. Trace the next open request and response to distinguish a UART timeout from a rejected reply, and compare the microphone rail state between cycles. [Physical restart receipt](evidence/hardware-q25-mono-gx8002-restart-dec02.json)

### Trace the second GX8002 open and restore the codec GPIO bank

Repeat the [two-recording direct GATT check](#verify-gx8002-shutdown-order-and-repeat-the-mic-start) with `--audio-open-trace --audio-latency-zero`. Omit `--audio-tx-trace` to leave room for the codec trace with the normal stack reserve. The right readback contains two 12-word records with the GPIO output latch before start, at transmit and after restore, the device and audio power status, UART flags, the command result and the received header and status. Result 1 is a checked acknowledgment. Negative results distinguish a receive timeout, a UART error, a rejected header, a rejected body and a full transmit FIFO in that order.

The original GPIO addresses reproduced a second-open receive timeout with zero bytes returned. Both requests reached the transmit path, with the same UART flags and Apollo peripheral status. The saved GPIO value read zero even while the first recording worked. The Ambiq register map places GPIO128–159 output readback, set and clear at `0x40010430`, `0x4001044c` and `0x40010468`. The live driver was reading GPIO160–191 and clearing GPIO96–127. Update the live codec driver to save and restore the three supply pins in bank 4. [Ambiq GPIO bank definition](https://github.com/zephyrproject-rtos/hal_ambiq/blob/aadddfa0412cfe931d507515448ba2a84c998933/CMSIS/AmbiqMicro/Include/apollo510.h#L12544)

**Corrected GPIO run passed December 2, 2026.** Pair index 102 captured the original-address timeout. Pair index 101 used the corrected addresses and acknowledged both opens, both closes and both output stops. The three supply latch bits were clear before the first and second opens, set during each open and clear again after each restore. No analog rail voltage was measured. The GX8002 returned 20 bytes and success status for both opens. The right temple produced 172 DMA groups with no short blocks or driver error. The Q25 trace contained 84 and 81 consecutive groups starting at counter zero before the tone runner requested each stop, with maximum gaps of 74 and 77 ms. Both BLE link generations held. The regular app still needs a repeated-recording check on this build. The existing BLE credit-trace build also compiled with its stack guard and the codec trace disabled. [Physical GPIO restart receipt](evidence/hardware-q25-gx8002-gpio-restart-dec02.json)

### Repeat mono recording through the regular Faceclaw app

**Physical RAM check passed December 2, 2026.** Use the [corrected GX8002 GPIO build](#trace-the-second-gx8002-open-and-restore-the-codec-gpio-bank) at `7889f9f` with fresh pair index 100. Keep both BLE links connected in regular Q25 Faceclaw Lab Mode. Use the address-scoped bench helper to select and verify the 40 ms left interval before each Voice Input start. Stop from the phone mirror, check the local fixture received the WAV, restore 15 ms on the left, and dismiss the voice dialog with a mirror double-tap before the next recording. Play the same right-speaker tone in both recordings and retain the HCI counters from mic enable through stop.

Both cycles started at counter zero. Android HCI captured 86 and 92 consecutive groups, matching all 178 DMA groups in temple readback. Faceclaw decoded 85 and 91 groups before its final snapshots with zero reported packet loss, queue drops or decode errors. The first recording had two late intervals with a maximum gap of 120 ms. The second had no late intervals. The local endpoint received two non-silent 1.5-second WAV segments at 16 kHz mono, each with the 1 kHz tone. Temporary left priority changes were driven by the bench helper. Automatic priority switching in the regular app remains open. [Physical repeat receipt](evidence/hardware-q25-mono-lab-repeat-dec02.json)

### Exercise wearer speech through Faceclaw and local recognition

**Attempted December 2, 2026.** Use regular Q25 Lab Mode and the RAM codec fix with both lenses connected. Route Voice Input through the bench's loopback transcription endpoint to whisper.cpp v1.8.2 with the English base Q5 model. Confirm the recognizer on its public sample before collecting the wearer phrase. Set the slow left profile before each capture, read the HCI parameters at mic enable, and verify the actual upload and both lenses. Keep all recorded audio and raw traces on the bench.

The first ready cue expired when both seated links timed out. On a fresh pair, the first live capture supplied 65 consecutive audio groups to the app, but a display ACK timeout ended it before upload. The subsequent longer phrase produced an incorrect result, which the wearer saw. The shorter phrase reached the recognizer and matched once. Another segment returned a different result, and the wearer reported a slow lens update. HCI showed the app returned the left link to 15 ms before the later capture starts despite the earlier bench request for 40 ms. The app reported 30 missing groups on the first reconnect retry and 58 on the shorter-phrase attempt. The four codec cycles completed in temple readback. Automatic profile control, display stability during live speech and repeatable recognition remain open. [Physical speech receipt](evidence/hardware-q25-mono-wearer-speech-dec02.json)

### Set the host speech references from the wearer recordings

Convert the two local source WAVs to signed 16-bit mono PCM at 16 kHz with FFmpeg. Run the same whisper.cpp commit and English base Q5 model used for the wearer attempt, with English selected, CPU inference and four threads. Use the result from each source as its recognizer reference in the next speaker replay. Keep the WAV files local.

The short phrase matched exactly after ignoring case and punctuation. The longer reference returned “The blue bicycle is part by the library.” The recognizer made this error on the supplied recording before any BLE transport. A matched replay can score packet continuity and compare its transcript with the corresponding direct result. [Host reference receipt](evidence/host-m22-voice-reference-dec02.json)

### Align speaker replay with the first live audio packet

Use the [two-cycle Lab Mode setup](#repeat-mono-recording-through-the-regular-faceclaw-app) with the local recognition endpoint and both temples seated, with the right speaker aimed at the right temple. Check for a free RAM identity against Android's live bond state before boot. Request balanced priority on the left and require a successful controller update to 40 ms before each Voice Input start. Play the provided reference phrases separately. Keep speech WAVs, phone logs and raw captures local.

Timestamp the mic command acknowledgment, counter zero, the speaker playback window, the app stop and the mic disable acknowledgment. The command acknowledgment indicates the temple accepted the request. The codec is still starting at that point. In the immediate-playback control, the first packets arrived about 1.7 seconds after the respective command acknowledgments and after speech had started. The short run delivered 52 consecutive groups through mic disable with a 77 ms maximum gap. The long run delivered 46 consecutive groups through playback end with a 75 ms maximum gap. Its stop had no mic disable acknowledgment and Faceclaw logged a standalone frame acknowledgment timeout. Host LC3 decoding of the receipts reconstructed only the ends of both phrases, consistent with the long upload. These transcripts cannot qualify full-phrase capture because of the playback alignment. [Physical replay receipt](evidence/hardware-q25-mono-speaker-replay-dec02.json)

For aligned replay, wait 1.95 seconds after observing the mic enable acknowledgment and verify in HCI that counter zero preceded playback. Trim only the already-measured leading and trailing quiet from both source files. Replay the short source at 0.60–2.85 s and the long source at 0.18–3.45 s, through the same right speaker. Run the same recognizer directly on those exact trimmed inputs as controls. Score the playback window separately from any later mic traffic following a stop failure. Preserve both links through the stop and verify the 15 ms left interval and a fresh bilateral frame separately. A subsequent app change can key the Listening prompt to the first decoded group. The current Android GATT API accepts a priority request without confirming the resulting link interval through a public callback. Keep controller trace verification for bench runs.

The exact trimmed host controls reproduced the original host transcripts. The aligned physical reruns stopped before either clip played because the left temple never passed the bench pairing verification. The failures included an already-bonded state without the expected fresh consent events and a disconnect following GATT authentication. Clearing the two temporary bonds created by the successful run did not resolve the second failure. Both case routes returned to installed Rev 45 after readback. Full-phrase physical capture and the associated stereo recovery remain open.

### Verify automatic recording priority and Listening readiness

Use regular Faceclaw at private app commit `6a3c3eab` and the RAM-only GX8002 build from `bb04a84`, using the same build flags as the speaker replay. Select a fresh trial identity, boot and pair the left temple before booting and pairing the right, then wait for both Home acknowledgments in Lab Mode. Route regular Voice Input to the local recognizer. Use the trimmed clips from the [speaker alignment check](#align-speaker-replay-with-the-first-live-audio-packet). Start playback at the app's first decoded-packet marker. Stop from the phone mirror after playback and dismiss the voice dialog before the second capture. The app chooses the BLE connection priorities. Use HCI to verify the negotiated intervals and link generations independently.

**Physical RAM check passed December 2, 2026.** The left link reached 40 ms before each mic enable. Native Listening was emitted 1.692 and 1.708 seconds after the respective enable acknowledgments, when the first packets decoded. The Q25 received 59 and 80 consecutive groups from counter zero, with maximum gaps of 75 and 88 ms. No new lens frames were scheduled during either capture. Both mic disables were acknowledged. Android returned the left link to 15 ms after 2.910 and 1.859 seconds. Each cycle had fresh bilateral frame acknowledgments after that interval took effect and both original links stayed connected.

The final short upload matched the phrase after ignoring case and punctuation. The final long upload and the independently decoded HCI audio both yielded “The blue bicycle is part by the library,” matching the same recognizer's direct source result. This verifies the aligned speaker path. Wearer speech and exact recognition of the long phrase remain open. The case routes returned to installed Rev 45 and the Q25 returned to its previous APK, Daily profile, and logging state. [Physical receipt](evidence/hardware-q25-mono-app-readiness-dec02.json)

**Follow-up after parity.** Measure time from mic stop to a fresh bilateral acknowledgment over repeated captures. In this run the first 15 ms update arrived 1.86–2.91 seconds after stop. Check whether different priority restoration timing improves transcript display latency while keeping both stop acknowledgments and zero audio loss.

### Sign off wearer speech on both G2 lenses

Temporarily install regular Faceclaw build 9018 from private app commit `6a3c3eab`. Use the [automatic recording priority setup](#verify-automatic-recording-priority-and-listening-readiness) with fresh RAM identities and pair left before booting and pairing right. Wait for both initial display acknowledgments, then undock and wear the glasses. For each take, tap Voice Input on the Q25, wait for Listening, say the phrase, tap the phone preview to stop, and compare the final text on both lenses. Use “Blue bicycle by the library” and “The blue bicycle is parked beside the library.” Compare completed takes with the local recognizer. For an off-target completed long take only, send the same WAV to the existing Capri transcription endpoint and verify its provider in the service journal. Keep recordings and raw traces local.

**Wearer sign-off confirmed December 2, 2026 at physical RAM scope with one long retry.** The wearer verified exact final text on both lenses for the short take and the second long take. The short result appeared with a little more delay by the wearer's observation. The first long recording rendered “is parked beside the library.” Capri's journal confirmed GPT Transcribe handled that same WAV and returned “Bicycle is parked beside the library.” The second long take matched locally without a provider switch.

The short and two long captures delivered 113, 62 and 92 consecutive audio groups from counter zero. Maximum inter-arrival gaps were 77, 88 and 99 ms. Both BLE links stayed up through the three captures. All stops were acknowledged, the left interval returned to 15 ms after each, and both lenses acknowledged frames after each stop. This qualifies the two known wearer phrases in the tested setup. It leaves open how repeatable recognition is across other phrases and conditions. [Physical wearer receipt](evidence/hardware-q25-mono-wearer-signoff-fixed-dec02.json)

**Follow-up after parity.** Use this wearer sign-off as the baseline for first-take transcription accuracy and time to final text on both lenses. In matched repeats, measure exact first-take matches and time from tapping Stop to recognizer completion and to the final transcript frame acknowledged by each lens. Compare the recorded audio with the spoken phrase before changing the recognizer. The partial long take could reflect capture timing or recognition. Test whether showing the final text sooner preserves both stop acknowledgments, the original BLE links, and zero missing audio groups.

### Verify Q25 directional controls and typed Calculator input

Use regular Faceclaw Lab Mode with both temples booted in RAM and a fresh Q25 trial identity. Pair left before booting and pairing right. On the phone mirror, swipe left and right on Home, then swipe down and up in All Apps. Record the selected item and both lens acknowledgments after each movement. Open Prototypes and Calculator. Confirm Solve mode before opening the phone's **Keyboard input** panel, enter `12 + 34`, and submit with **To App**. Verify the result in the phone mirror and ask the wearer to check both lenses.

**Passed December 2, 2026 at physical RAM scope.** The Home swipes moved focus from All Apps to Transcribe and back. The All Apps swipes moved focus from AI Chat to Developer and back. All four changes had bilateral frame acknowledgments. The first run hit a docked link timeout after about 180 seconds and before keyboard submission. The retry reached Calculator in Graph mode. An automated navigation tap opened its speech prompt and the app was stopped before the keyboard test. The phone then switched Calculator to Solve with a swipe, entered the expression through Keyboard input, and submitted it with **To App**. The Q25 mirror displayed `46`, both lenses acknowledged the same result frame, and the wearer confirmed `46` was clear on both. The wearer reports that their Android keyboard uses the `0` key to cue speech recognition. This test used only `12 + 34`. [Physical control receipt](evidence/hardware-q25-phone-controls-dec02.json)

### Accept Milestone 22 physical input qualification

December 2, 2026. The physical RAM acceptance covers [temple touch and wake](#enable-connected-wake-fallback-in-standalone-application-images), [wear reports and head-up wake](#2164-reject-false-head-up-wakes-and-rearm-on-suspend), [Neural Band input](#2235-check-the-real-neural-band-system-menu-in-regular-lab-mode), [Q25 navigation and Calculator input](#verify-q25-directional-controls-and-typed-calculator-input), and [manually started mono voice capture](#sign-off-wearer-speech-on-both-g2-lenses). The [input matrix](firmware/standalone/README.md#input-parity-baseline) records the Wear OS and Apple simulator coverage and the available R1 and HID fixture coverage. The documented hardware-dependent accessory checks, Band handwriting, and stereo and multichannel audio remain deferred.

The owner also deferred spoken wake. [Pair 039](#run-pretrained-okay-nabu-on-the-standalone-ram-pair) proved the local trigger and voice-input start in RAM. The prototype phrase “Okay Nabu” is excluded from the final wake-word choice, and the owner chose to avoid “Hey Even.” Even's exact model format, the final phrase and clean voice capture after spoken wake remain open. M22 is complete at this scope.

## 23.1. Establish the offline resource and recovery baseline

December 2, 2026. The compressed transport and GPIO27 fixture rendered its reference frame with four injected touch reports under Renode. The image occupied 16,688 bytes and the ELF recorded 216,480 bytes of static RAM. The host session-control test passed with address and undefined-behavior sanitizers. The host bond journal test passed all three simulated write-failure phases, fallback and corruption checks. These measurements apply to the pinned virtual image. [Offline receipt](evidence/offline-m22-m23-baseline.json)

```bash
python3 firmware/standalone/transport-smoke.py --zlib-source "$zlib" \
  --touch-gpio --output "$(mktemp -d)/m23-transport"
```

For the first matched physical comparison, run installed Rev 45 first on the Q25. With both temples out of the case, hide the clock and pause background frame updates after the initial stereo frame. Hold connected idle for 210 seconds to cover the earlier timeout window, then replay the same 12-update sequence of alternating stereo frames on each firmware and exercise one acknowledged suspend and wake. Use the same app build, frame sequence, room light, comparable visible brightness and starting charge. Record both image hashes, negotiated BLE parameters, per-eye presentation ACKs, stereo ACK gap, timeouts and reconnects. Compare the corresponding openFCLW run without pooling seated and out-of-case results.

A RAM-only openFCLW load can establish transport behavior and timing. Use both builds installed for the matched power and battery measurements. Measure idle and display-on draw, sleep/wake, runtime and continuous mono streaming as separate workloads. Record physical peak stack and RAM high-water marks independently of linker totals. The current normal openFCLW application ELF files already report static RAM and stack headroom. [M23 comparison setup and image measurements](evidence/m23-openfclw-comparison-setup.json)

### Qualify the worn openFCLW RAM sleep and wake

Use Q25 Faceclaw build 9018 in regular Lab Mode with notifications, spoken wake and Band input off. Keep the phone awake. With Rev 45 installed, reuse the previously paired reference identities and retry the app with both temples out of the case. In this attempt the wearer saw the Even UI. A worn app restart authenticated both temples three times. HCI recorded the right link disconnecting with reason `0x13` each time before the first stereo frame. The disconnects came 0.50–0.60 seconds after the app reported the session ready, allowing for a small difference between HCI and app timestamps. This reproduces a startup failure and does not exercise the 210-second idle interval. Compare repeated startup traffic around the first right disconnect with a previously successful Rev 45 run before drawing a cause or changing persistent pairings.

For the standalone wearer check, build from `21c29f2` with the physical stereo runner and an unused RAM pair identity. Pair left and verify its bond before booting and pairing right. With Home visible on both lenses, double-tap the right temple once. Wait for dark on both lenses and the shutdown acknowledgment. Look up without touching the pads and check that Home returns to both lenses. Reseat for RAM readback.

```bash
python3 firmware/standalone/hardware/stereo/build.py \
  --output "$trial" --zlib-source "$zlib" --cordio-archive "$cordio" \
  --pair-index "$pair_index" --audio-mtu-check --run-ticks 12000 --awake-touch \
  --no-forced-disconnect --panel-crystal-delays --touch-wait-rx --touch-wait-cmdact \
  --connected-wake-fallback
```

**Passed at physical RAM scope.** Pair 040 acknowledged shutdown in 90 ms and kept both BLE links. The wearer saw Home clear on both lenses, then both dark, then Home clean on both after looking up. The first resumed frame was acknowledged 481 ms after the app logged head-up on the right and 631 ms on the left. These are app-observed times; the 150 ms ACK gap does not measure optical skew. Negotiated ATT MTU was 220 on the right and 64 on the left. The clock was still active for the wearer precheck. The clock-hidden 210-second interval and 12 matched updates have not been run. For a full matched run, establish a stable clock-hidden scene before starting the timer. Phone inputs and HCI can count the updates and verify same-link recovery. Keep any automated gesture or simulated wear result separate from physical wearer acceptance. [Wearer precheck receipt](evidence/m23-worn-wake-precheck.json)

### Compare Rev 45 startup security on the Q25

Replay the worn failure, the seated normal-boot retry, and an earlier successful Rev 45 capture from the same Q25 with `q25-ack-snoop.py TRIAL_DIR < CAPTURE`. On the three worn startup failures, Android sent an SMP Pairing Failed packet with reason `0x10` on the right link before its disconnection. After the non-flashing case reboot and a fresh app start with both contacts present, the same sequence occurred three times on the left. Neither failing trace logged an encryption-enable event or host HCI disconnect command for those links. The earlier successful Rev 45 microphone reference logged status-zero encryption enabled on both links. The application-level security ACK occurs in both successful and failing sessions and does not establish encrypted BLE.

Android listed neither saved Rev 45 address as bonded. Each temple completed an independent normal bond on a different attempt using the address-scoped Android helper. The left bond was no longer listed on the run that restored the right, and the right bond disappeared on the next Bluetooth restart. Android reported 100 bonds, of which 90 used the project's bench fixture namespace. AOSP's default Bluetooth security-record count is 100. Four expired RAM identities from trials 123 and 124 were present and removed after verifying both trials' non-flashing normal-boot receipts. The phone reported 96 bonds after cleanup. With this headroom both targeted Rev 45 GATT connections reached service discovery and application authentication, then ended with Android GATT status `8` without a durable bond. The table count is a lead for the disappearing bonds. It does not account for the remaining seated retry failure on its own. [AOSP default](https://android.googlesource.com/platform/packages/modules/Bluetooth/+/69e8cc48da/system/internal_include/bt_target.h) · [AOSP SMP association failure code](https://android.googlesource.com/platform/packages/modules/Bluetooth/+/e6130675c04752947ac4779c178ce70eb959a97f/system/stack/smp/smp_act.cc)

After the retries with headroom, the app established encryption on both stock links and received both application auth ACKs and the prelude ACK. Lab Mode then timed out on the left display revision and stopped at `standalone lab profile was not acknowledged` before sending a frame. The stock reference requires the same Faceclaw build in Daily Mode with matching visible settings. Both temples need to be physically out of the case for the 210-second reference interval. No case command used in this pass changes the contact state.

### Run the seated Rev 45 reference in Daily Mode

Back up both Daily and Lab preference files and the active profile marker. Use the same APK and existing Rev 45 addresses. Select Daily, disable Band, spoken wake and notification popups for the observation, and set the same screen timeout, popup switcher, status-bar and brightness settings as the RAM control. Start the HCI capture before the app connects. Require successful encryption and a bilateral CFW `PRESENT` ACK before starting the phone inputs. Run the same All Apps swipes and mirror sleep/wake as the RAM control, then hold Home steady for 210 seconds and repeat the 12 swipes and sleep/wake. Restore both Daily files explicitly in addition to the usual Lab restore, verify all five original files, then reopen Faceclaw.

The installed Rev 45 reference acknowledged one bilateral presentation for each of the 12 swipes before idle and for all 12 after idle. Both original links held for the full 210 seconds, with no presentation during the idle window. Both mirror sleep/wake cycles acknowledged shutdown and then a new image. The post-idle wake had both lens `PRESENT` ACKs on the original links. The stock presentation ACK gap was 8–10 ms before idle and 6–10 ms afterward, with a 9 ms median in both sets. The same phone gesture sequence produced the same focus movement, but Daily and Lab showed some different All Apps tiles. The stock and standalone paths also acknowledge different render operations. Use these figures as protocol timing under seated controls. A physical undocked comparison with identical scenes remains open. [Unattended physical receipt](evidence/m23-unattended-physical.json)

### Exercise the openFCLW seated control without a wearer

Load the pair 040 recipe with a fresh pair index and regular Faceclaw build 9018 in Lab Mode. Verify both temples are seated and start phone and HCI captures. Open All Apps from the Q25 mirror and wait for the grid to present bilaterally. On the 720 × 720 Q25 screen, use `adb shell input swipe 360 255 360 465 200`, then reverse the endpoints. Repeat the pair six times with about three seconds between inputs. This alternates the same two focus scenes on each pass. Dismiss the grid with a mirror double-tap. At Home, double-tap the mirror to blank and wait for shutdown acknowledgment, then double-tap to wake. Hold the resulting preview untouched for 210 seconds. This seated control placed the frame and wake checks first so a docked timeout would leave those measurements intact.

Pair 041 recorded one bilateral presentation per swipe and alternated the same two expected per-lens checksums six times. The right ACK ages were 242–380 ms and the left ACK ages were 409–712 ms. The absolute inter-lens ACK gap was 149–332 ms, with a median of 160 ms. The phone mirror was black after sleep, the shutdown acknowledgment was 66 ms after the HCI request, and the wake rendered fresh frames on both original links. The two links then timed out during the seated idle hold. HCI gave `0x08` on both, with the right 105 ms after the left and no local disconnect request. The first timeout was 182.580 seconds after the app reported session ready. Both temple readbacks retained the phone handle and counted 18 presentations and zero transport errors per side. Neither reported the two-link loss to the firmware's disconnect counter. Both normal Rev 45 boots and the prior Q25 profile and snoop setting were restored without writing flash. This resembles the paired docked loss in [trial 026](#2147-capture-the-two-link-loss-in-extended-trial-026), and it leaves physical undocked idle and optical timing outside this control. [Unattended physical receipt](evidence/m23-unattended-physical.json)

### Replay 210 seconds and 12 updates in the virtual standalone fixture

Use the [long-run Android fixture](#16-long-running-android-stereo-display-in-blackwall) with the archived side-by-side lab APK from the receipt, a read-only API 37 AVD, and `--long-run 12`. Target `com.faceclaw.app.cfwlab` for both preference and workload commands. Set `display.appSwitcherPosition=popup` and `display.statusBarVisibility=switcher` and allow the initial preview to settle. After the first bilateral capture, hold `idle` for 210 seconds before changing the workload file to `burst 1 12`. Check that frame files and connection counts stay unchanged throughout the hold. Keep the established runner's pattern checks, `blank`, `wake`, and two separate link-recovery probes. Compare the emitted frame files with the independent HCI decoder using `flat-display-audit.py`.

The virtual hands-off check held both links and one static capture per lens for 210.0 seconds. All 12 stereo updates followed on the original two links in 3.936 seconds. The compositor committed all-zero pixels for blank and restored the last content byte for byte after wake. All 34 eye captures, including the later recovery controls, matched the independent wire replay. The 327 ms p95 app ACK time and 69.357 ms p95 capture gap belong to the virtual setup. One earlier retry included a duplicate startup presentation before the preview had settled. The successful run waited for that startup activity and routed all workload commands to the side-by-side app's private control file. No physical glasses or Q25 settings were used by this check. [Virtual receipt](evidence/m23-virtual-idle-stereo.json)

### Use identical input frames for the physical comparison

Apply [the bench-only fixture patch](firmware/standalone/android-m23-stereo.patch) to a disposable phone checkout at `6a3c3eab`. Rebuild the shared Kotlin Android AAR and the APK using JDK 17 and `FACECLAW_ANDROID_BUILD_REVISION=4` for version 9018. Verify the Q25 package, version and signing identity before any temporary installation. Use the same resulting APK in Daily for Rev 45 and in Lab for openFCLW. The fixture supplies a common 640 × 480 L8 frame and clears shell layers and depth offsets at the compositor boundary. The standard display paths quantize and send the image. The two scenes are the [qualified grayscale ramp](#compare-identical-a4-grayscale-input-on-rev-45-and-standalone) and the same ramp shifted 16 pixels horizontally. All visible pixels fit inside the 576 × 288 standalone crop. The canonical quantized crop FNV-1a checksums are `d1b05c65` and `aba40365`.

With the app stopped, create the private marker at value `0` before launch. Change the value atomically only after the prior presentation is acknowledged on both lenses. Values `1` through `12` alternate the same two images. Hold at `0` for 210 seconds before sending the twelve updates. Check for zero presentations during the hold and confirm both original link generations. Use one mirror-driven sleep and wake on the final scene. While the app is stopped, remove the marker and restore the original APK and preferences.

```bash
sequence=0
printf '%s\n' "$sequence" | adb -s "$target" shell -T run-as com.faceclaw.app sh -c \
  "'umask 077; mkdir -p files && cat > files/m23-stereo.frame.tmp && mv files/m23-stereo.frame.tmp files/m23-stereo.frame'"
```

The version 9018 build passed the exact-frame check in regular Lab Mode on Android API 37 with both virtual temples. The scene held for 20 seconds with zero presentations. Each of the next twelve updates matched the expected crop byte for byte on both lenses and kept the original BLE links. Independent HCI replay matched all 28 eye captures including the later reconnect. One longer attempt hit the host memory guard and another reached the virtual runner's own lifetime limit. Use the separate [210-second virtual idle baseline](#replay-210-seconds-and-12-updates-in-the-virtual-standalone-fixture) for the longer observed interval. The Q25-compatible signed APK and RAM pair 042 were prepared locally with unused trial identities. [Fixture receipt](evidence/m23-identical-scene.json)

### Compare the identical scenes with both temples seated

Run the exact-frame procedure above with both case contacts present. Start the H4 capture before Faceclaw connects. Use Daily for installed Rev 45 and Lab for RAM pair 042. In Lab, run the twelve updates and a mirror sleep/wake before the hold as well, so a seated timeout still leaves a trace of those operations. Check both link generations in HCI through each workload. For Rev 45, reconstruct the stock run-length draws into a 640 × 480 buffer, crop at `(32, 96)` to 576 × 288, and compare each PRESENT against the canonical crop hashes. Verify each lens's separate acknowledgment.

The first Rev 45 connection encrypted both links and paused display communication on a charging report. A non-flashing normal reboot established a new pair of encrypted links and a bilateral first frame. That run held the same two links for 210.121 seconds with zero PRESENTs. It then acknowledged all twelve bilateral updates, one mirror-driven shutdown, and a bilateral wake frame on the original links. The initial frame, all twelve updates, and the wake frame matched the canonical crop hashes in the HCI replay. The twelve app-observed ACK gaps were 11–21 ms. The sleep and wake check used phone input and BLE acknowledgments.

The complete HCI replay found a Rev 45 L2CAP request for 7.5 ms, zero peripheral latency, and 6 seconds of supervision on each link. Before the idle hold, the Q25 reported successful changes to 8.75 ms, zero latency and 6 seconds of supervision with LE 2M. The earlier 15 ms, latency 1 and 5-second values applied before that request.

openFCLW RAM pair 042 acknowledged all twelve updates and a mirror-driven shutdown and wake on the original links before idle. HCI replay reconstructed the exact alternating crops, two all-zero crops during the sleep and wake cycle, and the original crop after wake on each side. The twelve app-observed ACK gaps were 184–227 ms. Rev 45 and openFCLW acknowledge different render operations, and these gaps measure protocol activity.

Both openFCLW links used LE 2M, a 15 ms interval, peripheral latency 1, and 5 seconds of supervision timeout during idle. The left link timed out at 159.065 seconds into the hold, 182.345 seconds after Faceclaw reported session ready. The right followed 102 ms later. Both had reason `0x08` with no host HCI disconnect request during the hold. The 210.114-second observation recorded zero PRESENT acknowledgments. The timed-out links prevented the post-idle workload on those connections. Both temple readbacks still held the phone handle and counted 16 PRESENT acknowledgments with zero transport errors. This repeats the seated timeout from pair 041 using identical input scenes. The trigger for the timeout remains open.

Both temples returned to installed Rev 45 with zero flash writes. The original Q25 APK, five profile files and Bluetooth snoop setting verified after cleanup. Both case contacts remained seated. The matched undocked workload, optical verification, and installed-build resource and power measurements remain open. [Seated comparison receipt](evidence/m23-identical-seated-physical.json)

### Resume the matched undocked comparison

On the next workstation, follow the [physical bench setup](firmware/standalone/hardware/README.md). Confirm the Q25, case and installed Rev 45 recovery pins, then rebuild or transfer the [signed exact-frame bench APK](#use-identical-input-frames-for-the-physical-comparison). Keep bench binaries, backups and raw captures local. Use the qualified [pair 042 image recipe](evidence/m23-identical-scene.json) with a fresh RAM identity for the openFCLW run.

1. Start the Q25 HCI capture before startup. Qualify Rev 45 in Daily Mode with both original links encrypted and a bilateral acknowledgment for scene 0. If a link drops, save that startup capture and check for SMP failure and encryption on each side before retrying.
2. With both temples physically out of the case, start the 210-second hold after the initial bilateral acknowledgment. Leave the frame marker at 0 and confirm zero PRESENTs and both original link generations through the interval.
3. Send marker values 1–12 in order, waiting for both lens acknowledgments before each change. Sleep and wake once on the final scene. Record both acknowledgments, whether the same BLE links survived, and any wearer-observed timing or image issues.
4. Reseat the temples for the RAM load. Select Lab Mode and repeat the same out-of-case sequence with openFCLW. Match starting charge, room light, visible brightness and phone settings. Reseat for readback, release both temples to installed Rev 45 and verify restoration of the Q25 app and settings.

### Identify the Rev 45 display cache

**December 3, 2026.** The pinned Faceclaw Rev 45 patch reserves two display regions per temple in volatile RAM. The resource cache has a 2 KiB table for 512 IDs and 320 KiB for data and allocator metadata, with a 64 KiB limit per resource. It accepts images (including writable surfaces), font and glyph data, display lists, and masks. A separate 150 KiB buffer holds the 640 × 480 packed 4-bit base screen. The current root list is stored as an ID. At PRESENT, the glasses can reuse the base screen and execute the root list locally for each eye, including supported animations. The firmware ships the renderer and allocator. Faceclaw uploads the resources for the current UI at runtime. [Resource formats and limits](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/resource_cache.h#L4-L28) · [RAM layout](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/ram_layout.h#L11-L36) · [PRESENT and animation](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/zlib_glue.c#L767-L786)

The framebuffer lease can lapse during sleep and be reacquired with the cache, root and screen buffer still in RAM. An explicit framebuffer release invalidates the resource cache and root. Session cleanup also invalidates the screen buffer, and reboot clears the RAM region. The pinned Faceclaw app keeps the phone-side resource index across a recognized firmware exit where it expects the resources to survive. A normal new connection resets the index. The submitted frame's delta base is cleared when image queues are flushed independently of the resource index. [Lease lifecycle](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/settings_ext.c#L127-L142) · [Explicit release](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/settings_ext.c#L347-L359) · [Session cleanup](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/zlib_glue.c#L790-L813)

Reanalyze the local Q25 Daily Home and All Apps capture from the [seated control](#run-the-seated-rev-45-reference-in-daily-mode), and both H4 captures from the [matched grayscale control](#compare-the-identical-scenes-with-both-temples-seated). Reassemble outbound SID-`f0` ATT writes on their connection generations, verify fragment sequence and CRC, then verify their encoded length, inflate them with the per-stream zlib state, and check the payload CRC. Use [the pinned message definitions](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/zlib_glue.c#L135-L169) to count uploads by resource header and tally root selection, DRAW and PRESENT. Identify each wake from the session-start record through its first PRESENT and check bilateral acknowledgment in the app trace. Count resource payload bytes separately from compressed record lengths and BLE framing.

The captured Rev 45 Home and All Apps sequence uploaded 12 images, one font resource, and four display lists across seven upload records. Total resource payload was 77,468 bytes before compression. After the grid reopened following the 210-second hold, all twelve navigation updates only selected an existing root and presented it. Each used 25–26 bytes of CFW records, excluding BLE framing and unrelated traffic. Both captured wakes selected the existing Home root and presented it with zero uploads and zero draw records between session start and the wake PRESENT. The matched Rev 45 grayscale capture had just one 17-byte display-list resource in the whole capture. It is useful for pixel comparison, while Home and All Apps show the actual UI cache benefit. [Cache audit receipt](evidence/m23-rev45-display-cache.json)

**OpenFCLW baseline.** The [standalone resource reader](firmware/standalone/rev45-scene.c) already supports eight 2 KiB display-list slots. The [scene session](firmware/standalone/scene-session.c) can select and replay a root and resets its state on lease loss or disconnect through the [transport](firmware/standalone/transport.c). The pinned regular Faceclaw Lab sender composes each eye on the phone and transmits the complete crop in bands. The matched grayscale capture had 18 bands and two PRESENTs per stereo frame, with zero resource uploads or root selections. Increasing the firmware slot count alone leaves that phone path unchanged. The pinned application uses a 192 KiB linker region jointly for staging and scene resources, and the CFW receiver caps compressed and decoded record payloads at 2 KiB. Rev 45 uses a different memory map and larger records. Keep the current linker and record limits explicit when evaluating cache candidates. [Application RAM map](firmware/standalone/application.ld) · [Record limits](firmware/standalone/cfw-record.c)

**Next candidate.** Compare one opt-in Lab Mode RAM build that reuses a small Home scene on both temples with the current full-band sender. Use a first full render as the reference, then an acknowledged sleep and wake with unchanged content. Measure bytes, record count, per-eye and bilateral acknowledgment time, and pixel hashes. Require a full refresh after cache loss, a missed upload, a link change or one temple reboot. Keep resources bound to the current authenticated session until reconnect behavior is qualified. If the retained scene passes, add one recurring menu asset within a measured RAM budget and repeat cold menu open, warm reopen and navigation. Before a daily-use trial, keep the uncached path available and capture cold/warm timings, BLE drops, wake failures, battery and wearer notes. The audit measured neither battery savings nor optical skew, and it does not establish the cause of the seated BLE timeout.

### Select resident display assets for openFCLW

Replay the installed pair 130 Home/grid/idle/wake capture. The host audit verifies TPL and decompressed record CRCs, reconstructs both pixel planes, and matches the PRESENT identities and checksums in the workload log. It also packs the decoded RLE bands with length prefixes and replays them independently of the zlib state. The installed pair's cold and restored Home images matched byte for byte on each lens. The font input is the exact Hack Regular TTF shipped by the app. Its default size on G2 is 15 px. Use Pillow with FreeType for the size estimates. Keep Hack's accompanying notices if a derived atlas ships. [Hack license](https://github.com/source-foundry/Hack/blob/master/LICENSE.md)

```bash
python3 firmware/standalone/display-candidate-audit.py "$installed_home_capture" "$faceclaw/app/fonts/ttf/Hack-Regular.ttf"
```

| Candidate | Evidence and use |
| --- | --- |
| Exact Home after wake | First candidate. Replayed from 5,333 left and 5,329 right bytes of independent RLE in the host model. Full-band wake used 650 ATT-value bytes across 22 writes. The two actual PRESENT writes account for 46 of those bytes. Future validation and cache-selection traffic are additional. Use the existing authenticated generation and require full refresh if either cache is stale, lost or unconfirmed. |
| All Apps grid and focus | First grid open sent 8,365 ATT-value bytes in 147 writes. Warm focus updates settled at 737–739 bytes and 22 writes. The two complete grid views would occupy about 17.2 KB per eye together, exceeding the 14,288-byte staging gap. Separate stable tile positions and icons from the small selection overlay. Let the phone own ordering and app labels. |
| Hack Regular 15 px | Printable ASCII needs 4,499 bytes for cropped four-bit coverage and a six-byte index per glyph before the header and rendering code. The 20 px variant needs 6,539 bytes. Keep 15 px for fixed chrome, menus and numeric status. Use the app's current rendering path for unsupported characters and variable content. |
| Shared symbols and System menu | Start with arrows, back, confirm, battery and charging, link, and brightness symbols. Eight 24 × 24 one-bit masks would occupy 576 bytes before metadata. Reuse existing Faceclaw assets where they fit. Compose menu dimming and selection from common layers once supported. The earlier pixel-exact comparison showed that translating the entire menu into clipped fill commands was more expensive than the current full bands. |

The right temple has 11,012 bytes left in the application payload but only 316 bytes above the minimum stack reserve in its control-RAM window. Store a future atlas in read-only application space and qualify transient renderer stack use. The 14,288-byte staging gap is a linker result, so keep cache metadata in the measured budget. Current firmware rejects a bare PRESENT after the flat frame is no longer staged. The first RAM candidate must verify cache selection, exact pixels, and fallback on one-sided invalidation, reconnect, and pressure before comparing per-eye timing. The host audit does not establish device speed, optical skew, or power savings. [Candidate and wire receipt](evidence/m23-display-asset-candidates.json)

### Verify two scene caches and bilateral fallback in Lab Mode

Build two bond-seeded pair 130 RAM images with the same pinned Cordio and zlib inputs and the same physical flags. Enable `--scene-cache` on only the candidate. Read and verify the installed M23 firmware prefix and bootloader before each load using `hardware.py --installed-cache-baseline`. The temporary companion at local commit `583820a3` enables the cache only in Lab Mode with the private opt-in marker and the firmware settings capability. Load both temples using the case, render Home, sleep and wake, open All Apps and return Home. On the cached pair also reopen the exact grid and verify a hit. Before the final Home wake in the cached run, set the right-invalidation marker. Keep the previous APK and profiles backed up and restore them after readback. The images must remain RAM-only. Both installed temple applications stay in place.

The RAM cache fits two independent raster scenes. The Home partition reserves 5,400 bytes and the secondary scene partition reserves 8,752 bytes. The allocation is 14,178 bytes including metadata and leaves 110 bytes in the staging gap. It does not move the control BSS or initial stack pointer. The companion fills the first two eligible exact stereo scenes. It stages both cache lookups before sending either PRESENT. A right miss with a left hit causes a full send to both eyes. A fresh connection forgets cache identities. The host harness exercises both slots, reset, a one-sided miss and an over-capacity frame that still renders through the full path.

| Seated Q25 Lab Mode | Uncached | Cached RAM |
| --- | --- | --- |
| Warm Home wake | 22 writes, 652 ATT-value bytes, 399 ms | 4 writes, 98 bytes, 168 ms |
| Return Home from All Apps | 67 writes, 3,428 bytes, 1,300 ms | 4 writes, 96 bytes, 189 ms |
| All Apps | First open used 147 writes and 8,365 bytes | Warm reopen used 4 writes, 96 bytes, 149 ms |
| Home wake after right-only invalidation | Normal second wake used 22 writes and 650 bytes | Bilateral fallback used 70 writes and 3,522 bytes |

Timing is from the first display ATT write to the last PRESENT acknowledgment in one seated comparison. Replay the HCI records through the host firmware scene interpreter using `python3 firmware/standalone/scene-cache-wire-audit.py "$cache_trials"`. It matched both exact Home images before and after right invalidation. The physical panel payload signatures matched the uncached run on each temple. Both runs used saved development bonds and showed zero transport errors at readback. Both temples resumed installed openFCLW with no flash writes. The previous Q25 APK, profiles, and snoop setting were restored. No optical or power measurement was made. [Physical cache comparison](evidence/m23-scene-cache-ram-compare.json)

**Follow-up after parity.** Cache Home and the second exact scene before attempting independent Hack glyph or symbol rendering. The current raster entries already reuse the pixels for text and symbols. For more grid states, measure a shared grid base plus focus overlay before adding storage. The fallback was more expensive in this capture than a warm uncached wake. Compare compression behavior after an exact cache hit and establish a bounded full-refresh latency across one-sided loss.

### Compare temple-local Hack 15 px with warm raster cache

Generate the fixture with Pillow 13.0.0 and Faceclaw's pinned Hack Regular TTF. The generator checks the font SHA-256. It stores 4-bit coverage for 95 printable ASCII glyphs, a six-byte index per glyph, fixed advances and seven 12 × 12 one-bit symbols. The first two pages use Home, All Apps, System, Brightness, Battery, Connected and Back. The temple receives the label or symbol ID and its position, then composites the page before the normal PRESENT. The command is 80 bytes for either page before transport framing and compression. [Hack license](https://github.com/source-foundry/Hack/blob/master/LICENSE.md)

```bash
python3 firmware/standalone/hack-lab-assets.py "$hack_regular_ttf" "$trial/assets"
python3 firmware/standalone/scene-cache-test.py --hack-assets "$trial/assets"
python3 firmware/standalone/hardware/stereo/build.py --output "$trial/hack-final" \
  --zlib-source "$zlib" --cordio-archive "$cordio" --pair-index 130 \
  --seed-ram-bonds --run-ticks 1200 --case-uart both --awake-touch \
  --panel-crystal-delays --no-forced-disconnect --touch-wait-rx \
  --touch-wait-cmdact --scene-cache --hack-lab-assets "$trial/assets"
```

Use the private temporary Faceclaw companion at local commit `41cccb9a`. Its `HACK-LAB-BENCH.md` describes the fixture files and six **Send test frame** steps. Preserve the prior APK, profiles and snoop setting. Verify installed firmware and recovery identity with `hardware.py --installed-cache-baseline`, load both candidates into RAM, and select the isolated Lab profile. Confirm both expected temple addresses before testing. Alternate the two pages through cold raster fills, warm cache lookups and local commands on the same two links. The cold path also primes the cache. Replay the Q25 capture with `scene-cache-wire-audit.py "$trial/hack-final" --hack-assets "$trial/assets"`. Require the exact 576 × 288 pixels for each presentation, the expected accepted opcode and an HCI PRESENT ACK from each eye. Read back the presentation source counts and matching per-source panel payload signatures before releasing the temples to the installed image.

The host firmware renderer matches all reference pixels in both pages and rejects invalid IDs and out-of-bounds positions. Both ARM images fit in RAM. The right final image is 59,828 bytes and has 188 bytes above the 3,072-byte minimum stack reserve. The first hardware capture passed all six bilateral HCI presentations and matched the host grayscale reference. Its scene-staging counters read back as zero, so the repeat moves them into startup-cleared control BSS.

| Final seated run | Cold raster and store | Warm raster cache | Temple-local Hack |
| --- | --- | --- | --- |
| Home labels | 80 writes, 4,267 bytes, 1,430 ms | 4 writes, 98 bytes, 142 ms | 6 writes, 260 bytes, 179 ms |
| All Apps labels | 32 writes, 1,200 bytes, 582 ms | 4 writes, 98 bytes, 138 ms | 4 writes, 102 bytes, 168 ms |

**Passed on both temples.** The repeat read back seven presentations per eye, including the initial Faceclaw Home and six test frames. The retained All Apps panel payload signature was identical after the cold, warm-cache and local paths on both temples. The host replay matched the full cropped pixel arrays for both pages. Each temple reported a single saved-bond encrypted reconnect at startup and zero transport errors. Both resumed installed openFCLW without any flash writes. The original Q25 APK, Daily and Lab preferences, and Bluetooth snoop setting were restored.

The byte counts include ATT values for both temples, and elapsed time spans the first display write to the last bilateral PRESENT ACK. The persistent compression history includes earlier frames in the same connection, so the two local payload sizes are sequence-dependent. The warm cache used the fewest bytes in both pages. With the Hack flag omitted, the rebuilt cache-only images matched both previous cache binaries byte for byte. [Build and physical receipt](evidence/m23-hack15-lab-ram-dec03.json)

**Follow-up after parity.** Test a real System menu with static labels drawn locally and variable entries sent through the raster fallback. Compare first open, warm reopen, exact pixels and per-eye ACK timing against the same menu through the warm cache. Measure stack use with the normal display and audio workload before promoting the atlas. The benchmark leaves arbitrary text, optical readability, panel skew and power unverified.

### Compare the live System menu with a warm raster reopen

Use the Hack 15 px generator and RAM-only pair flags in the previous entry. The regular Android Lab companion captures recognized fixed labels from the live shell menu's paint. The phone still composes the backdrop, panel border, footer and dynamic app content. A cold frame sends that base plus local label and selection-symbol commands. PRESENT stores bounded run-length encoded final pixels in the secondary slot. A warm hit restores those pixels on both eyes. The cache key includes each eye's base and command positions. A different backdrop redraws instead of showing stale surroundings.

With the case closed to serial debug, leave the temples seated and select the isolated Q25 Lab profile. Enable the app-private scene-cache, Hack, and hybrid-menu markers. Disable menu animations for the matched comparison. Start from bilateral Home. Hold the mirror center to open System, wait for both ACKs, then select the highlighted Return to Home with one mirror tap. Confirm the original Home before reopening. Use the same connection and app state. Replay the HCI log with `scene-cache-wire-audit.py "$trial" --hack-assets "$assets" --hybrid-menu` and require a cold store and glyph command on both eyes, then a warm SELECT with no glyph command. The two menu pixel arrays must match per eye. The firmware report must preserve the matching physical panel payload signatures.

The first flat control showed the real menu, but the phone compositor dropped the semantic metadata when it rebuilt the shell scene. The corrected companion carried the metadata through. Two mirror taps sometimes reopened All Apps after dismissal, which changed the backdrop and correctly caused a cold render. The first completed-pixel RLE needed about 14.2 KB per eye and did not fit. Compact variable-length runs brought the same captured image down to 8,314 bytes left and 8,313 right.

**Passed at physical RAM scope.** The first open sent 92 ATT writes and 4,887 ATT-value bytes in 1,746 ms from the first display write to the last PRESENT ACK. The exact warm reopen used four writes and 98 bytes in 143 ms. The five text labels and selection symbol were drawn locally on the first open. The replay matched every pixel on each eye after warm reopen. The temple readbacks matched each eye's cold and warm panel payload signatures and reported zero transport errors. Both temples resumed installed openFCLW and the Q25's prior APK, profiles and snoop setting were restored. Human readability, optical skew and dynamic power were outside this seated test. [Hybrid run and receipt](evidence/m23-hybrid-system-menu.json)

**Follow-up after parity.** Compare how often exact full-frame reuse hits during real Daily use. The backdrop participates in the current key. A separate panel-region cache could keep more menu pixels resident across background changes if the full-frame hit rate is low.

### Prepare the installed hybrid build for a Daily capture

Use firmware commit `3c1f318` and the pinned sources and Hack atlas from the live System menu test. Build the same paired identity with `--pair-index 130 --application-image --persistent-bonds --scene-cache --install-scene-cache --hack-lab-assets "$assets" --daily-als-telemetry`. The final variants retain the case responder, existing brightness curve, head-up wake and normal display controls. ALS telemetry is right-only. It uses the existing synchronized driver, reports the approximate lux to two decimals and flags the controller's target and applied panel percentage. It runs at most every five seconds while the screen and framebuffer lease are active.

Confirm both case contacts, the pinned Rev 45 recovery image and both previous installed openFCLW images with `install.py verify-boot`. Keep the development identities fixed. Upgrade with `install.py install SIDE --pair CANDIDATE --upgrade-from PREVIOUS --rollback REV45 --out AUDIT`; verify each side before moving on. The tool checks exact bytes and writes only the 65,408-byte prefix, excluding the 128-byte bond journal. Before the final right ALS upgrade, a bonded Lab RAM run showed the two expected encrypted ALS samples five seconds apart and recovered the exact warm System menu. The approved left application was byte-identical to the final candidate. [Lab comparison](#compare-the-live-system-menu-with-a-warm-raster-reopen)

The installed app companion is `b422ef94`. Back up the original APK and preferences before updating in place. Scope the existing development addresses to Daily through the known private pair marker and the Daily cache marker. Retain the Q25's saved BLE bonds, Lab profile and Band enrollment. The scheduled capture uses the existing local diagnostics journal and brightness CSV. The diagnostics include link transitions, per-eye ACKs, selected rendering path, wake and shutdown events and brightness/lux as emitted by this configuration. The old journal files remain on device. The 64 MiB journal cap and 16 MiB CSV cap bound storage.

Before leaving the setup in use, rehearse the same Android exact alarm with a near-term start, verify the journal and CSV sample, and arm the requested time with a fresh start marker. Verify the armed RTC wakeup alarm, inactive rehearsal logging and fresh bilateral Home after reopening Faceclaw in Daily. Wearer-visible performance and the full day of use are separate acceptance checks.


**Installed and armed.** Both applications passed exact readback and normal boot. Both BLE bond journals survived. The Q25 rendered fresh frames in Daily using the saved pair. The scheduled rehearsal wrote the Daily JSONL and the external brightness/lux CSV, recorded both lens ACKs on the cold local render and warm raster reopen, and received a real 0.00 lux sample with 35% applied brightness in the case. From app scheduling to the final ACK, that Daily menu took 1,308 ms cold and 136 ms warm. Read external CSV rows through the Android shell account and JSONL through `run-as`; checking only the preferences file or reading the external CSV as the app account missed valid rehearsal data.

Android reported a one-shot exact RTC wakeup for December 4, 2026 at 6:00 a.m. in the bench timezone. The rehearsal was closed and the previous Daily UI settings restored. The app remained in Daily with the scoped openFCLW pair. The final right image added ALS after the RAM check. The left image matched the initially installed hybrid left image byte for byte. [Installed build, limits and scheduled rehearsal receipt](evidence/m23-installed-hybrid-daily-capture.json)

### Review the published openCFW 2.2.6.10 tag

The public annotated tag `v2.2.6.10` resolves to `6ef58ebfabe35e8bcdb8009bdf503324093dc353`. GitHub returned no separate Release for the tag. The tag annotation reports a clean build and simulator boot equivalence. The tagged tree publishes C under the Apollo main and bootloader, EM9305, GX8002, touch and case directories, alongside manifests, providers and simulator tests. Its README still treats source completeness and byte equality as separate open gates. One tagged Renode receipt records 56 matching HCI packets in a two-second scenario and lists different size and hash for the compared source and stock Apollo images. That receipt is narrower than end-to-end hardware parity. [Public tag](https://github.com/kalanihelekunihi/evenRealities-openCFW/tree/v2.2.6.10) · [Tagged source manifest](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/sources.json) · [Paired Renode receipt](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/evidence/g2-source-current-paired-simulator-20261111.json)

| Candidate | Use in openFCLW and acceptance check |
| --- | --- |
| Audio DMA rearm, cache handoff and PCM consumer | First borrowing candidate. Adapt the fixture structure to our existing GX8002 mono path. Exercise a second DMA completion before the first block is consumed, then stale and queue-full events. Assert buffer ownership, block order and invalidation before read. The upstream consumer borrows a selected buffer and leaves ownership and physical timing open. Our earlier BLE packet-gap result still needs its own transport evidence. [DMA fixture](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/apollo-common/audio-dma-rearm/README.md) · [PCM consumer scope](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/apollo-common/audio-pcm-consumer/README.md) |
| Case status and battery | Use the stock-shaped case-state inputs and sender as an independent reference for the deferred phone battery relay. Replay cases for lid open, charging complete and missing replies against our own addressed UART responder, then compare each Android notification on hardware. Keep the existing responder as the baseline. The tagged touch/case results describe offline checks. [Case status source](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/apollo-main/app/case-status/case_status_source.c) · [Case validation scope](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/docs/reference/findings-touch-case.md) |
| Power domains and display transport | Use the isolated power-domain definitions and MSPI serial/quad transition descriptions for emulator trace assertions. On openFCLW, require normal panel resume and unchanged cached pixel signatures before any driver change. Physical current, sleep behavior and optical timing need separate measurements. [Power-domain fixture](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/apollo-common/power-domain/README.md) · [Display transition review](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/docs/reference/uled-mspi-consolidation-review.md) |

The upstream NOTICE limits its MIT grant to covered contributions and identifies separately licensed providers and vendor inputs. Review provenance per file before copying code. This review adopted no upstream source or binary. The installed Daily build and data collection were outside its scope. [Tagged NOTICE](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/NOTICE)

### Compare the Rev 45 Bluetooth behaviors offline

Keep the existing Trial 114 image and its left-only replay for the second-central comparison. The [Trial 114 record](RUNBOOK.md#L2945-L2957) is from the later bench checkout. The local unmodified source baseline for this offline work is `c2014ce`. Builds with all three options off reproduced its two RAM binaries byte for byte in the local pair 042 recipe. Use a fresh trial identity if building a physical candidate.

| Behavior | Verified offline | Physical acceptance |
| --- | --- | --- |
| Connection speed and timing | Both old captures reached LE 2M and initially negotiated 15 ms, latency 1 and 5 seconds of supervision. Rev 45 then requested 7.5 ms, zero latency and 6 seconds, and the Q25 accepted 8.75 ms before idle. This occurred in both saved stock captures. The custom capture stayed at 15 ms. The optional `--fast-link-request` candidate emits the same request values once per link after the first accepted CFW record. The emulator validates the bytes and the one-request limit. | With the same Q25 and workload, capture the candidate request and a successful link update on each eye. Compare actual PHY and accepted interval, latency and timeout before timing the hold. If a central declines, confirm normal display traffic and record its accepted profile. The request trigger is an openFCLW integration choice. |
| Application sends and ACKs | Optional `--ack-history` includes up to three preceding successful CFW ACKs, limited by the ATT MTU. Blackwall checks full bytes and CRCs, rolls the history, clears it on a context reset and checks that the screen is presented once. The current SPI submission path and display sender remain in use. The general Rev 45 ACL queue and controller-credit pacing have no parity result. | Run the ACK-only image first. Observe primary and history ACKs using `q25-ack-snoop.py`, correlate the app's recovery on a missed notification, and require exactly one presentation per valid command. For ACL queue work, first correlate complete controller credits and writes per link under the same burst; compare outstanding depth, ordered completion and recovery from temporary backpressure. |
| Controller-event receive handling | Optional `--hci-read-retry` samples READY after a valid header and retries at most three header attempts before payload, using the same header routine in the fixture and physical adapter. The emulator injects a bad header, an empty header and post-header READY loss. A subsequent connection event and display exchange complete. | Use the RX-only image with `--hci-read-trace`. Confirm no lost or duplicate H4 events during the same clean workload. A fault trial needs a way to inject or observe real READY/header anomalies. The emulator result covers header handling, with physical FIFO and pin timing still unverified. |
| Seated state | The saved seated and virtual holds have different outcomes. The modeled lease-control tests cover renewal and expiry. The bench emulator has no real case/EM9305 power or RF behavior and cannot resolve the Q25 controller scheduling finding. This pass changes no docked power policy. | First bracket the alternate central with Q25 runs using the **unchanged** left-only trial. Keep the same temple, RAM image, powered case, frame sequence and lease cadence. Require encryption and the restored-frame ACK at the start, then record the profile and original-link survival through 210 seconds, or the reason and time of failure. Repeat each outcome before assigning it to either side. |

Run the emulator with the already-pinned zlib checkout. The options can be passed independently. The additional MTU checks cap the same ACKs at one historical entry for 29 and zero for 23.

```bash
python3 firmware/standalone/transport-smoke.py --zlib-source "$zlib" \
  --fast-link-request --ack-history-mtu 64 --hci-read-retry --output "$trial"
```

After the unchanged cross-central comparison, use fresh RAM identities and vary one candidate option at a time. Keep the 210-second seated hold and the same follow-up frame. Add an undocked sleep/wake regression before considering any default change. Leave installed Rev 45 in place when ending the RAM checks.

[Offline replay and build receipt](evidence/m23-rev45-bluetooth-parity-offline.json) · [Rev 45 fast-profile patch](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/patch_compress.py#L559-L567) · [Rev 45 ACK history](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/message_transport.c#L79-L104)
### Run the matched grayscale workload while worn on the Mac bench

**December 3, 2026.** Run the [undocked sequence](#resume-the-matched-undocked-comparison) with the pinned exact-frame APK, the Q25 selected by its wireless ADB serial, and the Mac connected to the case over USB. Start the H4 capture before opening Faceclaw and verify both contacts open for each worn hold. Use the Q25 clock for the idle boundary and the app and HCI logs. When transferring binary HCI through a shell that converts line endings, encode it with base64 on the phone and decode it on the Mac before replaying it.

Use the [pair 042 source and hashes](evidence/m23-identical-scene.json) to qualify the toolchain. On the Mac the rebuilt control matched both published image hashes. For a fresh identity, build from `ca0879a6fd1b88571ebe2e5fd457229639eee8c3` with `--audio-mtu-check --run-ticks 12000 --awake-touch --no-forced-disconnect --panel-crystal-delays --touch-wait-rx --touch-wait-cmdact --connected-wake-fallback --ambient-live --ambient-reference-curve --ambient-indoor-curve --imu-probe --wear-report`. Pair one side at a time. Back up the exact installed APK, both Daily and Lab preference files, the profile selector and snoop mode. On this Q25 the benchmark APK still dialed the Daily addresses with Lab active. Updating the two connection fields in the backed-up Daily preference file to the RAM identities and restarting gave the expected standalone Lab route. Restore the five original files at teardown.

| Worn result | Rev 45 Daily | openFCLW RAM 066 Lab |
| --- | ---: | ---: |
| Fixed-scene interval | 209.479 s from initial to next bilateral ACK | 210.204 s timed after both contacts opened |
| Extra presentations during the hold | 0 | 0 |
| Original encrypted links through the wake frame | Both | Both |
| Bilateral updates after idle | 12 | 12 |
| App-observed inter-lens ACK gap, min / median / max | 5 / 18 / 36 ms | 181 / 211 / 285 ms |
| Exact crop replay | Initial, 12 updates, black, restored | Same 15 scenes on each link |

Rev 45 initially paused display traffic on the charging report and resumed the session after undock. Both worn runs started with wearer-confirmed grayscale on both lenses. Both used LE 2M, 15 ms interval, peripheral latency one and a 5-second supervision timeout during the hold. The RAM pair negotiated ATT 64 left and 220 right. Rev 45 acknowledged the mirror shutdown. Lab Mode presented a black image and restored the matching grayscale image on both lenses. The wearer saw both lenses go dark and return. The Lab check measured the display path. The ACK gaps measure different protocol operations, and panel rail state and optical skew were outside the measurement.

The paired seated timeout did not recur in this worn run. Its trigger and repeatability remain open. Keep fresh runs clocked from the phone, and record separate seated and worn outcomes. Matched installed-build power, battery runtime and physical peak RAM are still open. [Mac worn comparison receipt](evidence/m23-identical-undocked-mac.json)

Both case readbacks recorded fifteen presentations per temple and zero transport errors. The normal-boot releases restored the case routes without flash writes. The Q25 original APK and five preference files verified after restore. Android initially reported 95 historical RAM bonds and the two finished pair 066 bonds removed through its bond API. An adapter restart reloaded older trial records. With the adapter off, the cleanup backed up the on-device bond store and removed only sections in the four confirmed test address ranges. This removed 166 saved test records, including cached records. Retained sections were preserved, and zero test sections remained after restarting Bluetooth. Keep bond material and the rollback copy on the device.

After cleanup the Mac received both installed Rev 45 advertisements, and Android listed both stock LE bonds. Daily Faceclaw still timed out before a GATT connection on the Q25. The shell scan hit an Android package-attribution error and did not establish what the Q25 could receive. The wearer took over the phone reboot and Daily Mode reconnect. The post-restore phone connection remains unverified.

### Restore the Rev 45 address types and start a battery baseline

On December 3 the Q25 still timed out before GATT after the phone reboot. Both Rev 45 advertisements were visible to the Mac and the wearer saw Even's UI. The [successful worn trace](#run-the-matched-grayscale-workload-while-worn-on-the-mac-bench) added each stock peer to the controller filter list with address type 1, which is random. The failing trace added each with type 0, which is public. Both Faceclaw builds used the saved physical addresses. A shell GATT check with the random address type connected to each temple, enabled encryption with the saved bond, and completed service discovery.

The on-device bond store had exactly one matching section per stock temple with `DevType = 2` and `AddrType = 0`. With Bluetooth stopped, back up the store privately on the phone. Update only those two verified `AddrType` fields to 1 and preserve the file owner, mode, and SELinux context. Restart Bluetooth and verify that the app connects using the original keys. This repair restored both encrypted links, bilateral Faceclaw authentication, the settings battery reply and a wearer-confirmed grayscale frame. Keep the backup and raw captures local.

Use `python3 firmware/standalone/hardware/stereo/q25-ack-snoop.py "$trial" --battery < "$h4_capture"` to read validated settings-battery reports. Identify the reporting link from the event. Rev 45 sent one headset battery percentage through the right link. The payload leaves the underlying gauge and any aggregation unspecified. Record it as headset telemetry and leave independent per-temple levels open. The bench had no temple current meter, so this procedure measures reported battery level and timing.

With both temples worn, hold marker 0 and the requested brightness setting of 20 for at least five minutes. Record the timestamps on the Q25 and check the HCI trace for new PRESENTs, link changes and settings battery replies. The first hold was 304.096 seconds with zero new presentations and both original encrypted links. The reported headset battery was 100% before the hold and again 218.751 seconds into it. A mirror double-tap sent the all-zero crop and the phone acknowledged shutdown. The second double-tap restored the canonical grayscale crop on the original links. This establishes the display-on and wake telemetry on Rev 45. Current draw, discharge to a runtime endpoint, and the continuous microphone phase are open. [Baseline receipt](evidence/m23-rev45-battery-baseline-mac.json)

### Match the Rev 45 hold and measure openFCLW RAM use during mono streaming

Use the same signed exact-frame APK, scene marker 0, and requested brightness setting 20 as the Rev 45 baseline. Use wireless ADB on the Mac and a known unused Q25 RAM pair identity. Build the RAM images with the [worn comparison flags](#run-the-matched-grayscale-workload-while-worn-on-the-mac-bench), plus `--audio-live "$lc3" --audio-newlib "$newlib" --battery-report --stack-watermark`. Pin liblc3 to `96a3af0beb5487aca3b98a4b992a539a1f6d80d1`. Use the qualified ARM newlib headers and Cortex-M soft-float ABI libraries. Load through the case one temple at a time, verify the installed Rev 45 image first, and keep both loads in RAM. If charging mode sends the regular layout command after undock, capture that trace and reopen Faceclaw while both contacts are open. Require a fresh bilateral standalone frame and wearer confirmation before starting the clock.

Hold the fixed scene for five minutes from the Q25 clock and verify zero new PRESENTs and no BLE link changes. From the mirror, blank and wake once and replay the outgoing bands to verify the all-zero crop followed by the canonical grayscale crop on each lens. Then exercise manual Voice Input in the same Lab session. Route the temporary voice provider to a localhost fixture through ADB reverse. Start the streaming timer with the first complete mono packet, count LC3 groups and gaps and verify stop and the next stereo frame. Compare the negotiated left interval at mic enable and after stop. Decode packet metadata with `q25-ack-snoop.py --battery --audio-timing`. Keep any voice upload in the local fixture and report only the resulting audio format and packet statistics.

The opt-in startup marker fills free stack from the end of BSS to the initial stack pointer before the first C frame. After reseating, the case readback reports the contiguous untouched prefix and the touched span to the stack top. Treat this as a lower bound on the stack depth reached across the workload. Add the measured span to the linker's allocated static RAM for the corresponding lower bound on combined application RAM use. Keep the figures distinct from stack reservation, configured memory regions, and per-phase peaks. Restore both normal Rev 45 boots, the original phone APK and profiles and the original HCI logging setting.

**Mac pair 067.** The worn display held for 304.709 seconds, compared with 304.096 seconds on Rev 45. Both BLE links stayed connected, with zero presentations during the hold. The reported headset battery stayed at 99% before and during the hold. The standalone battery field is a voltage-based estimate in this diagnostic. The mirror blanked both lenses and restored the exact grayscale crop, with the wearer confirming both transitions. The wire replay also recorded an extra black frame during the wake sequence.

The first Voice Input attempt produced no mic command with the app's wake-word action set to Ignore. Setting the temporary Lab action to Voice Input and reopening the app enabled the manual button. The two controller links persisted. Room noise streamed through the right link and into the local fixture as 16 kHz mono PCM. HCI received 121 consecutive groups from counter 0 to 120 over 6.839 seconds. The median gap was 50.5 ms and the maximum was 140 ms. Firmware readback matched 121 transmitted groups and recorded a successful codec close. The left link moved to a 40 ms interval before mic enable and returned to 15 ms after the acknowledged stop. Both lenses acknowledged a fresh shifted grayscale frame on the original links after recording.

| Readback measurement | Left | Right |
| --- | ---: | ---: |
| Allocated static RAM | 557,666 bytes | 569,166 bytes |
| Deepest stack span observed | 1,492 bytes | 3,296 bytes |
| Combined RAM use lower bound | 559,158 bytes | 572,462 bytes |
| Untouched stack prefix | 3,080 bytes | 3,220 bytes |

Both readbacks released installed Rev 45 with zero flash writes. A stock stack watermark was unavailable. The timed display and short mono checks provide RAM and transport evidence. Full battery runtime belongs in matched daily-use testing, and current draw still requires a temple power measurement. [Pair 067 receipt](evidence/m23-openfclw-ram-mac-067.json)

### Trace the paired seated timeout on the Mac

Use the [pair 042 exact-scene recipe](#compare-the-identical-scenes-with-both-temples-seated) at firmware source `ca0879a6fd1b88571ebe2e5fd457229639eee8c3` with a new RAM identity. Add `--hci-read-trace --undock-trace --power-status --live-log` and retain the original display flags, including `--no-forced-disconnect`. Leave both temples seated on powered USB. Start the Mac's `scan.py` before the RAM boots, start Q25 H4 capture before the app connects, and use the same signed exact-frame APK in Lab Mode over wireless ADB. The Mac scanner records each distinct temple telemetry sample. The HCI read trace logs controller SPI ingress and parsed disconnect events for case readback.

Verify the installed Rev 45 identity before each RAM load and pair one temple at a time. Wait for the first stereo acknowledgment at marker 0. Advance markers 1–12 with a bilateral acknowledgment before each advance, then blank and wake using the phone mirror. Start idle from the restored frame's last acknowledgment and leave the marker fixed. Compare both Q25 link generations, any host disconnect command, the last and next distinct Mac telemetry samples, and each temple's final handle, VBUS, controller-ready samples and SPI ingress counters. Read both temples back after a paired loss or a 210-second hold. Keep raw traces local and verify the normal Rev 45 releases and original Q25 profile after cleanup.

**Mac pair 068 reproduced the seated timeout.** With both temples seated, the Q25 logged 15 bilateral frame acknowledgments on the original encrypted links. Wire replay verified all 12 alternating updates, the black frame, and the restored grayscale crop. The workload script stopped because it expected a second wake frame. One restored frame was sufficient, and the Q25 capture verified it. For this fixture, wait for one bilateral wake frame and validate its crop before starting idle. The Q25 HCI capture continued throughout. The Mac scanner resumed before the loss after a gap of roughly 100 seconds and received no fresh temple telemetry after the drop.

The left link timed out 128.404 seconds after the wake acknowledgment and 152.403 seconds after Faceclaw reported session ready. The right followed 118 ms later. Both used LE 2M, a 15 ms interval, peripheral latency 1, and 5 seconds of supervision timeout. Both reported reason `0x08` without a host disconnect command on either active link. Compared with pair 042, the ordering and reason recurred about 30 seconds earlier in the session.

The last live samples were about 7.4 seconds before the left drop and 6.3 seconds before the right drop. Both showed VBUS present, transport ready, the phone handle still set, and an unchanged VBUS event mask. Case readback found that both retained their handles and their disconnect counters stayed at the pre-drop values. The SPI ingress counters had no malformed headers, FIFO faults, or other recorded read anomalies. The left VBUS sample differed during its later case readback, so it cannot timestamp a power change at the loss. The trace confirms that the Q25 saw both links time out while both temple hosts retained their connection state. The controller or RF trigger remains unresolved.

Both case readbacks restored routing and released the temples to installed Rev 45 with zero flash writes. The case reported both contacts seated and no OTA session. The two pair 068 bonds were removed. The Q25 recovered its original APK, five profile files and snoop setting. After reopening Faceclaw, the Daily app authenticated both saved Rev 45 temples and reached session ready. [Pair 068 receipt](evidence/m23-seated-timeout-mac-068.json)

### Trace the READY pin and IOM6 through seated idle

Use the [Mac pair 068 workload](#trace-the-paired-seated-timeout-on-the-mac) with the same signed APK and link settings. Use an unused pair index and add `--ready-trace` to the pair 068 build flags. Mac RAM pair 108 used the Mac bench on December 3, 2026. The pair index identifies the RAM build and does not imply a shared trial sequence across benches.

Keep both temples seated on powered USB and record Q25 HCI over wireless ADB. Leave the Mac scanner and phone capture running from before connection through the end of the hold. Verify all 12 updates and the black and restored-grayscale crops on both original links. Start the 210-second hold at the later of the two restored frame ACKs and read back after both links drop or the hold ends. Verify both normal Rev 45 boots, both case routes, zero flash writes, the original Q25 APK and profile settings, and Daily authentication on both temples.

The recorder uses separate retained rings for 24 GPIO interrupts and 64 host observations per temple. The IRQ handler snapshots READY, GPIO latch and enable, and NVIC pending and enable before clearing the GPIO latch. The host samples changes during its existing idle loop and writes a heartbeat every two seconds. The receive path marks the IOM6 read attempt, header result, payload completion or timeout, and H4 packet type. It records controller event codes and packet lengths without payload bytes. The case report lists entries oldest first, exposes the write counts and gives the full crystal and host tick for the newest entry in each ring. A stored crystal timestamp is the low 16 bits of the 32,768 Hz crystal count divided by 128. Unwrap backwards from the full tick when adjacent events are less than 256 seconds apart. For the polled build, match the completed-H4-packet counter in the Mac advertisements to the retained H4 reads by counting backwards from the readback total. The Mac arrival times bound when those packets had already been serviced, with clock offset and capture latency to account for. Software samples leave sub-sample pin activity and events inside the controller unobserved.

**Mac RAM pair 108 reproduced the drop.** The initial right pairing attempt returned GATT 133 while Faceclaw was also trying to connect. Retrying with Faceclaw stopped verified the right bond. Faceclaw authenticated both temples and held the original encrypted links through all 12 updates and the exact black and restored-grayscale crops. The links used LE 2M, a 15 ms interval, peripheral latency 1, and 5 seconds of supervision timeout. The left timed out 93.362 seconds after the wake acknowledgment, and the right followed 133 ms later. Both reported `0x08`, with no Q25 host disconnect request on either active link.

The physical build polls READY for IOM6. Both readbacks had zero GPIO ISR entries. The GPIO enable, latch and NVIC pending bits were set in all retained host samples, while NVIC IRQ 59 was disabled. In each 64-entry ring, the 11 idle samples had READY low and all 12 decoded H4 packets had completed IOM6 receive. Neither ring showed a bad header, FIFO timeout, or H4 Disconnect Complete. The cumulative HCI fault and disconnect counters corroborated the rings, and both hosts retained their phone handles. The already-pending GPIO bit was therefore compatible with working transport and does not establish a missed interrupt.

The retained host histories spanned 21.891 seconds on the left and 20.824 seconds on the right. One right live record during the frame updates showed VBUS absent. All live samples during the actual idle hold showed VBUS present. Packet-count correlation places the last READY/SPI ring entries roughly 0.7 seconds or more before the Q25 left timeout and 2.1 seconds or more before the right timeout, using the most conservative matched advertisement on each side. These are approximate bounds from the nominal crystal rate and Mac-to-Q25 clock alignment. No fresh Mac advertisements arrived after the drop. The Q25 capture spans the loss. The temple rings show the lead-up, leaving the state of READY and the controller at the instant of timeout unverified.

Both temple readbacks verified the normal release to Rev 45 and restored both case routes with zero flash writes. Case telemetry showed both contacts seated and no OTA session. The Q25's original APK, five profile files and snoop setting were restored, and Faceclaw authenticated both saved Rev 45 temples in Daily Mode after reopening. Only the two pair 108 bonds were removed. Building with the READY trace disabled reproduced the two pair 068 images byte for byte. [Mac RAM pair 108 receipt](evidence/m23-ready-seated-mac-108.json)

### Follow the seated left BLE link over the air

**Mac bench preflight, December 3, 2026.** USB inventory (`ioreg -p IOUSB -w0`) and serial ports showed the case connection and no BLE capture adapter. The owner confirmed there was no sniffer on the bench. Core Bluetooth can report temple advertisements, as in pairs 068 and 108. It does not expose the data-channel packets of the Q25-to-temple connection. The Q25 HCI capture records the phone's host-controller boundary. The RF trial was blocked before RAM boot and produced no new link measurements.

Use a passive sniffer that follows a connection from its request through the switch to LE 2M. One supported option is a Nordic nRF52840 dongle running [nRF Sniffer for Bluetooth LE](https://docs.nordicsemi.com/r/bundle/nrfutil/page/nrfutil-ble-sniffer/wireshark_sniffer_running.html) with Wireshark. Verify the adapter can see both directions of an encrypted LE 2M connection before the hold. Packet direction and link-layer timing are sufficient for this observation.

1. Repeat the [Mac pair 108 RAM-only workload](#trace-the-ready-pin-and-iom6-through-seated-idle) with an unused pair index and the forced right disconnect disabled. Keep both temples seated on powered USB. Start the [Q25 HCI capture](firmware/standalone/hardware/README.md#trace-display-acks-on-the-physical-q25) and Faceclaw logs over wireless ADB before connecting. Arm the sniffer on the fresh left RAM advertisement before permitting the Q25 to connect.
2. Verify the left connection request and continued bidirectional data-channel packets after the link switches to LE 2M. Record the Mac-to-Q25 clock offset and uncertainty at the start and end. Keep the capture running across the 12 updates, black frame, and restored stereo frame, then through the 210-second seated hold or both disconnect events. Identify both failing HCI link generations and mark their reported timeouts on the aligned timeline.
3. Compare the last packets in each direction and check the sniffer's connection-event continuity across the five-second supervision window. Continued Q25 packets with missing replies identifies a missing response at the capture point, leaving temple reception and RF conditions open. If the sniffer loses synchronization, the direction of failure remains inconclusive. Keep the raw captures local, read back both temples, restore Rev 45 and the Q25 settings, and commit a sanitized receipt.

### Check the Q25 MediaTek controller log

**Phone-side preflight, December 3, 2026.** Wireless ADB and `su` identified the MT6789 Q25 user build running kernel `5.10.198-g2a873a3511ee`. Android HCI snoop was already set to `full`. The MediaTek Bluetooth HAL had `/dev/stpbt` open. The dedicated connectivity logging properties included Bluetooth, and the kernel exposed the separate `/dev/fw_log_bt` character device.

Read one block as root with `timeout -k 1 3 dd if=/dev/fw_log_bt of=/dev/null bs=4096 count=1`. The read opened successfully and returned zero bytes with status 0. A checksum-verified offline inspection of `bt_drv_connac1x.ko` (SHA-256 `3b95adb49738f450364762d9561e1442b0c4facd06d8988e18c64bf410327ad3`) found that its read handler calls `connsys_log_read_to_user` and its poll handler checks the dedicated buffer size. The driver includes log enable and level controls. The installed logger inventory provided no verified trace configuration or decoder for per-link radio TX and RX. The empty read samples the current configuration only.

Inspect `/sys/kernel/tracing/events/connsys_trace_event/bt_evt/format` without enabling tracing. It exposes a packet action, parameter, data length and string. Its format alone establishes neither RF direction nor a connection-event identifier. A kernel probe on `stpbt` would observe the host-controller transport. A boot-time KPM could collect earlier kernel or firmware-buffer activity if a usable trace source is identified.

**Acceptance remains open.** Before starting the seated RAM run, demonstrate controller records for both directions of one established BLE link and identify a link key such as its connection handle or access address that can be correlated with the Q25 HCI log. No logger settings were changed, no KPM was installed, and no glasses trial was started. The [passive left-link procedure](#follow-the-seated-left-ble-link-over-the-air) remains available with a compatible sniffer.

**Activation follow-up, December 3, 2026.** The Q25 reported controller firmware `t-neptune-main-soc2_2-2118-MOET_SOC2_2_E1_MT6631_ASIC_MINIROM-20231117172901`. Inspection of the same pinned module confirmed that ioctl `0x4004fc02` returns the configured log level and `0x4004fc00` sets logging on or off using an immediate argument. With Bluetooth already on, a temporary Android arm64 helper used those controls via `su` over wireless ADB. It sampled the configured level `0x02` without changing it, with a 12-second deadline and a 512 KiB threshold checked after each read. It disabled logging after capture and removed the temporary phone files.

The driver logged an initial off state. Both enable and disable returned 0. The probe crossed its byte threshold in about 7.6 seconds, after 142 reads and 524,408 bytes. Configured level remained `0x02`, Bluetooth stayed on, and HCI snoop remained `full`. The raw sample is kept locally (SHA-256 `2816bf8c4dfbc415806a9e8475a020639a990937eb7d8f17ca6b8c415d991600`).

**Per-link decoding is still unverified.** The stream is binary. The [MediaTek USB firmware-log example](https://lists.infradead.org/pipermail/linux-mediatek/2021-August/027837.html) describes link-layer diagnostics on a different transport. That example does not specify how to decode the Q25 dedicated-buffer records. A firmware-matched decoder or record schema still needs to demonstrate radio direction and a link identifier before the sample can be used to interpret the seated drop. No glasses trial was started and no new paired HCI capture was taken.

**Decoder search, December 3, 2026.** The rooted vendor-file check found `/vendor/firmware/soc2_2_ram_bt_1d_1_hdr.bin` (SHA-256 `6dca29aaad2b37d5f4feefd2d4cd2d014505460b2bb44c07889a340258f91dfb`). Its embedded build tag exactly matches the value of `vendor.connsys.bt_fw_ver` recorded above. The phone inventory and public search turned up no matching event dictionary or decoder. Keep the firmware patch and controller sample local.

The saved sample matched its recorded SHA-256. `tcpdump -n -r sample.bin -c 1` rejected the file format, and the sample contained neither btsnoop nor pcapng headers. An offline check for the MediaTek USB diagnostic framing tested tags `0x05ff` and `0x05fe` followed by a little-endian payload length. The sample had 11 in-bounds `0x05ff` candidates and zero `0x05fe` candidates, with zero candidates ending at another matching frame. It also lacked the USB example's outer header and sync bytes. The public driver example describes USB transport and queueing, leaving the Q25 shared-buffer event layout unresolved. [MediaTek USB patch and capture example](https://lists.infradead.org/pipermail/linux-mediatek/2021-August/027837.html)

The sample still yields no verified BLE link identifier or TX/RX direction. The firmware dictionary or matching vendor analyzer would need to decode both directions and allow alignment to HCI before qualifying this route. The seated RAM-only repeat and paired HCI capture were not started.

**Embedded dictionary extraction, December 3, 2026.** The checksum-verified `soc2_2_ram_bt_1d_1_hdr.bin` contains an XZ stream at file offset `0xa42d0`. Decompress from that offset with XZ validation. The stream reaches EOF with no trailing bytes and yields 123,566 bytes (SHA-256 `9f48b130eff72c6aa6af405f9e9b6b045f463376ce889289d4928d3d6b3f19be`). Its text contains 2,182 event definitions with numeric ID, name, module, category and level. There are 2,179 unique IDs. Preserve both definitions for each of the three duplicate IDs. Keep the firmware and the extracted dictionary local.

Applying the dictionary to little-endian 16-bit values at eight-byte-aligned positions in the saved sample resolved 57,802 of 65,551 candidate positions. That alignment had the most matches among the four tested even-byte phases. Recurring matches include `LM_LL_PREPARE_PKT` (`0x5052`), `HAL_TRX_LL_ASSMNT_INFO` (`0x6c28`) and `LL_END_MASTER_CONNECTION_EVENT_MD_0` (`0x6466`). The low argument byte in `0x6c28` clusters on `0x08` and `0x09`, with similar clustering in `LM_LL_STOP_NEXT_ACT`. That is a candidate internal discriminator. The dictionary gives event names and levels without argument definitions. Neither value has been mapped to an HCI handle or temple.

The saved sample had no aligned matches for `LL_RX_PKT`, `LL_RX_EN_Q` or the named `LM_LL_TX_*` and `LM_LL_RX_*` control events. The partial decode establishes controller scheduler activity and packet preparation. Actual TX/RX on the left temple link remains unverified, so the seated RAM-only repeat was not started. No settings changed on the phone.

### Isolate the two temples in the MediaTek controller log

Mac RAM pair 106 used source `84380690ce89a1d66a3d3973d7d7dfb95e859e8a` with `--audio-mtu-check --run-ticks 1200 --no-forced-disconnect --panel-crystal-delays`. This bench used pair index 106 as a fresh local identity. Set the Q25 Bluetooth stack tag to Verbose and HCI snoop to `full`, then restart Bluetooth and verify the adapter is on. Stop regular Faceclaw to prevent a competing connection. With both case contacts present, boot only the target temple in RAM via the pinned Rev 45 verified route. Use the address-scoped `PairTrial` helper and hold its GATT link for eight seconds after bond verification. Read back and release that temple before booting the other side.

Enable `/dev/fw_log_bt` at configured level `0x02` before opening GATT, timestamp the offset of every read using phone wall time, then disable firmware logging after the hold. Save full HCI locally and filter by the peer address from the connection complete event and by handle generation. Prefer post-capture filtering so the original connection, encryption, and disconnect evidence remains available. Use an interior hold window to avoid treating the firmware chunk read timestamp as the exact event time.

Both isolated connections encrypted with HCI handle `0x0200`. From five to 10.5 seconds after helper launch, `HAL_TRX_LL_ASSMNT_INFO` had 151 left and 129 right records with `0x08` in the same low nibble and zero `0x09`. The nine `0x09` assignment records in the left capture all arrived in one read 2.188 seconds before its helper launched. The right capture had none. This rejects a fixed left/right assignment for the two values. Their meaning as a controller context or subtype remains open.

In the older sample, each value occupied the same argument position in the same events. The assignment record was immediately between `LL_HDR_PKT_LEN` and `HAL_RADIO_SET_RADIO_MODE` for 177 of 192 `0x08` records and 808 of 835 `0x09` records. `LL_END_MASTER_CONNECTION_EVENT_MD_0` followed six records later for 173 and 803, respectively. `LM_LL_PREPARE_PKT` most often carried `0x88` and `0x89` in the same byte. These layouts associate the values with the same scheduler sequence. They do not establish the argument's meaning or per-link radio TX/RX.

Both readbacks restored the case routes and released the temples to Rev 45 with zero flash writes. Cleanup removed only the two new bonds, verified the other bonded addresses, restored the original snoop mode, and reopened Faceclaw. Bluetooth remained on with Verbose enabled as requested. [Sanitized receipt](evidence/q25-mtk-isolated-link-map-mac-106.json)

### Reverse temple connection order in the MediaTek log

Use fresh Mac RAM pair 109 built at `ad747f8d6f59338bd029c365133e725817e1e4f0` with the [pair 106 flags](#isolate-the-two-temples-in-the-mediatek-controller-log). Keep both case contacts present and load both temples in RAM using the Rev 45 verified route. Leave Faceclaw stopped. Set HCI snoop to full and record the controller buffer at level `0x02` with a Q25 wall-clock timestamp and file offset for every read. Start the recorder before connecting. Run the address-scoped GATT helpers separately so the first link is active before the second connects. Hold both briefly, close the first, keep the second connected for six seconds, then close the second. Require HCI to show the requested successful connection order, bilateral encryption, overlap and both disconnects before reversing the order. Reuse the two volatile bonds for the reversed round.

| Start order | First link | Second link | Assignment records while both encrypted, 0x08 / 0x09 | Assignment records from one second after first disconnect to 350 ms before second disconnect, 0x08 / 0x09 |
| --- | --- | --- | ---: | ---: |
| Left first | Left, HCI `0x0200`, log `0x08` | Right, HCI `0x0201`, log `0x09` | 232 / 243 | 0 / 135 |
| Right first | Right, HCI `0x0200`, log `0x08` | Left, HCI `0x0201`, log `0x09` | 250 / 264 | 0 / 137 |

In both rounds, only `0x08` appeared in the first encrypted-only window for `HAL_TRX_LL_ASSMNT_INFO`, `LM_LL_PREPARE_PKT` and `LM_LL_STOP_NEXT_ACT`. Both values appeared when both links were up. The latest chunk containing a `0x08` assignment arrived 0.812 s after the first disconnect in left-first and 0.602 s after it in right-first. Chunk arrival time does not establish when those events occurred. The later second-only window contained `0x09` without `0x08`. Both values were absent in the checked pre-connection and post-disconnect windows for those IDs.

This associates the low nibble with the first and second active link contexts in this fixture. The mapping reversed with the temples, and the surviving link kept `0x09`. The captures do not establish a mapping rule for additional concurrent links, exact RF TX/RX, MIC status, or what initiates the seated timeout. The seated timeout was outside this controlled connect/disconnect test.

Read back and release both temples. Both routes returned to Rev 45 with zero flash writes. Remove the two test bonds, preserve the other bonded addresses and restore the original snoop mode. Both contacts were still seated when Faceclaw reopened, with Verbose left enabled. [Sanitized receipt](evidence/q25-mtk-connection-order-mac-109.json)

### Capture both Q25 controller contexts through the seated timeout

Use Mac RAM pair 111 at `f18763767cf9b016b163248434a28f2eb00587ca` with the [pair 108 READY and SPI flags](#trace-the-ready-pin-and-iom6-through-seated-idle). Keep both contacts seated in the powered case. Back up and verify the installed Q25 APK and five profiles before temporarily loading the signed pair 108 benchmark APK. Bond sequentially with Faceclaw stopped. Before launching the app, force-stop it again and write and verify the Lab selector so the process loads the correct display route. Pair 110 authenticated both temples but chose the stock layout path and timed out on create-layout ACKs. HCI showed host-initiated `0x16` closes, and no seated hold began. Both pair 110 temples were read back and returned to Rev 45 before trying the fresh pair.

Start full Q25 HCI snoop and MediaTek controller logging at the existing level `0x02` before app launch. For each firmware read, save byte offset, length and Q25 wall-clock arrival time. Use the exact twelve stereo updates, blank, and restored-frame sequence from pair 108. Verify HCI connection generation and order before applying the [pair 109 context mapping](#reverse-temple-connection-order-in-the-mediatek-log). Read eight-byte-aligned records against the embedded MT6631 dictionary. Keep raw HCI, firmware data and the byte-offset index local.

Pair 111 acknowledged all twelve stereo updates on the original links. Wire replay showed both expected grayscale crops, the black crop and the restored initial crop on each temple. Left was HCI handle `0x0200` and MediaTek context `0x08`. Right was `0x0201` and context `0x09`. Both ran LE 2M, 15 ms interval, latency 1 and five-second supervision. HCI reported `0x08` on the left 154.371 seconds after wake and on the right 117 ms later. Neither link had a host disconnect command. The most recent HCI ACL completion was about 42.5 seconds before each timeout.

The firmware capture contained 12,916,216 bytes from 3,514 reads. The 5-second window ending at the left timeout held 322 left-context and 321 right-context assignment records. Each context had 32 in the final second. The last reads containing their assignment, preparation and stop-next records were about 37 ms after the left HCI report and 1.359 seconds after the right HCI report. The right tail was five assignments delivered in a late batch after roughly one second without these records. Chunk arrival cannot establish whether any of those scheduler events ran after HCI reported the loss. The paired timeout occurred while both sets of scheduler records were still arriving.

Compare the 16.840-second update window, with 120 outgoing and 120 incoming HCI ACL packets per temple, with an equally long encrypted idle window containing zero host ACL packets. The low nibble at zero-based byte 2 in `LM_LL_PREPARE_PKT` matched the `0x08` or `0x09` context. Its byte 4 took nine values under active traffic and two during quiet idle on both links. `LL_END_MASTER_CONNECTION_EVENT_MD_0` usually occurred six records after `HAL_TRX_LL_ASSMNT_INFO` and carried no separate consistent `0x00` or `0x01` slot byte. Its little-endian word at bytes 4–7 most often advanced by 96 in both windows, consistent with a timing field. No field could be assigned to a per-packet TX/RX counter, RSSI, CRC/ACK, missed-anchor status or CCM MIC. An HCI-quiet window does not verify an empty-PDU radio trace.

Both temple readbacks retained a phone handle with the same single disconnect count as the live trace and no SPI receive faults. The last live PMIC samples showed VBUS present. Both case routes restored and normal Rev 45 releases passed with zero flash writes. The original Q25 APK, profiles and snoop mode were restored, only the two experimental bonds were removed, and Faceclaw reopened. [Sanitized receipt](evidence/q25-mtk-seated-drop-mac-111.json)

### Check PTA outcomes and temple radio readback

**Offline review of Mac pair 111, December 3, 2026.** Match the embedded MT6631 event dictionary against little-endian event IDs at the start of each eight-byte record in the saved controller capture. Use Q25 chunk-read timestamps and the first HCI timeout to define the final five-second window. The alignment yielded 15,514 `CO_LE_SET_PTA_REQ` (`0x0829`) records in the full trace, 402 in the final five seconds and 36 in the final second. The first argument took values `0x0000` and `0x0001` in equal numbers in the final five seconds, as it did during the sampled quiet hold. The two values occurred in different recurring positions in the scheduler sequence. The dictionary identifies setting a PTA request and provides no grant/deny field definitions.

The dictionary entry `LL_LC_RX_MODE_ABORT_PTA_DISALLOW` (`0x646c`) and all six `HAL_LL_HW_COMP_GRANT_TIMEOUT_ASSERT` IDs had zero aligned matches in the full trace. Shifting the eight-byte phase produced some matching words in argument positions, so those were excluded. The capture therefore verifies PTA request activity while leaving the arbitration outcome open. No repeat trial was started on this evidence.

The case recovery path reads Apollo application RAM. The separate EM9305 reports to the Apollo over SPI HCI. In this image, `physical_connection_event[0]` counts HCI LE Connection Complete notifications and the other entries record the latest handle, subevent and status/role. READY/SPI, HCI ACL and disconnect counts are host transport observations. Neither temple dump contained an internal link-layer event counter, a supervision timer residual, a last valid RX timestamp or RSSI, or a radio CRC-error counter. Q25 HCI had no Read RSSI or Read Failed Contact Counter command on the two failing generations. The [EM9305 datasheet](https://www.emmicroelectronic.com/sites/default/files/products/datasheets/EM9305-DS.pdf#page=109) documents a separate authenticated controller memory interface. This review established neither access to those live controller fields on the installed build nor their retention after a disconnect.

An ordinary `connEventCount` advances even when a device skips listening or the central skips transmission. Comparing final counters cannot identify the last received packet. A last CRC-valid RX event index or timestamp, correlated to the same link and anchor timeline at each controller, could provide that comparison. [Bluetooth Core Specification, Link Layer §4.5.1](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-62/out/en/low-energy-controller/link-layer-specification.html)

### Compare the scheduler sequence before the paired timeout

Use the [pair 111 firmware capture](evidence/q25-mtk-seated-drop-mac-111.json) and dictionary. For each eight-byte-aligned `HAL_TRX_LL_ASSMNT_INFO` (`0x6c28`) record, group by the low nibble of byte 2 and compare the exact next six record IDs. Assign the sequence to the chunk that supplied the last byte of the assignment record. The control is the same 16.840-second HCI-quiet encrypted interval used in the payload comparison. The failure window is the five seconds ending at the first HCI timeout.

The common prefix was `6788 6786 5059 505a 3449`, corresponding to radio mode, standby, stop-next-action and two anchor-update records. No exact six-record sequence was new in the failure window. The relative frequencies changed sharply.

| Context | Normal ending `0x6466` at +6, idle → final 5 s | Dominant alternate sixth ID, idle → final 5 s |
| --- | ---: | ---: |
| Left `0x08` | 530/1,142 → 12/322 | `0x352c` scheduler pick check, 573/1,142 → 308/322 |
| Right `0x09` | 555/1,118 → 17/321 | `0x6788` set radio mode, 545/1,118 → 304/321 |

Walking up to 64 records forward with a stop at the next assignment yielded 555 normal endings per context in the idle interval and the same 12 left and 17 right in the final five seconds. The first five seconds of the quiet control yielded 176 normal endings on each side. There were zero normal endings before the next assignment in the final four seconds before each link's own timeout. The last assignments associated with a normal ending were read 4.925 s and 4.486 s before the left and right HCI timeouts, respectively.

Within 12 records or before the next assignment, `STATE_EXT_LL_NO_PKT` (`0xdc00`) appeared in 389/1,142 left and 545/1,118 right idle sequences, rising to 212/322 left and 304/321 right in the final five seconds. The normal ending gave way to existing scheduler and no-packet paths. No PTA-disallow, known BLE RX-abort, or preempted ending ID appeared before the next assignment in that final window. These sequences show a controller status-path change while scheduler activity continues. They do not identify a PTA denial, confirm a TX/RX engine trigger, or establish which end first lost the RF exchange. Chunk-read times bound observation and may lag the underlying events.

### Repeat the seated timeout with only the left temple connected

Mac RAM pair 114 used firmware source `87bc05e8edde1978738046cbb2d0d728aa7e7225` and the same READY, SPI and display build flags as pair 111. Leave both temples seated on powered USB. Stop regular Faceclaw on the wireless Q25, capture full HCI and level `0x02` MediaTek firmware logs, then boot and bond only the left temple. Leave the right temple on installed Rev 45. After the pairing helper closes, open one left GATT connection with MTU 64 and request LE 2M, a 15 ms interval, latency 1 and five-second supervision. Verify the negotiated settings in HCI.

Replay the left-temple display bytes from pair 111 at their recorded pacing, including all 151 writes. Send the initial framebuffer and wake leases before the replay and the three captured framebuffer renewals during the hold at about 21.65, 66.77 and 111.90 seconds after wake. Anchor the 240-second limit to the final restored-frame ACK. Pair 112 missed the first display ACK without the startup leases. Pair 113 stalled when the fixture waited for each fragment's ACK before sending the next one. Both were closed by the host before idle. The paced trial 114 replay received 150 ACKs and wire decoding matched the exact 15 left crop hashes from the paired run, including the black and restored frames.

HCI shows exactly one encrypted connection through the measured hold, left `0x0200`, at LE 2M / 15 ms / latency 1 / five seconds. No right or other link was active. The left reported supervision timeout `0x08` 155.135 seconds after the restored-frame ACK, about 0.764 seconds later than the left timeout in pair 111. There was no host disconnect command on the failing generation. The hold carried just the three outgoing lease writes and zero inbound host ACL packets. MediaTek showed `0x08` and no `0x09` assignments. Normal ending `0x6466` appeared after 172 of 356 assignments in the early five-second quiet window and 17 of 330 in the final five seconds. There were zero normal endings before the next assignment in the final four seconds, despite 237 assignments.

The same class of seated timeout can occur with one connected temple and without regular Faceclaw running. This establishes that a second active link is unnecessary for this failure. The similar time since wake does not distinguish Q25, temple controller, or another shared condition in the seated setup. The phone used a direct GATT replay of the paired left workload and lease traffic.

The left RAM readback retained a phone handle and had the prior single disconnect event and zero SPI ingress faults. Normal Rev 45 release and case route restoration passed with zero flash writes. The right was never RAM-booted. Both contacts remained seated. Cleanup removed the one experimental bond, reopened regular Faceclaw and restored the original HCI snoop mode. [Sanitized receipt](evidence/q25-mtk-seated-left-only-mac-114.json)

### Delay the wake replay on the left-only seated link

Repeat [Mac RAM pair 114](#repeat-the-seated-timeout-with-only-the-left-temple-connected) with a fresh RAM identity and independent HCI and MediaTek captures. Mac pair 115 used source `3558e29c436db0d0544c1cb6861afb9ebb20af7a` and the same build flags and direct GATT replay. Keep the right temple disconnected and on installed Rev 45. Authenticate and negotiate link settings normally, then wait 60 seconds from the GATT connection callback before sending the framebuffer lease, wake lease and original display replay. Keep the lease refreshes at the same offsets from the restored-frame ACK. Compare all times against HCI Connection Complete on the measured generation.

| Anchor relative to HCI Connection Complete | Pair 114 immediate replay | Pair 115 delayed replay |
| --- | ---: | ---: |
| Authentication write | 0.376 s | 0.387 s |
| First framebuffer lease | 0.451 s | 60.075 s |
| First wake lease | 0.490 s | 60.114 s |
| Restored-frame ACK | 24.035 s | 83.665 s |
| HCI supervision timeout | 179.170 s | 179.230 s |
| Restored-frame ACK to timeout | 155.135 s | 95.565 s |

Pair 115 had only the left encrypted link, HCI handle `0x0200` and MediaTek context `0x08`, at LE 2M, a 15 ms interval, latency 1 and a five-second supervision timeout. Before the first lease, the only application write was authentication. All 150 display ACKs arrived, and wire replay recovered the same 15 left crops. There was no host disconnect command. The normal ending `0x6466` occurred after 162 of 323 early-awake assignments, eight of 339 assignments in the final five seconds, and none of 292 in the final four seconds.

The restored-frame ACK shifted by 59.630 seconds and the connection-to-timeout interval shifted by 60 ms. Delay of the display and wake workload did not move the fault appreciably relative to connection establishment. This comparison does not separate connection complete from the nearby authentication or encryption events. It does not assign the fault to either radio.

The left readback retained its phone handle with the earlier single controller disconnect count and zero SPI ingress faults. The case restored the route and released the left temple to normal Rev 45 with zero flash writes. Both contacts remained seated, the right never booted from RAM, and cleanup removed only the new left bond, restored HCI snoop mode and reopened Faceclaw. [Sanitized receipt](evidence/q25-mtk-left-delayed-wake-mac-115.json)

### Compare the Q25 and Linux PC on the unchanged left-only workload

Use the transferred Mac Trial 114 left RAM image at source `87bc05e8edde1978738046cbb2d0d728aa7e7225` and verify the image against the package checksum. Use the 151 writes from the supplied Trial 111 replay text, verified against the Trial 111 and 114 HCI captures. Use the Trial 114 HCI timing, initial authentication and lease writes, and the three framebuffer renewals about 21.66, 66.79 and 111.91 seconds after the restored-frame ACK. Keep both temples seated on powered USB. Boot only the left in RAM for each leg and stop regular Faceclaw while a bench client owns the link.

On the Q25, pair with the scoped helper, close its GATT client, then open the replay client and explicitly request 15 ms, latency 1, and a five-second supervision timeout. Also request LE 2M and ATT MTU 64. The bracket captures show Android kept the same encrypted HCI link across that client handoff. The first preliminary run used Android's balanced priority request and negotiated 40 ms, latency 5, and five seconds. It timed out after 193.038 seconds from HCI Connection Complete and after 165.088 seconds from wake. Use the corrected profile for the bracket.

On the Linux PC, record `btmon` on the Realtek adapter before connecting. The first scan returned no LE reports. Restarting the idle adapter restored discovery. Direct BlueZ pairing sent SMP before the temple's application auth, and the attempt stalled. Opening GATT, subscribing to the control notification and sending the reference Faceclaw authentication established encryption and a bond. The subsequent fresh BlueZ connection failed re-encryption with HCI status `0x06` and a host authentication-failure disconnect. The successful measured PC leg kept the pairing link up while the replay client took over. Request and confirm the Q25 PHY, interval, latency and supervision settings before the display replay, and check ATT MTU 64.

The PC received all 150 CFW ACKs. Its 151 display writes and all 15 reconstructed crop hashes matched the original Trial 114. The restored-frame ACK arrived 29.037 seconds after connection. The link timed out with `0x08` at 171.850 seconds after connection and 142.813 seconds after the restored frame, with zero host disconnect commands. The matched Q25 run immediately before it had the same write, ACK and crop counts and timed out with `0x08` at 188.002 seconds after connection and 159.950 seconds after the restored frame. The PC ran on a different host stack and controller with the same temple, firmware, seated power condition and accepted hold settings. This establishes that the failure can occur without the Q25. The initiator of the failed radio exchanges remains unresolved.

The closing Q25 run repeated the matched settings, 151 writes, 150 ACKs and the same 15 crops. It timed out with `0x08` at 188.093 seconds after connection and 160.102 seconds after the restored frame, with no host disconnect request. The two Q25 connection-to-timeout values were 91 ms apart. All measured legs restored the left temple to installed Rev 45 with zero flash writes. The right stayed on Rev 45, the case reported both contacts seated, and the Q25 reopened in Daily Mode with its prior snoop setting. Both centrals' temporary bonds were removed. [Cross-central receipt](evidence/m23-left-only-cross-central-dec03.json)

### Delay the first Q25 connection after the same RAM boot

Repeat the matched Q25 leg with the same Trial 114 left RAM image, both contacts seated, and no parity flags. Start the delay at verified case RAM release. Keep Faceclaw stopped and wait 60 seconds before starting the pairing helper, so even its first physical BLE connection occurs after the delay. Record host release and pairing markers. Align them with the Q25 HCI clock using a short USB ADB clock sample. Use the same power setup, link profile, 151 display writes and wake-relative lease schedule. Track the first HCI Connection Complete through the timeout. The pairing helper and replay client shared a single encrypted HCI link in the delayed and control captures.

| Q25 run | Case RAM release to first HCI connection | First HCI connection to timeout | Case RAM release to timeout |
| --- | ---: | ---: | ---: |
| First matched control | 0.752 s | 188.002 s | 188.754 s |
| Last matched control | 0.732 s | 188.093 s | 188.825 s |
| Delayed first connection | 60.745 s | 129.352 s | 190.097 s |

Boot release is a host-side proxy for firmware start. The earlier control release times use their boot-log modification times and the same sampled host-to-phone offset. The delayed run acknowledged the original 151 writes with 150 CFW ACKs and reconstructed all 15 reference crops. Its encrypted LE 2M link at 15 ms, latency 1 and a five-second supervision timeout dropped with reason `0x08` 101.047 seconds after wake, before the third scheduled renewal. No host disconnect command preceded it. Delaying the connection shifted the connection-relative timeout by about 59 seconds, while the release-relative time stayed within 1.4 seconds of both controls. Together with the earlier delayed-wake check, this favors an event anchored near RAM boot or early initialization. The timing leaves the responsible component and first missed radio exchange unresolved.

The transferred Trial 114 ELF compares the lease counter with 12,000 before the built-in display and transport shutdown. The tick handler advances that counter once per 100 Cordio ticks. The latest delayed-run temple trace recorded only 7,148 Cordio ticks, corresponding to about 71 lease ticks. It retained the phone handle with no controller disconnect event or recorded SPI ingress faults. The configured RAM cutoff is far beyond the retained trace. The next diagnostic should check for a host, radio or seated power transition around the boot-relative window while keeping the display workload and link policy fixed. Both temples returned to installed Rev 45 without flash writes, and the Q25 resumed Daily Mode with its prior snoop setting. [Delayed-connection receipt](evidence/m23-left-only-delayed-boot-dec03.json)

### Observe the left radio and seated power near the boot-relative timeout

Repeat the [unchanged Q25 workload](#compare-the-q25-and-linux-pc-on-the-unchanged-left-only-workload) with both temples seated, the exact Trial 114 left image, and no firmware changes. Set `ready_trace: true` and `live_log: 114` in the host trial manifest to decode the traces already compiled into that image. Start [the advertisement scanner](firmware/standalone/hardware/stereo/scan.py) on the PC before RAM release and keep the Q25 as the only central connected to the temple. Align the Q25 HCI timestamps to case RAM release with the USB ADB clock sample. Keep scanning for six seconds after the replay reports the disconnect, pull the Q25 snoop, then read the temple with [the case readback tool](firmware/standalone/hardware/stereo/hardware.py). Match the live H4 packet counts to the retained READY ring using [the radio trace procedure](#trace-the-ready-pin-and-iom6-through-seated-idle).

The replay matched all 151 writes, 150 CFW ACKs, 15 reference crops, and three lease renewals. The encrypted 15 ms, latency-one, LE 2M link timed out with `0x08` **193.017 seconds after RAM release** and 192.294 seconds after connection, with no preceding host disconnect request.

- The PC received 18 distinct live reports. All showed VBUS present (`0x21`) and zero charge errors. The last arrived 15.690 seconds before the timeout. The observer saw neither another distinct live report nor a fresh boot-identity advertisement after the timeout before it stopped. These are bounds from observed advertisements.
- RAM readback still had the original phone handle, transport-ready flag and VBUS present. The latched removal snapshot was at Cordio tick 15 during startup. The final power snapshot was at tick 7,256. The Apollo recorded zero controller disconnects and zero SPI ingress faults. The last completed H4 packet was an advertising-data command completion at tick 7,200.
- The last live report contained H4 packet count 520. The last retained completion, packet 525, followed packet 520 by 12.668 seconds on the temple crystal clock. Using PC receipt as an upper bound for packet 520 places that last completion at least about three seconds before the Q25 reported the timeout. All 13 retained H4 event entries were command completions.

The capture shows neither a new seated VBUS transition nor a controller reset signature at the timeout. A brief power transition, a controller reset the Apollo never sees, and the first failed radio exchange remain unverified. A direct capture of EM9305 RESET, READY and the radio supply across the boot-relative window would distinguish an electrical transition from loss of controller traffic with power intact. Readback released the left temple to installed Rev 45 with zero flash writes, the right stayed on Rev 45, both case contacts were verified, and Q25 Daily reopened with its original snoop setting. Only the temporary left bond was removed. [Radio and power receipt](evidence/m23-trial114-radio-power-window-dec03.json)

### Check controller responsiveness after the seated timeout

A scope capture would need probes on the left EM9305 supply, RESET and READY, with a shared trigger or timestamp around 175–205 seconds after case RAM release. The Linux bench inventory showed the case serial adapter and Q25 but no attached scope or logic analyzer. Use the RAM probe when the electrical capture is unavailable.

Start from the [unchanged seated Trial 114 procedure](#observe-the-left-radio-and-seated-power-near-the-boot-relative-timeout) and build at its pinned source with the diagnostic changes applied. Use the same pair index and verified recovery route for the left RAM image. The matching build uses the pinned zlib and Cordio inputs and these flags:

```bash
python3 firmware/standalone/hardware/stereo/build.py \
  --output "$trial" --zlib-source "$zlib" --cordio-archive "$cordio" \
  --pair-index 114 --audio-mtu-check --run-ticks 12000 --awake-touch \
  --no-forced-disconnect --panel-crystal-delays --touch-wait-rx --touch-wait-cmdact \
  --connected-wake-fallback --ambient-live --ambient-reference-curve \
  --ambient-indoor-curve --imu-probe --wear-report \
  --hci-read-trace --undock-trace --power-status --live-log --ready-trace \
  --controller-probe-after 205
```

Keep the original image as the control and preserve the same Q25 replay and BLE link settings. Keep both contacts seated and leave the right temple on Rev 45. Let the left run through at least 224 seconds after the case release even if the Q25 finishes earlier. Keep the PC advertisement observer and HCI capture running through that interval, then read back and release the RAM image. Verify the same 151 writes, 150 ACKs and 15 exact crops before interpreting the hold.

The probe records a one-second transport-loop heartbeat and READY flags on the local crystal clock. At 205 seconds from transport-loop entry it sends one HCI Read Local Version command if the temple still holds its phone handle. It records the write result and any matching Command Complete status. The report distinguishes a host loop that never reached the deadline, a failed SPI submission, a submission with no observed response, and a controller response. Correlate the Q25 timeout separately because case release, transport-loop entry, and the first missed over-the-air exchange are different events. The probe cannot measure the radio supply or RESET directly.

**Late probe result.** Disabling the probe reproduced the transferred Trial 114 image byte for byte. With the probe enabled, the same 151 writes, 150 ACKs, 15 crop hashes and three renewals passed on the matched link. The Q25 reported `0x08` 190.752 seconds after case RAM release with no host disconnect request. The last retained temple heartbeat was 186.042 seconds after transport-loop entry, and the last READY and H4 record was at 186.198 seconds. Readback started 224.340 seconds after case release. The 205-second query was never attempted, leaving post-timeout controller responsiveness unmeasured.

All 18 distinct live advertisements showed VBUS present (`0x21`). The last retained nPM1300 VBUS sample showed absent (`0x0c`) at Cordio tick 7,172 and H4 packet count 525. The final transport count was 526 and the last packet was a command completion at the same Cordio tick. The phone handle remained set with zero controller disconnect events and zero SPI ingress faults. The first latched removal was already present at boot, and the earlier unchanged control retained VBUS present at readback. The new absent sample makes the case-to-temple supply worth capturing alongside radio supply, RESET and READY. A true supply interruption and the reason the transport loop stopped recording remain unverified. If probes are still unavailable, retain timestamped before-and-after markers around the host loop's PMIC/watchdog and IOM6 operations and record every VBUS change against the same crystal clock.

**Healthy-link control.** Rebuild the left image with `--controller-probe-after 45`. Replay the same startup and display writes, send the first renewal, and intentionally close the Q25 session after the shortened hold. All 151 writes, 150 ACKs and 15 reference crops matched. The HCI query completed with status zero 0.824 ms after the attempt, and the temple later received the deliberate disconnect. A VBUS-absent sample also appeared at the end of this healthy control during teardown. Verify transitions over time before attributing the late failure to dock power. Both runs restored installed Rev 45 and the case routes with zero flash writes. The Q25 reopened in Daily Mode with its previous snoop setting and only the temporary left bonds were removed. [Probe and control receipt](evidence/m23-trial114-controller-probe-dec03.json)

### Locate where the seated transport loop stops recording

Repeat the [matched Trial 114 replay](#check-controller-responsiveness-after-the-seated-timeout) at the same pinned source and build inputs. Replace `--controller-probe-after 205` with `--loop-trace`. The trace uses the existing operations and arms its writes 150 seconds after transport-loop entry. It stores the last entry and return for the watchdog feed, VBUS read, telemetry update, ambient update, idle processing and IOM6 receive. It also records dispatch entry after a completed receive. Each marker uses the temple crystal clock. The VBUS ring stores the first valid sample after arming and subsequent changes in the status byte or event mask from the existing PMIC reads. It adds no PMIC or HCI requests.

Before comparing the traces, require the probe-disabled build to reproduce the original left image byte for byte. Leave both contacts seated, keep the right on installed Rev 45, and capture the Q25 replay and the PC observer as before. Run to at least 224 seconds after verified case RAM release. Require the 151 writes, 150 ACKs, 15 exact crops and the original link profile, then compare the final stage and VBUS observations across two measured runs. Treat the final entry as the last observed execution point. It proves a call failed to return only when the trace reached that entry, the return is absent, and the pattern repeats. A final return or unpaired dispatch marker may only establish the boundary of the last observed iteration. Validate boot report and transport errors before making a cause claim.

**Two matching physical RAM runs.** The trace-disabled build reproduced the original left image byte for byte. Both traced runs matched 151 writes, 150 ACKs, 15 crops, all three renewals and the encrypted LE 2M / 15 ms / latency 1 / five-second supervision profile. The Q25 reported `0x08` at 189.458 and 188.707 seconds after case RAM release. Neither link had a host disconnect request.

| Run | Last temple stage, from loop entry | Earlier VBUS-absent samples and recoveries | Last sampled VBUS |
| --- | --- | --- | --- |
| A | Idle entry at 184.893 s | 155.282–155.386 s and 170.651–170.755 s | Absent at 184.878 s |
| B | Idle entry at 184.175 s | 154.601–154.705 s and 169.863–169.967 s | Present at 184.088 s |

The last watchdog, PMIC read, telemetry and ambient calls returned in both runs. No idle exit followed the final entry marker. Both retained the phone handle with zero recorded Cortex fault exceptions, transport errors, controller disconnects or SPI ingress faults. Idle entry is recorded immediately before the READY condition, so the next software split is between that condition and the existing touch/peer, Cordio and lease/scene work inside it. The earlier VBUS-absent samples recovered at the following read in both runs. A final absent sample occurred only in run A, and software sampling leaves gaps in both cases. Direct measurement remains necessary to establish electrical timing.

Both left readbacks restored Rev 45 without flash writes. The right stayed on Rev 45, both contacts were verified, and the Q25 returned to Daily with its original snoop setting and only the temporary left bonds removed. [Paired stage-trace receipt](evidence/m23-trial114-loop-stage-dec03.json)

### Split the final seated idle iteration into individual calls

Repeat the [outer stage trace](#locate-where-the-seated-transport-loop-stops-recording) with the same historical Trial 114 source, inputs, seated case and Q25 replay. Keep `--loop-trace` and add `--idle-trace`. First verify that the build without `--idle-trace` reproduces the previous outer-stage image byte for byte and that the new left-only trace leaves the right image identical.

The detail trace begins with the existing 150-second arm point. It brackets the READY and buffered-H4 decision, READY bookkeeping, touch and peer UART, wake fallback, Cordio pairing and crypto, session checks, lease expiration, frame blanking and scene polling. It records the actual READY and H4 values used for the decision. The idle iteration numbers distinguish a fresh marker from a marker retained from the preceding iteration when both timestamps share a crystal tick. A final marker on READY entry would still leave the pin read and an interruption between markers unresolved. A completed call with no next marker identifies a boundary rather than an unreturned call.

Keep the hold to at least 224 seconds after RAM release, then read both marker reports from the same left image. Compare with Q25 HCI and the PMIC changes, and require the original 151 writes, 150 ACKs, 15 reference crops and three renewals before interpreting the timeout. The trace adds no bus commands. Restore installed Rev 45 and the original Q25 settings at teardown.

**Two matched physical RAM runs.** Both reproduced the workload, crops and profile, with all three renewals and no host disconnect. Q25 reported `0x08` at 188.738 and 188.749 seconds after RAM release. The final retained host markers were at 184.203583 and 184.190765 seconds after transport-loop entry, respectively.

- In A, the final READY decision completed with READY low and no buffered H4 data. The idle iteration counter confirmed a fresh entry marker for READY bookkeeping. No return from bookkeeping or entry into touch/peer work was captured in that iteration.
- In B, READY bookkeeping and every instrumented idle call returned, including scene polling. The outer loop recorded the next entry into the ambient poll and no matching return. The final VBUS sample was absent in B, about 4.6 ms before its last outer marker. It was present at the last retained sample in A. Both recorded two earlier sampled absences followed by recovery around the same times.

The timed stop reproduced with a different last software boundary. READY bookkeeping and ambient polling therefore remain observation points rather than a shared isolated failure. The earlier [paired seated failure without READY tracing](#trace-the-paired-seated-timeout-on-the-mac) is another reason to keep the existing diagnostic call separate from cause. Both runs retained the connection handle, with zero recorded fault exceptions, SPI ingress errors or controller disconnect events. Use direct VBUS, radio supply, RESET and READY capture if practical. A separate RAM check can compare the existing timer interrupt count at readback against the last transport marker to see whether the processor continues servicing interrupts after the loop stops.

Both runs restored Rev 45 without flash writes, verified both case contacts, and returned the Q25 to Daily with its prior snoop mode. Only the temporary left bonds were removed. [Detailed idle receipt](evidence/m23-trial114-idle-detail-dec03.json)

### Compare timer interrupt progress with the seated loop

Keep both temples seated. Use the exact left RAM image from the [idle-detail repeats](#split-the-final-seated-idle-iteration-into-individual-calls), including its unused experimental bond identity. The existing SysTick handler advances `cordio_tick`, `lease_tick` and `scene_clock_ms`. Export the 32-bit symbols from the matching ELF with `llvm-nm -S` into the host manifest's `left/symbols.json`. Read them with the same case RAM readback, without rebuilding or adding instructions to the temple image. Compare the retained `cordio_tick` with the last host PMIC sample, which the normal loop takes every four ticks, and with the last H4 packet tick. The scene and lease counters should be consistent with the retained interrupt total.

1. Run the short healthy control. Complete the full display replay, send the first post-wake renewal, intentionally close the Q25 session, and retain the temple until about 82 seconds after RAM release. Require ongoing timer and host PMIC samples after the clean HCI close.
2. Run the full immediate-connection replay. Hold through 224 seconds after release even if the Q25 times out earlier. Compare retained timer and PMIC progress after the failure.
3. Repeat the full replay with the first Q25 pairing connection delayed by 60 seconds. Keep the same wake-relative renewal schedule and note which renewals fit before the drop. Compare release-relative and connection-relative HCI times and repeat the timer readback. The matched delayed test separates connection age from time since RAM release.

Verify the same 151 writes, 150 ACKs, 15 reference crops and encrypted link settings. A meaningful surplus of interrupt ticks over the last loop sample would indicate ongoing timer service after the loop stopped. A gap within the PMIC polling cadence means no sustained timer service is visible after the host loop stops. That outcome does not distinguish halted execution, suppressed interrupts, or clock or power loss. Leave the right temple on Rev 45, release the left back to Rev 45 and restore Q25 Daily after every run.

**Three matched physical runs.** All used the exact idle-detail binary plus additional host readback symbols. Each matched 151 writes, 150 CFW ACKs, 15 crop hashes and the original link profile.

| Run | First connection since RAM release | Q25 end since RAM release | Timer count | Last host PMIC count | Last H4 count |
| --- | ---: | ---: | ---: | ---: | ---: |
| Healthy control | 0.730 s | 62.920 s, deliberate close | 3,461 | 3,459 | 2,443 |
| Immediate connection | 0.719 s | 189.773 s, timeout | 7,134 | 7,132 | 7,100 |
| Delayed connection | 61.055 s | 188.888 s, timeout | 7,101 | 7,098 | 7,100 |

The healthy control kept serving timer interrupts and PMIC samples through readback, 82.450 seconds after RAM release. Both timeout runs kept the phone handle and recorded no controller disconnect, Cortex fault exception or transport error. Even though readback started after 224 seconds, the retained timer counter was only two or three ticks ahead of the last host PMIC sample. That is within the four-tick polling cadence and shows no sustained SysTick progress beyond the loop. Moving the first connection by about 60.3 seconds moved the connection-relative timeout by about 61.2 seconds, while the release-relative time changed by less than one second. The immediate run delivered all three renewals and the delayed run delivered the two due before its timeout. Both final PMIC samples reported VBUS present. The result leaves the cause of the shared stop and the air packet sequence open.

Both temples returned to installed Rev 45 with no flash writes, both case contacts were verified, and the Q25 reopened in Daily with its previous snoop mode and only the temporary left bonds removed. [Timer readback receipt](evidence/m23-trial114-timer-readback-dec03.json)

**Pair the next air capture with the timer comparison.** The Linux PC can run Wireshark with a Nordic nRF52840 Dongle (PCA10059) and the supported nRF Sniffer firmware. The PC's built-in adapter, BlueZ monitoring and the Q25 snoop supplied local HCI or advertisement data in this comparison. Arm a dedicated sniffer before the first Q25 connection and verify that it follows both packet directions into LE 2M before interpreting the last five seconds. Keep the Q25 HCI capture and correlate release and readback as above. If possible, capture case VBUS, the temple radio supply, RESET and READY on the same run to order the RF and electrical observations. [Nordic supported sniffer devices](https://docs.nordicsemi.com/r/bundle/nrfutil/page/nrfutil-ble-sniffer/wireshark_sniffer_requirements.html/supported-development-kits-and-dongles?contentId=Sdc6Po_UqNgIFVorkK07QA)

### Compare the seated timeout with the same test undocked

Use the [seated timer comparison](#compare-timer-interrupt-progress-with-the-seated-loop) as the reference. Load the exact same left RAM binary and readback symbols through the case with both temples seated. Leave the right on installed Rev 45. After verified RAM release, have the wearer remove both temples and leave them out with the pads and phone controls untouched. Record confirmation time and verify the left PMIC reports VBUS absent during the hold. Keep the Q25, link profile, 151 startup and frame writes, wake acknowledgment and three hold renewals identical. If the encrypted HCI generation is still connected 240 seconds after the restored frame, renew the framebuffer lease and send a fresh full-width level-5 grayscale draw and PRESENT. Confirm the new PRESENT ACK on that same generation and independently reconstruct the sixteenth crop from HCI. The phone then closes the session deliberately. If the link drops earlier, record its reason and do not reconnect for the probe. Cue reseat before touching the case recovery route. Compare release-relative times and the retained loop and timer counts against the seated reference.

**Passed undocked at physical RAM scope.** First left telemetry with case VBUS absent arrived 35.404 seconds from RAM release. All 23 distinct reports after that showed VBUS absent, including a report after the fresh frame ACK. Startup matched 151 display writes, 150 ACKs, all 15 crops and three renewals on the same encrypted LE 2M, 15 ms, latency-one link with a five-second supervision timeout. The same link acknowledged the fresh gray crop 240.395 seconds after the restored frame and 269.084 seconds after RAM release. HCI reconstructed the new crop and retained RAM counted 16 presentations and 12,333 timer ticks. The earlier seated Q25 reference timed out 189.773 seconds after release; this run ended with a deliberate host close at 273.207 seconds. This establishes bounded undocked survival for the matched workload. The next seated comparison can keep the temples in their contacts while changing the case from USB power to its charged battery. Capture the resulting VBUS state so the comparison can distinguish an electrical change from case position.

Both temples were reseated and returned to installed Rev 45 with no flash writes. The Q25 returned to Daily and its prior snoop setting. Only the temporary left bond was removed. [Undocked receipt](evidence/m23-trial114-undocked-dec03.json)

### Compare USB-powered and battery-powered seating

Load the same left Trial 114 RAM image and replay the [matched Q25 workload](#compare-the-seated-timeout-with-the-same-test-undocked) with both temples seated and the right on Rev 45. Once the initial restored frame is acknowledged, disconnect only the case USB cable. Leave both temples and the case lid in place. Keep the Q25 connected to the bench, with the same encryption and link parameters. Record the USB adapter removal and return from Linux USB enumeration and the left PMIC VBUS reports across the change. This distinguishes upstream USB removal from loss of supply at the temple.

Hold the original connection through the approximately 189-second failure window and, if it survives, through 240 seconds after the restored-frame acknowledgment. Then send the same fresh grayscale draw and PRESENT as the undocked control. Record any disconnect on the original generation. Reconnect the case cable only after the measured window. Verify both contacts before reading RAM and returning the glasses to Rev 45. Restore Q25 Daily and its previous logging state.

**The seated timeout reproduced on case battery.** Linux saw the case USB adapter disappear 39.051 seconds after RAM release and return after the timeout, at 247.216 seconds. During the unplugged interval, every distinct live PMIC report showed VBUS present. The same encrypted link matched all 151 writes, 150 ACKs, 15 reference crops and three renewals, then timed out with `0x08` at 191.118 seconds after RAM release. There was no host disconnect request. The powered USB reference timed out at 189.773 seconds. The undocked comparison passed beyond 269 seconds with a fresh frame.

The retained PMIC ring caught brief VBUS-absent samples at 156.984 and 172.249 seconds from transport-loop entry, with recovery at the following recorded samples. The final VBUS-absent sample was at 186.578 seconds, at the last host trace marker on entry to live telemetry. The timer and last host PMIC poll both retained 7,187 ticks. The temple held its phone handle with zero controller disconnect events or transport errors. The two earlier recoveries and the mixed final VBUS samples from prior seated runs leave the exact electrical cause unverified. This run shows that upstream USB power is unnecessary for the seated timeout. Separating case-to-temple power from the seated setup is the narrower open comparison.

Both case contacts were verified, Rev 45 and Q25 Daily were restored, and no flash writes occurred. [Case-battery receipt](evidence/m23-trial114-seated-case-battery-dec03.json)

### Audit the case no-reply reset against the seated timeout

The pinned WebFlasher copy's packaged B200 `firmware_box.bin` matches the checksum found in the official 2.3.2.14 OTA and contains version 1.2.57. Remove its 32-byte wrapper locally, verify the raw checksum against the [component receipt](evidence/faceclaw-44-recovery-components.json), and inspect the Thumb image at `0x08000000`. The bench version matches the payload's embedded version. This review did not dump installed case flash.

| Candidate | Static result |
| --- | --- |
| Per-temple no-reply tracking | The case task increments separate left and right counters in the qualifying state. It has a nominal 1,000-unit task delay and emits waiting messages on 15-count multiples. The message text expresses the wait in seconds. |
| Automatic reset | On 180-count multiples, guarded per-side branches call the same reset dispatcher used to drive the selected pogo route. That dispatcher configures the side's route, runs the shared GPIO reset waveform, and restores routing. It can take a no-reset branch or decline a busy route. |
| Other thresholds | The 210-count no-reply branch drives the error indication. Separate roughly 300-second fake-standby branches check temple battery. The 15-count waiting paths only log; they do not by themselves explain the observed VBUS dips. |

This supplies a case-side mechanism close to the timed failure, with no need for an upstream USB host or Q25 action. The seated USB and case-battery runs timed out at 189.773 and 191.118 seconds after temple RAM release, and the undocked control acknowledged a frame at 269.084 seconds. The 180 count starts in the case's no-reply path, while those wall times start at temple RAM release. The Q25 timeout also follows the last working radio exchanges. The live reset decision remains unverified.

The smallest follow-up is the same seated Trial 114 RAM replay with passive capture of the normal case USB serial console from after route restoration through the timeout. Send no console commands during the hold. Look for the left no-reply reset indication before the Q25 drops. If the case suppresses that log in its current mode, silence leaves the cause open. To test causality without modifying case firmware, first characterize the normal Rev 45 pogo status exchange, then compare the unchanged RAM baseline with a RAM build that services only the required status request. Require a fresh frame on the original link after the full hold and preserve the same case power conditions. [Case firmware audit receipt](evidence/m23-case-no-reply-trigger-dec03.json)

### Listen for the case reset during the seated replay

Repeat the [seated Trial 114 timer comparison](#compare-timer-interrupt-progress-with-the-seated-loop) with the same left RAM image and Q25 workload. After verified case route restoration and temple RAM release, open the normal case serial console read-only at 1,000,000 baud and 8N1. Timestamp received bytes on the host and align to Q25 HCI with the USB clock sample. Send no serial bytes or modem-control commands during the hold. Close the console listener before starting the case recovery readback. Keep the bytes local. Run a matched control with the tty closed after RAM release because opening a USB serial descriptor can change the test setup even with no deliberate writes.

Look for left status failures, the no-reply count and the guarded reset indication. Require the 151 writes, 150 ACKs and 15 reference crops in both runs. Treat a reset line before a matching Q25 timeout as positive case evidence. A console that stops reporting after startup leaves the live reset branch unverified. In the case binary, the normal status poll of each temple clears the failed-request and elapsed no-reply counters on a recognized type-`0x13` response. This is a separate wired exchange from the Q25 app's battery display. Observe an actual Rev 45 exchange before inferring the minimum payload.

**The monitored timeout did not reproduce.** With the tty opened read-only 0.023 seconds after RAM release, the case logged a left status failure with count one. It emitted no further console bytes through the 240-second hold. The Q25 completed that hold at 268.746 seconds after RAM release and requested a normal close. The temple recorded the controller disconnect and continued servicing the timer through readback. The closed-tty control timed out with `0x08` at 193.086 seconds after RAM release with no host disconnect request. It retained the phone handle and ended just two timer ticks after the last host PMIC poll. Both runs matched the 151 writes, 150 ACKs, 15 crops and three renewals. A single matched comparison cannot establish how opening the tty affected the case, and no reset line was captured on a reproducing run.

**The wired reply does include battery and charging data.** The case's recognized type-`0x13` status handler has a battery variant associated with charging state, charge completion, voltage, battery percentage and current. A recognized status reply clears the side's failed-status count and no-reply timer. This supports an explicit pogo status test, without requiring the phone UI or case battery display work to resume. Characterize the accepted Rev 45 request and reply, then compare a RAM build providing the verified minimum status exchange with an otherwise identical closed-console baseline. Require the original link to deliver a fresh frame after the hold. Both runs released Rev 45 with no flash writes, verified both case contacts, and restored Q25 Daily and snoop settings. [Console comparison receipt](evidence/m23-trial114-case-console-dec03.json)

### Trace the Rev 45 case battery relay

Use the pinned application-only Rev 45 image and the B200 1.2.57 case image from the [reset audit](#audit-the-case-no-reply-reset-against-the-seated-timeout). Compare the pogo UART2 receive and product-test status handler with OpenCFW revision `b83261fc80b8cf805959b57137645cb6e8484913`, principally `box_uart_mgr.c` and `pt_procsr_device.c`. The matching Rev 45 battery handler begins at `0x58e664`. It reads the case percentage and charging bit from the poll and reads lid state when provided. It returns the temple's battery-status variant of type `0x13`, with battery percentage, voltage and signed current information. The case parser's recognized status reply clears the per-side no-reply counters.

In Rev 45, the case-state notification at `0x4bffec` calls the encoder at `0x52c590`. The encoder forwards case percentage, charging, lid and in-case state via the temple's connected BLE session on service `0x81`. Faceclaw's `BleProtocol.kt` at revision `4b8d0a1c75f260138e08290966057dd93cb227df` documents prior physical observation of those notifications from the right temple on stock G2 2.3.0.24 / Faceclaw 38. Those observations include responses to a phone case-info query while docked. The Rev 45 code establishes the relay path. The sending side and delivery were not measured in this Rev 45 bench pass.

The read-only USB console at 1 Mbaud emitted a fragment of a B200 summary in a 40-second steady window and zero bytes during the owner-reported lid close and reopen. No raw pogo frames or paired request and reply were captured. The Q25's existing log buffer yielded no matching decoded case notification in the check. Rev 45 stayed installed and there were no flash writes. [Bench and source receipt](evidence/m23-rev45-case-relay-dec03.json)

Use the [left case UART probe](#qualify-the-left-case-uart-in-ram) to observe the incoming case poll. Qualify a left-only RAM responder with measured temple battery telemetry. Compare against the unchanged seated Trial 114 control with the case console closed after RAM release. Require all 151 writes, 150 ACKs, 15 matching crops and three renewals in both runs. Require completed replies and a fresh frame on the original encrypted link after the 240-second post-wake hold in the responder run.

### Qualify the left case UART in RAM

The Rev 45 initialized channel table identifies UART2 at 1 Mbaud with GPIO42 TX and GPIO44 RX, both mux function 4. With both temples seated in the USB-powered B200 1.2.57 case, build `case-uart` with [the power-probe builder](firmware/standalone/hardware/power/build.sh) and run [the power-probe runner](firmware/standalone/hardware/power/run.py) for `left --probe case-uart` with the built image SHA-256 and the pinned `--rev45-image`. The probe verifies the selected temple's installed application and recovery bootloader, captures eight seconds of UART2 RX, and releases normal boot. GPIO42 is untouched and UART2 transmission is disabled during the capture. The case USB console stays closed between RAM release and readback.

The receive-only probe recorded eight seven-byte status polls with valid checksums. Each captured poll was preceded by a UART BREAK/framing marker. Retries after startup were about 133–137 ms apart. The poll carried the case percentage, charging bit and lid state. The capture came from the physical case talking to a left-only openFCLW RAM probe. The right temple stayed on installed Rev 45.

Use `case-uart-reply` in the same builder and runner to test the bounded reply. Keep the same seating and case conditions. The first reply experiment withheld transmission because the charger did not report completion. The measured-current revision samples nPM1300 IBAT and uses measured voltage, sensed charge completion, and the existing voltage-based battery percentage estimate. It responds only to a checksum-valid status request and waits about 2 ms before enabling TX. The final short run completed eight replies and logged zero transmit errors. The captured replies echoed on UART2 RX, and the first three case polls were about 1.08–1.09 s apart. The slower cadence is consistent with the case accepting the reply. The case counters were not directly read in the short run. [nPM1300 current measurement reference](https://docs.nordicsemi.com/r/bundle/ps_npm1300/page/chapters/core_components/saadc/doc/frontpage.html-unique_675309528?contentId=CvFKk2qLsGKSfLaJdPLU5Q)

### Compare seated Trial 114 with and without the case reply

Build the [Trial 114 timer comparison](#compare-timer-interrupt-progress-with-the-seated-loop) with and without `--case-uart-reply`. Keep the flag scoped to the left RAM binary. Verify byte identity with the previous left timer image when disabled and verify the right image stays identical across both builds. Use the same exact paced Q25 workload and post-hold fresh-frame probe as the undocked control, with both temples seated for the entire run. Close the case console after RAM release and keep the right on installed Rev 45. Use the original encrypted link to judge the post-hold frame. At readback, collect reply and transmit error counters, then restore the Q25's original snoop setting, reopen Daily, and remove only the temporary left bond.

The responder run matched all 151 original writes, 150 original ACKs, 15 reference crops and three lease renewals on encrypted LE 2M with 15 ms interval, latency 1 and five-second supervision. It acknowledged the exact fresh grayscale crop on the same link at 240.397 seconds after wake and about 269.6 seconds after RAM release. The temple recorded 11 UART replies, zero UART transmit errors, zero Cortex fault exceptions and zero transport errors. The most recent battery refresh was unavailable at readback. A host-side symbol type error occurred after the UART report had already been read. The UART and boot/transport counters were recovered by decoding the saved checksum-validated read transactions. The case route restored and the left returned to installed Rev 45 without flash writes.

The fresh no-reply control matched the same 151 writes, 150 ACKs, 15 crops, link settings and all three renewals. It timed out with `0x08` at 190.019 seconds after RAM release with zero host disconnect requests and no post-hold frame. The left returned to Rev 45. Both contacts and regular Faceclaw foreground were verified after control cleanup. The seated disconnect was prevented in this matched comparison with the responder enabled. The physical reset waveform, bilateral behavior and the phone battery relay remain unverified. [Matched replay receipt](evidence/m23-trial114-case-uart-reply-dec03.json)

**Follow-up after parity.** Record battery refresh eligibility and last valid sample age separately. Compare the valid sample rate and reply coverage for seated idle, active charge and charge complete before promoting the bench responder.

### Enable the addressed case replies in standalone application images

Build the standard persistent-bond pair with `--application-image --persistent-bonds --pair-index 130` and the pinned Cordio and zlib inputs. The default includes the case responder on both sides. The separate `--case-uart off` build preserves the application without the responder. RAM trials still default to off so historical replays reproduce their original images. Use `--case-uart both` for a connected crystal-clock RAM test or `--case-uart-reply` for the historical left-only build.

The case sets a side field in its status request. The left requests carry side 0 and the right requests carry side 1. Each responder validates its own side and the request checksum before sending a reply. Starting a docked battery sample requires VBUS. If battery telemetry is temporarily unavailable, the receiver continues listening and retries the sample while withholding the reply. The right probe initially captured 64 RX words and transmitted zero replies with the left-only address check. The addressed right RAM probe built with `case-uart-reply right` sent seven replies with zero UART transmit errors. The retained prefix contained three valid right polls, with intervals of approximately 1.08 seconds, and two complete checksum-valid reply echoes. The probe restored normal Rev 45 without flash writes.

Both application images built with the responder enabled. Both application opt-out images matched the pre-integration images byte for byte, and the historical disabled left Trial 114 RAM control retained its original hash.

For bilateral RAM acceptance, use the connected build with `--case-uart both` and an isolated regular Faceclaw Lab profile. Leave both temples seated in the USB-powered case, verify both initial frame acknowledgments and keep the case console closed during the 240-second hold. Use the phone mirror to request a fresh frame afterward. Match pre- and post-hold PRESENT acknowledgments to the same encrypted HCI link generation on each side. Verify nonzero case UART replies and zero UART transmit errors on both temple readbacks. Release both temples to Rev 45 and restore the Q25 settings and temporary bonds.

**Passed at bilateral RAM scope.** Both original encrypted links delivered fresh PRESENT acknowledgments after 240.0 seconds of seated idle. The interval between the matched initial and final acknowledgments was 240.683 seconds left and 241.041 seconds right. The case UART counters recorded 15 replies left and nine right, with zero transmit errors on both. A subsequent sleep/resume captured the shutdown ACK and right resumed PRESENT before capture ended, so this run certifies the post-hold bilateral frame only. Both temples returned to installed Rev 45. Temporary bonds were removed, and the Q25's original profiles and HCI setting were restored. Persistent application boot and the case-battery relay to Faceclaw remain open. [Bilateral and build receipt](evidence/m23-case-uart-default-dec03.json)

### Qualify the installed bilateral case responder

Build application pair 130 from `f7df1f1` with `--application-image --persistent-bonds --pair-index 130`. Verify the pinned B200 case version, both contacts, the selected temple, installed Rev 45 application hash, recovery bootloader hash and clear OTA word before each application write. Verify the exact recovery image is available locally. Use [the installation tool](firmware/standalone/hardware/stereo/install.py) with the explicitly authorized application target. Install right then left. Read back each application region and run `verify-boot` for each side. The write scope is the 65,536-byte application prefix per temple, including its 128-byte persistent bond journal.

Isolate the regular Faceclaw Lab profile and preserve the Daily profile and bonds. Pair only the development addresses and verify encryption before the pairing helper disconnects. For the seated run, close the case console and keep both contacts seated. Require the initial bilateral Home PRESENT and start the 210-second idle from that frame. Open the app grid from the phone mirror and follow the [seated swipe and wake procedure](#exercise-the-openfclw-seated-control-without-a-wearer). Count each swipe only after both scene checksums change and the appropriate frame is acknowledged. Match shutdown on HCI, then wait for both lenses to acknowledge the same Home checksums recorded immediately before sleep. Correlate every phase with the same encrypted HCI link generation for each eye. Read back nonzero case replies and zero transmit errors once the workload is over. Restore the original Q25 profiles and HCI setting.

The left and right installed applications passed exact flash readback, normal boot and Blackwall handoff. Each development bond committed once. Readback before releasing each post-pair reboot showed 41 left and 17 right case replies, zero transmit errors, and the case route restored. A separate Linux scan observed both applications advertising after reboot.

Regular Faceclaw initially dialed the saved Daily addresses although the test had written the Lab profile selector. A direct Q25 probe reached ATT MTU 64 on each development peer in every typed/untyped and PHY-mask comparison, with the existing bonds retained. On the corrected attempt, restart Bluetooth for snoop, force-stop Faceclaw, and reapply the isolated Lab settings before launch. Check the `communicator start` line against both development peers before starting the hold. That launch acknowledged Home on both installed temples. The first workload exposed a duplicate app-grid frame before the first changed view. The next passed the hold and 12 alternating updates, then ended capture after the blank wake-transition frame and before the scheduled Home acknowledgments. Both were host capture issues. [Installed-build receipt](evidence/m23-installed-case-responder-dec03.json)

**Passed in separate seated runs.** The installed pair held 210.0 seconds without a presentation and then acknowledged 12 alternating updates on both original encrypted links. The post-hold grid acknowledgments were 213.848 seconds left and 213.756 seconds right after the initial PRESENTs. The case readback recorded 23 replies left, 21 right and zero transmit or transport errors. A focused sleep/wake run after that verified shutdown on HCI and the exact original Home checksums on the same two encrypted links without re-pairing. The combined sequence did not capture exact Home restoration after the long hold. During its retry, the phone mirror selected a different launcher view. An additional case-console read timed out partway through the UART-register response. Both temples were subsequently reachable from the Q25 and remain on installed openFCLW. The Q25's previous profiles and snoop setting were restored. No wearer took part.

**Combined run passed.** The installed pair held 210.004 seconds without a presentation, acknowledged 12 alternating stereo updates, acknowledged shutdown, then presented the original Home checksums again. HCI matched 16 PRESENT acknowledgments per lens on the same two encrypted links throughout. The first-to-recovered Home acknowledgment spans were 251.454 seconds left and 251.798 right. Exact Home was acknowledged 1,258 ms left and 1,137 ms right after the shutdown ACK, including the interval before the scripted wake input. The median inter-eye ACK gap for the 12 swipes was 167 ms. This measures phone-side acknowledgments. A wearer did not inspect optical timing. The swipe runner retried gestures that left the previous view unchanged. The Q25's original profiles and snoop setting were restored and both openFCLW applications remained installed.

**Installed resource limits.** Pair 130's exact ELF payloads occupy 51,432 bytes left and 54,396 bytes right of the 65,408-byte application payload budget. The 65,536-byte prefix includes the 128-byte bond journal. Static SRAM sections total 558,080 bytes left and 558,948 right. In the 11 KiB control RAM window, the BSS-to-stack-pointer gaps are 4,252 bytes left and 3,388 right. Those leave 1,180 and 316 bytes above the linker's 3,072-byte minimum stack reserve. The gaps are linker headroom. The active stack, BLE and display peaks still require runtime measurements.

### Verify the Daily brightness journal on the Q25

On Faceclaw 0.9.1 build 9018, check that `faceclaw_lab_profile.xml` has `active=false`. Keep Rev 45 installed and both glasses links available. With the glasses out of the case, enable the existing journal using the app-private `files/brightness-journal.enabled` marker and reopen Faceclaw. Use wireless ADB to copy the app's external `brightness-lux.csv` as the ADB shell account. Compare it with the pre-start snapshot and export the header plus the appended rows. Remove the marker to stop. Verify the CSV stays the same across two reads after removal and the profile selector stays unchanged.

The successful window lasted 18.418 seconds and exported five new rows. Earlier checks without reopening did not produce a reliable continuous sample stream. The export includes phone and temple timestamps, approximate lux, raw ALS, Faceclaw target and requested brightness, the temple brightness setting, display visibility and the auto-mode flag. The journal works while Daily is active. It covers brightness and lux telemetry. Link transitions, frame timing, wake, battery and charging still need a combined Daily export for the day-long comparison.

**December 3 Q25 full Daily journal checkpoint.** Export the active app-private `files/g2-daily-journal` via `adb exec-out run-as com.faceclaw.app tar -C files -cf - g2-daily-journal`. Copy the separate rolling brightness CSV before changing the phone profile. The 89.6-minute Daily sample recorded 1,732 distinct frame ACKs with 54 ms median and 84 ms p95 app transmit time, six acknowledged shutdowns with exit events, 21 wake event records, and 1,603 brightness samples. The headset reported 100% initially, reached 93%, and reported 99% after charging began. The export had a single startup snapshot with both links connected and ready. Per-link transition records and per-eye frame timing are still needed to establish continuity and stereo timing. Keep the original logs local. [Sanitized Daily receipt](evidence/m23-q25-daily-telemetry-dec03.json)

**Daily journal instrumentation.** Faceclaw private commit f75d9280 adds per-temple GATT transitions, including app-initiated closes, and validated per-lens ACK timing for the final image message on Faceclaw-patched firmware. The existing aggregate frame row remains available. All 516 Android Kotlin host tests and the Android Kotlin app compilation passed. A later build verified both record types live.

**Live Daily timing verified.** Install the signed Android build from private Faceclaw commit f7ce1701 in place after checking package, signing certificate, bundle assets and app preferences. For the seated openFCLW development pair, back up the Daily profile, scope its addresses to those two peers and use the private opt-in described in that repo. Capture from the app-private Daily journal across one Q25 Bluetooth off/on cycle. Require both temple connections, disconnects and new link IDs, plus left and right PRESENT timing on both link generations. The export had 21 Daily rows, including six link transitions and four lens timing rows across two presentations. The Q25 retained the new APK. The original profiles and logging preferences were restored, the bench opt-in removed and both temples left on openFCLW. [Sanitized live export receipt](evidence/m23-q25-daily-live-link-timing.json)

### Hold the standard mono stream for one minute on the Mac

Use the same signed build 9018 benchmark APK and fixed grayscale fixture on both runs. Keep installed Rev 45 in Daily for the reference. For openFCLW, use the [pair 067 live LC3 and stack flags](#match-the-rev-45-hold-and-measure-openfclw-ram-use-during-mono-streaming) with a fresh RAM identity and the Q25 in Lab. Keep both temples undocked with both Faceclaw links connected and use room noise for the acoustic input. Start Q25 HCI snoop before connection so link identities and parameters can be replayed.

The stock Faceclaw Voice Input dialog was a useful short control. It ended the stream after 5.767 seconds with 116 consecutive groups, and its loopback fixture received valid 16 kHz mono PCM. Use `HoldMono.java` for the long comparison. Build it against Android API 35 with JDK 17 and D8. Run it as the Q25 ADB shell through `app_process` with only the already bonded and connected right address from the current manifest. The helper attaches a second GATT client to the existing Faceclaw link. It sends the standard mixed-mic enable, waits for the acknowledgment, holds for 60 seconds and sends disable before closing its client. Stock takes the command on the right and sends its mixed stream on the left. The RAM build uses the right for both.

Decode Q25 H4 with `q25-ack-snoop.py --audio-timing --audio-handle 0x0864` on Rev 45 and `--audio-timing` on openFCLW. Count complete 205-byte notifications between the matched enable and disable commands. Treat the last notification byte as a wrapping counter. Decode the five 40-byte frames per notification into 16 kHz mono PCM in memory with the pinned liblc3 and retain only counts and errors in the receipt.

Both builds held both encrypted LE 2M links through the measured window. The GATT helper did not request a PHY or interval change. Rev 45 had 8.75 ms intervals, peripheral latency zero and 6 seconds of supervision timeout at enable. Mac RAM pair 107 used 15 ms intervals, peripheral latency one and 5 seconds of supervision timeout. These runs compare the two ordinary negotiated configurations. They do not isolate connection interval or peripheral latency.

| Measurement | Installed Rev 45 | Mac RAM pair 107 |
| --- | ---: | ---: |
| Enable-to-disable request | 60.024 s | 60.089 s |
| First-to-last received group before disable | 59.582 s | 58.173 s |
| Complete groups received | 1,189 left | 476 right |
| Missing counters between first and last | 0 | 674 |
| Median / maximum arrival gap | 52 / 64 ms | 120 / 166 ms |
| Receive groups in the two seconds after disable | 1 | 4 |
| LC3 frame decode errors in received groups | 0 | 0 |

The helper matched enable and disable responses on Rev 45. On RAM it matched enable, sent disable and timed out waiting for a response. The Q25 HCI trace also did not record the RAM disable response. Its last four groups arrived within 457 ms after the stop request, and a fresh marker produced exact grayscale crops and app frame acknowledgments on both temples on the same links. The short Voice Input control and long GATT hold measure different app paths. The 674 counter gaps were already visible at HCI ingress.

The right RAM readback recorded 1,160 encoded groups and 1,160 successful submissions to the temple controller, with no short blocks or codec errors. The codec acknowledged close. The Q25 saw 480 groups including the tail after disable. The loss occurred between temple submission and Q25 HCI ingress. The trace leaves controller scheduling and over-the-air delivery unresolved. Both case readbacks released installed Rev 45 with zero flash writes. The case reported both contacts seated and no OTA session. After restoring the original app, five profile files and snoop setting, Faceclaw authenticated both saved Rev 45 temples in Daily. The brightness journal was off after the test. [Daily export and matched mono receipt](evidence/m23-daily-journal-mono-mac-107.json)

### Measure the Rev 45 codec stack in Renode

Run `firmware/standalone/rev45-mic-emulator.py --renode RENODE --rev45 REV45_APPLICATION_BIN --output RECEIPT.json` with the same pinned application used for the [earlier codec fixture](#verify-the-rev-45-pcm-path-in-renode). The fixture paints 8 KiB of emulated scratch stack before calling the codec dispatcher and snapshots the canary at the notification hook. The raw callback case includes the callback registration call. Leave the existing PCM and packet checks enabled.

Renode 1.17.0 on the Mac measured a 4,860-byte touched span for each of the four mono encoder inputs and 80 bytes for callback registration and dispatch through the raw callback hook. All four LC3 payload hashes matched the prior emulator receipt. These bounds cover the emulated calls through their hooks. Physical RTOS, concurrent BLE, display workload and aggregate peak RAM remain outside the fixture. [Rev 45 emulator stack receipt](evidence/m23-rev45-codec-stack-renode.json)

### Replay openCFW DMA handoff, case battery, and nominal brightness offline

Use openCFW tag `v2.2.6.10` at `6ef58ebfabe35e8bcdb8009bdf503324093dc353` as the behavioral reference. Its DMA rearm, cache handoff, and PCM consumer fixtures separate completion, cache visibility, and consumption. The deferred consumer looks up the selected bank when it runs. The standalone GX8002 path instead encodes synchronously from the completed bank before cleaning and resubmitting it. The host fixture exercises our production capture loop with modeled MMIO and a checked LC3 input callback. It does not execute the upstream or Rev 45 application. [Tagged DMA fixture](https://github.com/kalanihelekunihi/evenRealities-openCFW/tree/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/apollo-common/audio-dma-rearm) · [Tagged PCM consumer fixture](https://github.com/kalanihelekunihi/evenRealities-openCFW/tree/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/apollo-common/audio-pcm-consumer)

From the firmware repo root, use the pinned liblc3 checkout at `96a3af0beb5487aca3b98a4b992a539a1f6d80d1`, an existing ARM newlib sysroot, cached zlib and Cordio inputs from the [physical bench guide](firmware/standalone/hardware/README.md), and a fresh output directory.

```bash
out=$(mktemp -d "$PWD/build/opencfw-fixtures.XXXXXX")
test_dir=firmware/standalone/tests
cflags=(-std=c11 -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all)

cc "${cflags[@]}" -I firmware/standalone -I "$lc3/include" "$test_dir/gx8002-dma.c" -o "$out/dma"
"$out/dma"
cc "${cflags[@]}" -Wno-unused-const-variable -ffunction-sections -fdata-sections -Wl,--gc-sections \
  "$test_dir/case-battery.c" firmware/standalone/session-controls.c -o "$out/case-battery"
"$out/case-battery"
cc "${cflags[@]}" "$test_dir/ambient-reference.c" -o "$out/ambient-reference"
"$out/ambient-reference"

python3 firmware/standalone/hardware/stereo/build.py --output "$out/integrated-ram" \
  --zlib-source "$zlib" --cordio-archive "$cordio" --pair-index 130 \
  --case-uart both --case-battery-telemetry --opencfw-brightness \
  --awake-touch --panel-crystal-delays --no-forced-disconnect --touch-wait-rx --touch-wait-cmdact \
  --audio-live "$lc3" --audio-newlib "$newlib" --audio-mtu-check
```

- **DMA overlap passed at host scope.** Completion B arrived during the first LC3 encode of bank A. All 800 words of A stayed intact through the completion, no bank was resubmitted until A had been consumed, and the two groups reached the modeled encoder in order with all 1,600 mixed PCM samples exact. In a separate adverse model, both completions occurred before the poll and shared one pending bit. The poll serviced one block and left the other unread. This establishes the modeled coalescing exposure. Real Apollo510 completion signaling, cache coherence, the frequency of delayed polls, and attribution of any physical audio gaps remain open.
- **Case query passed at host scope.** The opt-in right-temple relay takes SoC and charging from a checksum-valid addressed poll. A three-second age limit and the existing PMIC dock check gate the sample. The existing CRC-protected service `0x81` reply returned all fields at 64-byte ATT, dock-only at 23-byte ATT or after expiry, and an empty group while undocked. The fixture checked five exact replies, including explicit 0% and noncharging. The other temple keeps its existing case responder. Lid state and unsolicited pushes remain outside this candidate. See the [wired and BLE reference](#trace-the-rev-45-case-battery-relay).
- **Brightness passed at host scope.** The opt-in build uses openCFW's nominal 35% minimum and compares at the same scaled thresholds. All 20,002 fixture inputs agreed. The existing synchronized panel path maps the target to the qualified 2,400–4,800 luminance range with the 7,100 ceiling and separate current-code cap of 36. The upstream learned scale, filter timing, and physical luminance parity remain open. [Tagged brightness curve](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/apollo-main/drivers/peripherals/als-driver/als_brightness_curve.c)

Both opt-in RAM images linked. A matched RAM build with the new options absent produced identical bilateral binaries from the baseline `3fe640c` and this source. No devices, installed images, Daily app, or Daily logs were accessed. [Offline fixture and build receipt](evidence/m23-opencfw-offline-fixtures-dec04.json)

For the later Lab Mode run, capture hardware completions while deliberately delaying one capture poll, then correlate completed bank order, PCM counters, and Q25 arrivals. To qualify the case relay, compare a fresh right `0x81` reply while seated with the empty reply after removal, and verify that a 100% temple battery can coexist with a different case level. To qualify the brightness profile, send the same grayscale frame on both lenses, transition through the nominal light steps, and observe both lenses through shade, light, and shade after settling. Require continuous rendering and synchronized luminance updates.

### Check live DMA, case battery and brightness on the Mac

December 4, 2026. Use the integrated RAM build above at `9d8c636`. On the Mac, add `--seed-ram-bonds --run-ticks 12000 --daily-als-telemetry` for the existing openFCLW development identity. The optional `--audio-tx-trace` variant exceeded the right linker stack reserve. The tested build omitted that trace. Verify the installed hybrid application hashes with the 128-byte journal normalized, check the pinned recovery bootloader and clear OTA word, and verify each full ITCM image CRC before selecting its one-time boot. The scratch runner included `--installed-development-baseline` in the verified-audio argument check and used the readback-confirmed hybrid images. It seeded the trial bonds in RAM. A USB reconnect and reseat cleared the case bridge's early short responses. A temporary Mac RAM disk retained the full audit after the system volume returned `ENOSPC`.

- **Case relay works intermittently while seated.** The authenticated wireless Q25 query on service `0x81` at ATT MTU 220 returned a checksum-valid 100% case level with charging and in-case set. Two subsequent seated queries returned only in-case. After removal the response contained an empty case group. The initial and final readbacks verified that the UART responder was active. The final counts were 109 left and 38 right replies with zero transmit errors. Both temple battery estimates were 99% at final readback. The three-second sample-age gate remains a candidate for the intermittent dock-only response. The bench did not timestamp the last case poll against each query or verify the regular app's case indicator.
- **Physical DMA ran continuously.** With ambient sound and the Q25 undocked, the right temple processed 1,903 DMA blocks, submitted 1,903 LC3 groups and recorded zero short blocks. Consecutive completions were 49.74–50.75 ms apart over 95.55 seconds. Codec open and close both acknowledged. The bounded Android fixture received counters 0–4 at 119.301 ms median spacing, then failed its 20-group check. The fixture failure ended its observation window while the codec kept running. These counts separate the observed temple production from the short Android observation. Deliberately delaying a DMA poll and measuring bank order or coalescing on hardware remain open.
- **Both panels applied the same brightness levels.** The initial Faceclaw screen was blank. The direct fixture then sent the first grayscale scene from the Trial 114 replay to both temples using the correct per-eye headers. Both PRESENTs were acknowledged. The wearer saw the left image first, then the right, then saw the launcher after both test images disappeared. During the launcher shade/light/shade check, both lenses stayed visible with no obvious brightness difference across the steps. The right sensor logged 329 samples over 0.00–4.40 lux. Both temples retained the same eight brightness commits with no ambient faults, alternating between 35% and 50% with register readbacks of 2,400 and 2,954. The register changes verify actuation. Visible brightness matching still needs a controlled light range.

Both final readbacks verified the installed hybrid baseline, released normal boot and restored the case routes. No flash writes, profile changes, or new bonds were required. Faceclaw was foreground on the Q25 after cleanup. [Mac bench receipt](evidence/m23-mac-opencfw-ram-dec04.json)

### Trace Faceclaw from charging exit to the first stereo frame

December 4, 2026. Reuse the exact Mac RAM pair from the [DMA, case and brightness check](#check-live-dma-case-battery-and-brightness-on-the-mac), with installed hybrid identity checks on both temples and the existing saved bonds. The RAM pair uses the opt-in OpenCFW curve and panel luminance control. The installed hybrid Daily build uses its tuned curve. This trial measures frame delivery. It does not requalify the installed brightness curve.

Keep Faceclaw in Daily on the wireless Q25. Capture app logcat, the Daily journal, and full HCI locally. Wait for both app authentications, a charging battery reply and the app's charging pause before cueing undock. Timestamp the cue on the Q25 and ask the wearer to confirm undock and the launcher. Pull the HCI capture as a file through ADB. Direct root output on this setup produced a misframed stream. Align journal and packet times on the Q25 wall clock. Match the two initial PRESENT notifications to the same Daily frame. Restore the prior HCI setting after seated readback.

**Charging exit gated the first frame in this run.** Faceclaw established charging mode and received a docked case reply with 100% and charging. The next charging-mode battery poll still reported charging. The initial `ON_HEAD` report left that state active. An `OFF_HEAD → ON_HEAD` transition 1.157 seconds after the initial report triggered `charging ended`. The first noncharging battery reply came after that exit, during startup. The undock cue and confirmation bound the wearer action. A case VBUS edge was not timestamped.

| Marker after charging exit | Elapsed |
| --- | ---: |
| Faceclaw starts reconnect | 2.005 s |
| GATT connected callbacks, right / left | 2.037 / 2.039 s |
| Both Faceclaw authentication ACKs | 3.269 s |
| First full-raster frame ACK on HCI, right / left | 3.907 / 4.163 s |
| Same per-eye frame ACK in the Daily journal, right / left | 3.915 / 4.171 s |

The app closed and reopened both GATT clients. HCI retained the two original encrypted controller links through the first frame. The wearer confirmed the launcher in both lenses. The 256 ms per-eye ACK gap measures protocol completion. Both readbacks restored the installed hybrid and case routes, logged zero transport errors and made zero flash writes. Faceclaw reopened and the Q25 logging mode was restored. [Undock trace receipt](evidence/m23-mac-undock-display-dec04.json)

### Use full-panel frames in connected RAM tests

December 4, 2026. The connected stereo RAM builder defaults to packed 640×480 raster support. Use `--no-full-panel` to reproduce the previous 576×288 carrier. Installed application builds, local display probes and the legacy scene-cache fixture keep their existing display mode. Full-panel firmware advertises settings field 136. The companion checks the capability on both temples before switching from the legacy crop. The existing G2 driving surface uses the full 640×480 canvas with its own depth and saved widget layout.

The physical build used pair 130, the verified hybrid baseline, the installed bonds seeded into RAM, bilateral case UART, crystal panel delays, the normal ambient luminance path, awake touch and forced disconnect disabled. The C fixture in `firmware/standalone/tests/full-panel-band.c` checks the full 480 rows, edge nibbles, validation before writes and legacy band behavior. The explicit full-panel RAM build and the new default built byte-identical images.

**Physical geometry passed.** The direct Q25 fixture sent a centered outline and four blocks outside the legacy crop. The right needed the usual display prelude before accepting raster traffic. Each temple acknowledged all 21 records. The wearer confirmed the outline and corner blocks in both lenses. Both readbacks matched the expected full-panel payload signature `da34023d`. Both resumed the verified installed hybrid with zero flash writes, and regular Faceclaw reopened on the Q25. The fixture verifies the receiver and panel geometry. The modified Faceclaw launcher and driving screens still need combined acceptance on the Q25. [Full-panel receipt](evidence/m23-full-panel-edge-mac-dec04.json)

**Initial timing comparison from the matched 12-frame worn capture.** The archived Rev 45 per-eye ACK gap was 18 ms median. Rev 45 used one logical PRESENT for the two eyes. In the openFCLW archive, the final right and left PRESENT writes were 262 ms apart at HCI, while their corresponding ACKs were 211 ms apart. This locates a substantial part of the old gap before the second PRESENT reaches the controller. The full-panel marker fixture sent the two eyes separately for geometry verification. For a fresh timing comparison, use the same raster and action in each supported display path. Report compositor-to-first-write, per-eye PRESENT submission, and per-eye ACK times separately. Use the reconstructed OpenCFW display path as the stock geometry reference until a matching on-device timing capture exists. [Matched worn comparison](evidence/m23-identical-undocked-mac.json) · [Rev 45 panel hook](https://github.com/jimrandomh/g2flash/blob/c8fd8e85c77e8f378cce52029dd1225e4ab11caa/patches/patch_compress.py)

### Time staged full-panel stereo against the archived Rev 45 run

December 4, 2026. Use the qualified full-panel RAM images above and the saved development bonds. Build the disposable exact-frame Android APK at app commit `6000d5c5` using the [bench fixture patch](firmware/standalone/android-m23-stereo.patch). Apply its communicator hunks at the current start and close methods. Keep the newer standalone Daily pair check. Verify the APK signer against the Q25's original APK and back up its preferences before temporarily installing build revision 4. Use the Q25 over wireless ADB, start full HCI logging before app connection, and keep the glasses undocked and worn while sending marker 0 followed by 1–12 with the [same fixture procedure](#use-identical-input-frames-for-the-physical-comparison). Wait for both ACKs before each subsequent marker. Use the fixture's `M23 stereo fixture sequence` log timestamp as time zero for every update.

The first attempt delivered six scored frames before the wearer reported that the image disappeared. Faceclaw sent an intervening frame and the seventh fixture marker received no bilateral ACK. The retry disabled the app's screen timeout and suspension when the display is off. All 12 frames then completed. Reassemble each eye's 640×480 raster from HCI, crop it at (32, 96) to 576×288, and compare each PRESENT with the archived crop for that sequence. Match the raw ACK by side, link, message ID, one-byte payload size and PRESENT CRC. All 24 crops matched, and each side kept one link generation throughout the scored run.

| Measure in milliseconds, min / median / max | Archived Rev 45 | Full-panel RAM |
| --- | ---: | ---: |
| App ACK gap between lenses | 5 / 18 / 36 | 1 / 11 / 51 |
| Fixture marker to final app ACK | 54 / 93 / 122 | 617 / 712.5 / 810 |
| HCI PRESENT write gap | One logical PRESENT | 4 / 6 / 12 |
| Raw HCI ACK gap between lenses | — | 1 / 22 / 46 |
| Fixture marker to first HCI PRESENT | — | 485 / 584.5 / 660 |

The app resolves ACKs in queue order, which can reduce its reported lens gap when the left raw acknowledgment arrives first. Compare the two builds using the app ACK rows and use the raw HCI rows to examine the RAM timing separately. The reference APK and its 210-second worn hold differ from the live retry. Rev 45 sends retained/delta commands. The full-panel RAM path uploads each eye's full raster on updates. Its median time was already 584.5 ms by the first PRESENT write, so the next timing comparison should isolate band encoding, transfer, and ordered staging before assessing panel timing. This run did not instrument optical skew.

Readback captured 480 rows, the same final panel signature and zero transport errors on both temples. The case released both to the verified installed hybrid without flash writes. The Q25 original APK hash, preference files, Daily pair opt-in and snoop mode verified after restore. Keep APKs, backups and raw captures local. [Per-frame timing and readback receipt](evidence/m23-mac-full-panel-frame-timing-dec04.json)

### Profile full-panel band staging before PRESENT

December 4, 2026. Repeat the [same worn fixture and 12 markers](#time-staged-full-panel-stereo-against-the-archived-rev-45-run) with the same full-panel RAM image hashes and app source `6000d5c5`. Apply the [profiling overlay](firmware/standalone/android-m23-staging-profile.patch) to the disposable app checkout in addition to the exact-frame fixture. Build revision 4 and verify the signer before installing. Leave the trial timeout disabled and keep both temples undocked during the measurement. Stream `adb -s "$q25" logcat -v epoch FaceclawComm:I FaceclawBle:I '*:S'` to a local file before the first marker and capture full HCI in parallel. The first worn repeat had all 12 paired HCI scenes and a 526 ms median to first PRESENT, but Android's retained log lost early app markers. The second repeat used the continuous stream and supplied the complete profile.

Use the `stage-profile frame` line for compositor and lazy band RLE time, the per-band lines for transport encoding, Android GATT calls and observed ACK-window stalls, and the staging callback as a cross-check against HCI. In HCI, join the band write start, write end and ACK by link, side and message ID. Verify one write and one notification per scored record and the canonical crop at both PRESENTs. Each frame used 30 band records, each fitting in one ATT write with 874 template bytes total. All 24 per-eye crops matched.

| Phase of the complete repeat | Min / median / max (ms) |
| --- | ---: |
| Fixture marker to bands ready | 14 / 47 / 50 |
| Bands ready to first band write at HCI | 5 / 5 / 7 |
| First to last band write at HCI | 430 / 467.5 / 543 |
| Last band write to final band ACK at HCI | 20 / 30 / 38 |
| Final band ACK to first PRESENT at HCI | 10 / 15.5 / 18 |
| Fixture marker to first PRESENT at HCI | 502 / 561 / 644 |

Band RLE was 6 ms at the median, within the 47 ms preparation phase. The separate app send timeline measured 237.5 ms in serialized GATT write calls including their Android callbacks, 194.5 ms from observed ACK-window block to send start, and 15 ms in transport encoding across the 30 bands. These measurements describe work within the band transfer span. Raw ACKs overlap sending. The app timings should be read alongside the HCI phases. The ACK window delayed a median of seven bands. Across the 12 frames, 85 of 120 bands over the 512-byte logical-message threshold were delayed, versus 8 of 240 at or below it. All of these fit in one ATT write after compression. To reduce the measured 468 ms band span, compare a smaller set of staged writes against this baseline before changing the final ACK barrier. The test measured host/controller traffic and protocol ACKs. It did not directly measure RF airtime or optical timing. [Per-frame profile and restoration](evidence/m23-mac-full-panel-staging-profile-dec04.json)

### Compare full-frame and changed-band uploads while worn

December 4, 2026. Apply the [firmware overlay](firmware/standalone/m23-changed-band-ram.patch) in a disposable checkout at `eb2501a`. Run the full-panel band fixture with the host C compiler. Build the paired images with the pinned Mac tools, zlib and Cordio, then load both through the verified USB case path.

```bash
cc -std=c11 -Wall -Wextra -Werror firmware/standalone/tests/full-panel-band.c -o "$out/band-parser-test"
"$out/band-parser-test"
python3 firmware/standalone/hardware/stereo/build.py --output "$out/ram" \
  --zlib-source "$zlib" --cordio-archive "$cordio" --pair-index 130 \
  --seed-ram-bonds --run-ticks 12000 --case-uart both --awake-touch \
  --panel-crystal-delays --no-forced-disconnect --touch-wait-rx --touch-wait-cmdact \
  --ambient-live --ambient-reference-curve --ambient-indoor-curve --imu-probe --wear-report \
  --head-up-axis x- --awake-swipe-check --daily-als-telemetry --full-panel --compare-full-panel-bands
```

Build the signed disposable Q25 APK from app commit `6000d5c5`, applying the exact-frame, profiling, and [changed-band](firmware/standalone/android-m23-changed-band.patch) overlays in that order. The firmware requires all 480 rows for the full-frame path. For command 37, it seeds the staging buffer from the current packed front image and overwrites the supplied full-width bands. The app compares each band with the last frame ACKed by both lenses, sending rows that changed to black as well as rows with lit pixels. Both modes wait for staging ACKs before queuing PRESENT.

With the glasses worn and Q25 on wireless ADB, stream the app log and record full HCI. Present marker 0 to establish the starting image. Send markers 1–12 for full-frame and 101–112 for changed-band, waiting for bilateral ACKs after each marker. The groups alternate the same two grayscale patterns on the same encrypted links. Decode RLE records and replay PRESENT on each link, retaining the previous packed raster for the changed-band records. Compare the full 640×480 byte arrays across the two groups and across the left and right lenses. Count writes and bytes from the first band through PRESENT, including both PRESENT writes. Measure elapsed time from the fixture marker in the app log and use the raw HCI ACKs for the lens gap.

| Per update, median | Full frame | Changed bands |
| --- | ---: | ---: |
| Band records, both lenses | 30 | 14 |
| Display ATT writes, both lenses | 32 | 16 |
| Display ATT value bytes | 920 | 520 |
| Marker to first HCI PRESENT | 552 ms | 355 ms |
| Marker to final HCI ACK | 674 ms | 500 ms |
| Marker to final app ACK | 686 ms | 510 ms |
| Raw HCI ACK gap between lenses | 13 ms | 13 ms |

All 48 scored lens rasters from the worn timing comparison matched byte for byte. The first readback lost its per-frame history from staging memory. A supplemental seated run placed the history in readback-retained control RAM. Its fourth full-frame update recovered after an ACK timeout and added 22 band records. The table uses the original worn run. In the supplemental run, all 48 replayed rasters again matched, and both temples returned 25 retained panel signatures each. Every signature matched the corresponding sequence across modes and lenses. Both temples returned to the verified installed hybrid without flash writes. The Q25's original APK, preferences, Daily pair marker and snoop mode were restored.

The comparison ran full-frame first, then changed-band, and both modes used a full panel scanout. It covers the fixed awake two-pattern workload. Reconnect, sleep and wake, asymmetric lens content and arbitrary frame changes remain outside the parity claim. [Per-update timing and readback](evidence/m23-mac-full-vs-changed-bands-dec04.json)

### Trace the archived grayscale wake and retry full-panel RAM wake

December 4, 2026. Re-read the original [worn Q25 captures](evidence/m23-identical-undocked-mac.json). Use the Q25 app's `G2 screen wake lock acquired` log after touch on the mirror as time zero. Match the two PRESENT ACKs by lens, message ID and the one-byte PRESENT checksum. Keep controller HCI timestamps and app receipt timestamps separate. Replay the final frame and check the common grayscale crop before comparing the final ACK.

| Archived worn capture | Wake to final app ACK | Display ATT writes through PRESENT | Graphics sent on wake |
| --- | ---: | ---: | --- |
| Rev 45 | 229 ms | 2 | One raster DRAW, 7,466 decoded bytes |
| Earlier 576×288 openFCLW RAM | 455 ms | 20 | 18 raster bands, 15,724 decoded bytes |

The observed Rev 45 session had acknowledged shutdown 16.385 seconds before the wake marker. The wake had one SESSION START, a brightness record, the DRAW, and one logical stereo PRESENT. The archived RAM run restored the same crop on both lenses after black. Neither capture reused the scene in place of a graphics upload. Rev 45 carried its DRAW in 118 compressed ATT-value bytes. In the earlier RAM capture the sleep action was a black-frame presentation, with no separate shutdown ACK in that window. These are protocol timings from two individual archive samples with different sleep handling.

The new Mac run used the previously qualified 640×480 RAM pair and temporary exact-frame APK at app source `6000d5c5`. Mirror input and the app's screen-off session suspension were enabled. Both seated temples acknowledged the first grayscale frame, then HCI reported supervision timeout on the original right and left links before the first controlled update. Their disconnects were 11.558 and 13.929 seconds after the final baseline app ACK. A fresh RAM start intended for a quick seated sleep interval never established a bilateral image. Three right link-establishment attempts ended with HCI reason `0x3e`. Neither new attempt reached the mirror sleep or wake trigger. In source, the full-panel transport bypasses the scene-cache lookup. The current full-panel wake time and the on-device wake behavior remain unmeasured.

To repeat with the glasses worn, have the wearer ready before the temporary fixture starts. Confirm the bilateral starting frame and undock, then blank via mirror double-tap. Capture the black frame, any EvenHub shutdown ACK, and the phone wake-lock acquisition on the next double-tap. Compare the decoded wake records and final ACKs, and check the restored exact crop. For a close Rev 45 comparison target the archived shutdown-to-wake interval of about 16.4 seconds. Keep both captures and case readbacks local. [Wake trace and restoration receipt](evidence/m23-mac-wake-parity-dec04.json)

### Complete the full-panel sleep and wake comparison while worn

December 4, 2026. Start the same signed exact-frame fixture and 640×480 RAM images used above. Load both temples while seated. In this run the wearer undocked before the Q25 app was opened, so both links were established while worn. Set the display timeout to never, enable mirror touch and EvenHub screen-off suspension, and disable the Band for the fixture. Verify the starting grayscale pattern and send markers 1 through 12 to end on the same image as the archive. Stream the Q25 app log over wireless ADB and enable full HCI capture before connecting.

Verify the mirror bounds and double-tap its center. Wait for both black-frame ACKs and the mode-0 shutdown ACK before timing the sleep hold. Double-tap again and use the Q25 wake-lock acquisition as time zero. Decode every graphics record through the final bilateral PRESENT ACK. Match both lens images to the canonical grayscale crop and match the raw ACKs by link, side, stream ID and checksum.

| Capture | Wake to final app ACK | Graphics sent on wake | Display ATT writes through PRESENT |
| --- | ---: | --- | ---: |
| Archived worn Rev 45 | 229 ms | One raster DRAW | 2 |
| Worn full-panel RAM, three cycles | 1,184–1,223 ms, median 1,214 ms | One full black frame, then the full grayscale frame on both lenses | 64–66 |

All three scored cycles acknowledged shutdown and restored the exact grayscale crop. HCI kept both links from the first scored sleep through the third wake. The final raw HCI ACKs arrived at 1,180, 1,210 and 1,220 ms in sorted order. Each wake sent 60 band records and four PRESENTs across both links. The final ACK for the intermediate black frame arrived 592–663 ms after wake. No scene-cache selection appeared in the scored wakes. The archived Rev 45 run sent a DRAW and used one logical stereo PRESENT.

The shutdown-to-wake intervals were 16.775, 12.135 and 16.691 seconds versus 16.385 seconds in the archive. The second timer began before its shutdown ACK was logged. Two warm-up frame ACK deadlines and one blackout ACK deadline triggered app recovery. A third mirror input missed the black-frame deadline, and a repeat supplied the third scored cycle. The wearer confirmed both lenses went dark and returned. This measures display and session resume rather than MCU sleep depth or optical skew. Both temples returned to installed hybrid firmware after readback with zero flash writes. The Q25's original APK, preferences, Daily pair marker and snoop mode verified after restore. [Worn wake timing and restoration](evidence/m23-mac-worn-full-panel-wake-dec04.json)

### Resuming full-panel display without an intermediate black upload

December 4, 2026. Build the signed disposable Android fixture from app commit `a6741cd5` with the same exact-frame and staging-profile overlays. Verify that the packaged DEX contains the `standalone full-panel resume waiting for unblank` marker and that the installed Q25 APK hash matches that file. Use the same left and right full-panel RAM binaries as the [previous worn wake test](#complete-the-full-panel-sleep-and-wake-comparison-while-worn). Load both while seated, then undock before opening Faceclaw. Send the 12 alternating grayscale updates. For each wake, capture the bilateral black sleep frame, the mode-0 shutdown ACK, phone wake-lock acquisition on the next mirror double-tap, and the restored bilateral PRESENT ACKs. Decode the HCI records between wake and the final ACK. Read `panel_startup_black_report` separately through the seated case.

| Worn capture | Wake to final app ACK | Display ATT writes during wake |
| --- | ---: | ---: |
| Archived Rev 45, one wake | 229 ms | 2 |
| Same-session full-panel control, three wakes | 1,307 ms median | 64 |
| Corrected full-panel app, three wakes | 698 ms median, 657–739 ms | 32 |

The first disposable APK omitted the fix and supplied the control trace. All three control wakes presented a black raster before the restored grayscale raster. The corrected APK emitted the resume marker on each wake, then sent one grayscale raster per lens. Each wake contained 30 band records and two PRESENTs across both links, with no black presentation between resume and the restored frame. The corrected raw HCI final ACK median was 694 ms. All three corrected wakes restored the same grayscale crop, and the wearer confirmed both lenses darkened during sleep and showed the pattern again.

The first two corrected shutdown-to-wake intervals were 16.666 and 16.731 seconds, close to the archived 16.385 seconds. Their final app ACKs were 657 and 698 ms. The third corrected shutdown-to-wake interval was 1.854 seconds and its final app ACK was 739 ms. Keep that shorter hold separate when comparing sleep duration. Startup-black readback recorded 480 rows on each temple with the same `84eb77cd` signature as the previous run. Both installed hybrid boots and case routes were restored without flashing. The Q25 original APK, preferences, Daily pair marker and snoop mode verified after restore. [Per-cycle timing and startup-black readback](evidence/m23-mac-full-panel-wake-skip-black-dec04.json)

### Reuse the last full-panel frame through display sleep

December 4, 2026. Apply the [cached-wake firmware overlay](firmware/standalone/m23-full-panel-wake-cache-ram.patch) in a disposable checkout at `8ed94bd`. Build the same bond-seeded pair 130 used by the [changed-band recipe](#compare-full-frame-and-changed-band-uploads-while-worn) with `--full-panel --full-panel-wake-cache` in place of the changed-band flag. Run the overlay's host test against the scene session, flat-scene decoder and Rev 45 scene runtime. On Mac, use a scratch copy of `rev45-scene.c` with its ELF-only section attribute removed for this host executable.

Build the temporary Q25 fixture at app commit `a6741cd5` with the exact-frame and staging-profile overlays plus the [cached-wake Android overlay](firmware/standalone/android-m23-full-panel-wake-cache.patch). Enable the path after both temples advertise settings field 137. Mode 0 of private record 38 stages a blank PRESENT while the packed front buffer stays intact. Mode 1 selects that front buffer with the same token. Both eyes must acknowledge selection before either gets a PRESENT. The app compares both desired rasters to the saved scene and falls back to full bands on a mismatch or miss. The host test covers the exact restored pixels, a stale token, full-frame fallback, repeated PRESENT and scene reset.

Use the [worn mirror sleep/wake procedure](#complete-the-full-panel-sleep-and-wake-comparison-while-worn), with three cycles and a target hold near 16.4 seconds from shutdown ACK to wake. In HCI replay, associate mode 0 with the preceding full raster and keep those bytes across its black PRESENT. Require the matching token on mode 1 and apply the cached bytes at its PRESENT. Check that the sequence restores the same exact crop and joins both ACKs by link, side and stream ID. Record the firmware startup-black counters and cached black and restore counters in case readback. Keep all images and raw captures local.

| Worn capture | Wake to final app ACK | Graphics sent during wake |
| --- | ---: | --- |
| Archived Rev 45 | 229 ms | One DRAW and one stereo PRESENT |
| Uncached full panel after the extra-black fix | 698 ms median | 30 bands and two PRESENTs |
| Cached full-panel RAM, three wakes | 248–346 ms, median 288 ms | Two cache selects and two PRESENTs |

Both temples accepted all three cache selections and restored the exact grayscale crop. The shutdown-to-wake intervals ranged from 16.690 to 16.807 seconds, versus 16.385 in the Rev 45 archive. Final raw HCI ACKs were 343, 245 and 285 ms. The live cached wake used four display ATT writes and 94–98 value bytes per wake, with zero draw bands. There were no controller link changes from the first scored sleep through the last wake. The wearer confirmed both lenses went dark and returned.

The first APK accepted a cached blank, then dropped its phone-side cache record when the suspended page exited. Its wake uploaded the full frame. The corrected APK kept the cache record through the resource-preserving exit and was installed while both temples stayed in the same RAM boot. The twelve warm-up frames completed after two app ACK-timeout recoveries. Startup-black readback verified 480 rows on each temple, and each temple recorded all three cached restores. Both normal installed hybrid boots and case routes were verified with zero flash writes. The Q25 original APK, preferences, Daily pair marker and snoop mode verified after restore. [Per-cycle timing, cache and startup-black readback](evidence/m23-mac-cached-full-panel-wake-dec04.json)

### Compare split and combined cached restores on the same worn pair

December 4, 2026. In the earlier cached run's 288 ms median cycle, the first cache select left the Q25 at 104 ms, the final select ACK arrived at 179 ms, and the last PRESENT write left at 189 ms. The archived Rev 45 run sent SESSION START at 5 ms and its single PRESENT at 49 ms. The earlier cached run spent 140 ms more before the last PRESENT write and 81 ms less after it. That accounts for its final 59 ms gap to the Rev 45 sample.

Build with the [cached-wake overlays](#reuse-the-last-full-panel-frame-through-display-sleep), then apply the [combined firmware delta](firmware/standalone/m23-combined-wake-ram.patch) and [combined app delta](firmware/standalone/android-m23-combined-wake.patch) to those prepared trees. Run the updated host cache fixture and use the same full-panel RAM-only build arguments. Record 38 mode 2 validates the parked token and presents directly from the packed front buffer. The app queues one mode 2 record per lens together. The regular split path stages both cache selections, waits for both ACKs, then queues PRESENT for both lenses. Both modes use the same cached blank path for sleep.

Use the worn Mac/Q25 fixture with the two links established after undocking. Run three split wake cycles, then create the temporary app-private marker `files/m23-wake-combined` and verify its mode-change log before running three combined cycles. Keep the same image and sleep interval. Join each final ACK to its stream ID and record the time of both writes, the final ACK and the raw inter-lens ACK gap. For a mode 2 record, reconstruct the scanout from the previously parked bytes as soon as that record is applied. Verify the matching token and presence of its ACK. During readback, check the full-panel startup-black report and the combined restore counter on each temple.

| Worn comparison | Wake to final app ACK | Raw lens ACK gap, min / median / max | Display ATT writes |
| --- | ---: | ---: | ---: |
| Archived Rev 45, one wake | 229 ms | App-observed gap 80 ms | 2 |
| Same-session split, three wakes | 286 ms median, 271–313 ms | 1 / 12 / 14 ms | 4 |
| Same-session combined, three wakes | 278 ms median, 217–297 ms | 14 / 16 / 74 ms | 2 |

In the combined run, the final presentation write left at a median of 121 ms versus 186 ms for split. The median interval from that write to the final app ACK was 139 ms versus 97 ms for split. These are separately calculated medians. The worst combined ACK gap occurred with writes 5 ms apart. The earlier right write took 178 ms to ACK and the left took 99 ms. This trace locates that spread after the writes reached HCI and leaves RF timing and panel timing unresolved. All six cycles used the same grayscale raster, and the wearer confirmed both lenses returned. The holds ranged from 16.648 to 16.799 seconds. Optical skew was outside the instrumentation.

Each temple validates the token independently in combined mode. A one-sided miss can let one eye display the cached raster before the app starts bilateral raster fallback. Use the split path as the baseline while that failure case and the wider ACK gap remain open. The host fixture covered stale tokens, duplicate combined restores and full-frame fallback. Startup-black readback verified all 480 rows per temple, and both reported three combined restores. Both installed boots and case routes returned with zero flash writes. The Q25 original APK, settings and snoop mode were restored. [Timing breakdown, per-lens ACKs and readback](evidence/m23-mac-combined-cached-wake-dec04.json)

### Trace the split wake before the first cache select

December 4, 2026. Reuse the exact RAM images and Q25 fixture from [the combined-wake comparison](#compare-split-and-combined-cached-restores-on-the-same-worn-pair), with startup black enabled and the app-private `files/m23-wake-combined` marker absent. On the Mac with the Q25 over wireless ADB, start continuous epoch app logging before opening the fixture and record HCI snoop from before connection. Warm up with the same 12 grayscale updates while worn. Use the phone mirror double-tap to blank and wake three times, targeting 16.385 seconds after the shutdown ACK. Run RAM readback after reseating, release both installed boots, and restore the original Q25 setup.

Time from `G2 screen wake lock acquired` in both app captures. In Android H4 snoop, find the checksummed, single-fragment SID 1 legacy prelude write (27-byte ATT value) and the matching notification (15-byte value) on the same link and sequence. Join the app's `Got ACK for prelude`, `EvenHub session resume requested`, `Enqueued image update`, `standalone scheduled frame=` and `sending pending message: standalone wake cache` markers. For the private display channel, match each record 38 mode 1 and each PRESENT (28) to its host write and ACK by link and stream ID. Replay the parked frame to check the archived grayscale crop. For Rev 45, match the archived [grayscale wake](#trace-the-archived-grayscale-wake-and-retry-full-panel-ram-wake) SESSION START (34) and PRESENT to its HCI writes and use app ACKs for comparison.

| Clock from wake lock | Rev 45 archive, one wake | Worn split RAM, three wakes |
| --- | ---: | ---: |
| First setup write at HCI | 5 ms, SESSION START | 6 ms median, legacy prelude |
| Setup ACK in app | 35 ms | 72 ms median |
| Image enqueue in app | 35 ms | 89 ms median |
| First cache select at HCI | — | 116 ms median, 96–119 ms |
| Last PRESENT at HCI | 49 ms | 198 ms median |
| Final ACK in app | 229 ms | 301 ms median, 298–309 ms |

The prelude took 59–78 ms from HCI write to matching notification (64 ms median). The app took another 3–4 ms from notification to resume, then 24–50 ms from resume to the first cache write. The 116 ms cycle spent 9 ms reaching HCI, 78 ms on the prelude round trip, 4 ms through resume and 25 ms getting to cache selection. The trace places the main delay at the legacy setup ACK gate in `resumeEvenHubSession()`. The app waits there in `sendPrelude(true)` before the dashboard wakes the retained compositor. Rev 45 queues SESSION START instead. The prelude round trip includes Bluetooth and temple work, and the later app interval includes unblank, frame preparation, cache matching, signature logging and send queuing. This capture cannot isolate those individual costs. The archived Rev 45 timings are one sample on its own app and firmware path.

All three wakes used two cache selections and two PRESENT writes with no band uploads. Both reconstructed eyes matched the archive crop, and the wearer confirmed both lenses returned. The raw final lens ACK gaps were 14, 16 and 17 ms. Both temples reported all 480 startup-black rows, three cached restores and zero combined restores. Both returned to their installed firmware with zero flash writes. The Q25 original APK, preference files, Daily pair marker and snoop setting were restored. [Per-cycle timing, capture fingerprints and readback](evidence/m23-mac-split-wake-prelude-dec04.json)

**Follow-up after parity.** Compare a capability-gated retained-session resume with the current legacy prelude using the same fixture and the split cache ACK barrier. Verify fallback through setup after an expired or invalid session. Measure the first cache write and final stereo ACK.

### Resume a retained split wake without the legacy prelude

Apply the [RAM firmware delta](firmware/standalone/m23-retained-wake-ram.patch) and [Android fixture delta](firmware/standalone/android-m23-retained-wake.patch) on top of the [split and combined wake fixture](#compare-split-and-combined-cached-restores-on-the-same-worn-pair). Rebuild both images using the full-panel wake-cache recipe, leaving startup black enabled. Build the signed temporary Q25 APK at build revision 4. The host scene test covers stale and valid mode 3 selection, a black panel until PRESENT, full-raster recovery, and rejection after the cache is reset.

The fast path requires field 139 from both temples, both live links, an ACKed shutdown, a parked frame, and no pending custom wake claim. Mode 3 of record 38 stages the cached frame and clears the temple's suspended state only on a valid token and framebuffer lease. The app waits for both select ACKs before queuing either PRESENT. The ordinary resume sends the legacy prelude if the fast path is ineligible. If a desired frame differs or a temple replies with a cache miss, the retained path sends the same prelude, waits for its ACK, then renews both framebuffer leases before sending fresh full-panel bands. A transport-level ACK timeout follows the existing reconnect path, which starts with the normal prelude.

Repeat the three worn mirror wakes and warm-up from the [previous Mac split-wake trace](#trace-the-split-wake-before-the-first-cache-select), using wireless ADB and continuous epoch app and HCI logging. Leave `files/m23-wake-combined` absent. Require two mode 3 selects, two PRESENTs, matching grayscale crops, and zero SID 1 prelude writes on each healthy wake. Then set the temporary app-private `files/m23-wake-bad-token` marker and run one more cycle with the right token deliberately wrong. Join the zero-size right select reply and positive left select reply to their stream IDs. Confirm a legacy prelude and its ACK precede the replacement bands, and confirm the first PRESENT follows staging on both temples. Remove the token marker and restore both installed boots and original Q25 setup after readback.

December 4, 2026 results. A short read from the case bridge stopped preflight before any RAM image was loaded. A USB reconnect and reseat restored the bridge. The first APK ran three healthy retained wakes in 188–223 ms. Its fallback attempt was unscored because the mirror gesture did not trigger sleep. The final signed APK added explicit lease renewal after a prelude fallback and repeated the workload on the same RAM pair.

| Worn mode | First cache select at HCI | Wake to final app ACK |
| --- | ---: | ---: |
| Archived Rev 45, one wake | — | 229 ms |
| Previous split with prelude, three wakes | 116 ms median | 301 ms median, 298–309 ms |
| Retained split, three final-build wakes | 40 ms median | 204 ms median, 199–240 ms |
| Forced right token miss, one final-build wake | 34 ms | 723 ms |

The final successful wakes used four display writes each and no wake prelude or draw bands. The raw lens ACK gaps were 1, 0 and 16 ms. The forced miss returned both select replies by 90 ms and sent the normal prelude at 97 ms. HCI saw its ACK at 135 ms, right and left lease renewals at 146 and 149 ms, and the first PRESENT at 593 ms after the 30 replacement bands. Both lenses reconstructed the same grayscale crop, and the wearer confirmed both returned. The cache-miss test validated live-link fallback with a stale token. Natural lease expiration, no-response recovery, and optical timing were outside this trial. [Timing and RAM readback](evidence/m23-mac-retained-split-wake-dec04.json)

Each temple retained the same startup-black signature for 480 rows, seven cached blank presentations and six cached restores across the two APKs, with zero combined restores. The recovery tool released both installed boots without flash writes and verified both case routes. The Q25 original APK, preference files, Daily pair marker and snoop mode were restored.

### Wake after the framebuffer lease expires naturally

Apply the [expiry counter RAM delta](firmware/standalone/m23-expired-lease-ram.patch) and [Q25 fixture delta](firmware/standalone/android-m23-expired-lease.patch) on top of the [retained split wake recipe](#resume-a-retained-split-wake-without-the-legacy-prelude). Use the same bond-seeded full-panel images and signed build revision 4 procedure. Keep both the combined wake and bad-token markers absent. The expiry fixture keeps the firmware's 90-tick framebuffer lease deadline and reports the transition in six RAM words. The app-private `files/m23-hold-fb-renewals` marker pauses the scheduled framebuffer acquires on the compatible pair. Explicit reacquires during fallback still run.

On the Mac with wireless ADB, start continuous app and HCI captures before launching the fixture. With both links up and the glasses worn, do the same warm-up and one healthy split wake after approximately 16.4 seconds of sleep. Create the renewal hold marker and verify its app log. Blank again and wait 260 wall-clock seconds from the shutdown ACK before waking. The original 105-second hold still restored the cached frame on both temples after approximately 117 seconds since the last acquisition. The deadline counts firmware ticks. Verify no framebuffer ACQUIRE or RELEASE appeared on either link during the longer hold and match the size-zero reply from each mode 3 record to its side and stream ID. Measure wake to final app ACK with the same wake-lock anchor. Check that the normal prelude ACK and both framebuffer reacquires precede replacement bands, and that both full rasters match the same grayscale crop. Clear the hold marker after capturing the wake.

Read six little-endian words from each temple's `physical_framebuffer_expiry_report` symbol before releasing installed boot. In order, the fields are expiry count, acquisition tick of the expired lease, expiry tick, latest acquisition tick, inactive retained SELECT count, and explicit RELEASE count. Require expiry at acquisition plus 90, one inactive SELECT reply per temple, and zero explicit releases. Verify the 480-row startup-black report and zero combined restores. Restore the original Q25 app, configuration, pair marker and snoop mode.

December 4, 2026 results. The case bridge retried after a short UART read before RAM load. All three scored wakes used the same RAM pair and the original lease clock.

| Worn wake | Shutdown ACK to wake | Wake to final app ACK |
| --- | ---: | ---: |
| Short control with valid lease | 16.671 s | 235 ms |
| Shorter refresh pause with lease still valid | 105.257 s | 207 ms |
| Natural expiry with no scheduled refresh | 260.549 s | 942 ms |

The last framebuffer acquires were approximately 274.9 seconds before the expired wake. HCI showed no release, intervening acquisition, or reconnect. Both cache selects returned zero-size replies by 129 ms. The app sent the legacy prelude at 138 ms, received its HCI reply at 173 ms, and reacquired both leases at 184 and 188 ms before sending 30 full-panel draw bands and two PRESENTs. The raw lens ACKs were 1 ms apart. Both reconstructed crops matched the grayscale reference, and the wearer saw both lenses go dark and return. The earlier deliberate right-token miss took 723 ms. This test exercised a natural timeout on both temples while periodic renewal was intentionally paused. [Timing and readback](evidence/m23-mac-natural-framebuffer-expiry-dec04.json)

Readback recorded one expiry per temple at exactly 90 ticks, left 102 to 192 and right 93 to 183, with one inactive SELECT and zero explicit releases per side. The reacquires were 106 ticks and about 275 wall-clock seconds after the previous acquires, which puts the 90-tick deadline at roughly 234 wall-clock seconds on this bench. Both temples reported all 480 startup-black rows and zero combined restores. Both returned to their installed firmware without flashing, and the Q25 original APK, preferences, Daily marker and snoop mode were restored.

### Recover when one retained cache-select ACK is missing

Apply the [one-shot RAM fault delta](firmware/standalone/m23-missing-select-ack-ram.patch) on top of the [retained split wake recipe](#resume-a-retained-split-wake-without-the-legacy-prelude). Use the same signed Q25 APK from that checkpoint and the bond-seeded 640×480 RAM builds. Leave the combined, bad-token and renewal-hold markers absent. The delta suppresses only the first positive mode 3 select ACK on the right temple after it has validated and staged the token. It omits the ACK from both the notification and any ACK history without closing the link. The left temple works as usual.

Capture continuous app and HCI logs before connecting the worn pair. After the grayscale warm-up, blank and hold approximately 16.4 seconds after the shutdown ACK, then wake through the Q25 mirror. Verify the two retained selects and the left ACK on the original links. Match stream, logical checksum and link for the right SELECT and check that its reply is absent. Check all PRESENT writes from wake through the timeout, GATT reconnection and successful normal prelude. Check whether the controller links change. Join the recovered full-frame PRESENTs to their links and time the final app ACK from the wake-lock marker. Repeat the blank and wake after the recovered frame. Check for two positive retained-select ACKs before either PRESENT, zero prelude writes and zero bands on the following wake.

Before releasing normal boot, read three little-endian words from the `physical_retained_select_drop_report` symbol on each temple. The words are omitted ACK count, dropped stream ID and logical record checksum. Confirm exactly one right-side omission and zero on the left. Check startup black and the cache and combined counters. Restore the original Q25 app, preferences, Daily pair marker and snoop mode.

December 4, 2026 results. A short UART register read stopped the first case preflight before RAM load. A second preflight succeeded. The two selects left HCI at 28 and 31 ms. The left ACK reached HCI at 67 ms. The right select used stream 213 and checksum 53419. The firmware retained exactly one omission with those values, and HCI contained no right ACK or ACK history for it.

Faceclaw timed out at 3.105 s, began its GATT reconnect at 5.116 s, and reauthenticated both temples at 6.296 s. HCI retained both original controller links. There were zero PRESENT writes before the successful normal prelude ACK at 6.336 s. The 30 replacement bands were staged before the two PRESENTs at 7.006 and 7.011 s. Both lens crops matched the grayscale reference. The final app ACK came at 7.156 s, with a 31 ms raw gap between lenses.

The following requested wake reused the cached frame with two select ACKs, two PRESENTs, zero bands and zero prelude writes. The final app ACK was 213 ms. The glance surface interrupted the first blank after recovery, and the last shutdown ACK came 1.417 s before the scored wake. This confirms fast-path recovery on the next requested wake with a shorter sleep interval than the original fault cycle. The wearer confirmed both lenses went dark and returned. Readback verified all 480 startup-black rows, three cached blanks, two cached restores and zero combined restores per temple. Both installed boots and the Q25 original app and setup were restored. [HCI timing and RAM readback](evidence/m23-mac-missing-retained-select-ack-dec04.json)

### Install the full-panel retained split build for Daily capture

Use the [Daily firmware overlay](firmware/standalone/m23-daily-retained.patch) at `8ed94bd5` or the unchanged standalone sources at `d43859f`, and the [Daily app overlay](firmware/standalone/android-m23-daily-retained.patch) at `a6741cd5`. These overlays carry the full-panel receiver, split staging, cached wake and normal prelude recovery into the installed development build. The app retains the original driving layout and the regular Daily journal. Combined restore, changed-band uploads and bench fault injection remain separate.

From the GitHub companion revision `632c9567`, apply the [companion display prerequisites](firmware/standalone/android-m23-display-prerequisites.patch) first, then the Daily app overlay. The prerequisite patch reproduces the Android Kotlin sources and tests at `a6741cd5`. The two overlays together were checked against the Kotlin session sources used in the installed Daily APK.

Build both bonded application images using the [installed hybrid recipe](#prepare-the-installed-hybrid-build-for-a-daily-capture) with `--full-panel --full-panel-wake-cache` added. Keep the pinned Hack atlas and existing local-control, case UART and ambient-luminance settings. Verify the immutable prefix fits, the recovery helpers and Rev 45 rollback hash match, and the new pair's identity and journal layout match the saved hybrid pair. Run the full-panel band and retained-token host tests. Build the matching normal Android APK at build revision 4, with no marker-driven test controls.

With both temples seated, install each with [the journal-preserving upgrade command](#prepare-the-installed-hybrid-build-for-a-daily-capture). Check the byte-for-byte application readback and journal CRC before moving to the other temple. Keep the prior hybrid images for an in-place downgrade and the pinned Rev 45 rollback available. Install the matching signed APK in place and retain the existing Daily pair marker. Start a fresh local Daily journal and brightness capture using the existing one-shot capture start. With the glasses undocked, check bilateral authentication, negotiated full panel and retained wake, both lens frame ACK rows, and a new right-temple brightness sample in the JSONL and CSV.

December 4, 2026 results. Both 65,408-byte application prefixes passed exact readback. Both bond journals, recovery bootloaders and clear OTA flags survived. The signed Q25 APK installed in place. The Daily journal recorded both lens ACKs, full-panel rendering, and five new right-temple lux and brightness samples. The brightness CSV also received five new samples. The wearer saw the launcher in both eyes after undock and after a normal sleep and wake. The wake selected the retained path, found that the desired launcher raster had changed, and replayed the prelude before repainting. Final stereo ACK was 804 ms for that installed wake. The Daily journal was left recording. [Installed images and capture verification](evidence/m23-installed-full-panel-retained-dec04.json)

### Read both temples’ display calibration through the USB case

Use the [NOR probe](firmware/standalone/hardware/nor/README.md) on seated temples
with the verified full-panel Daily application and case firmware 1.2.57.
The temporary Apollo510 program issues RDID and four-byte address reads to the
external NOR. It checks both FlashDB record CRCs and each record's internal CRC.
The readback contains only the panel ratio selector, the selected eye's saved
reduction, and validation metadata. The installed application prefix checksum
is checked before and after the RAM boot. Release each temple and verify case
routing before moving to the other side.

The pinned openCFW source computes the per-eye maximum from the factory
selector in `nvSysDt` and the corresponding reduction in `kvSetting`. Use
that calculated register value when building the nominal-curve candidate.
Measure daylight readability and bilateral brightness transitions separately
with the same visible Faceclaw frame. This test does not measure emitted light.

December 4, 2026 physical RAM results on the CachyOS bench. Both temples
identified the MX25U25643G twice as `C2 25 39`. Each had one valid committed
factory record and one valid committed settings record.

| Temple | Factory selector | Saved reduction | Calculated panel register ceiling |
| --- | ---: | ---: | ---: |
| Left | 13 | 0 | 6,590 |
| Right | 15 | 0 | 7,100 |

The case initially closed the left bridge route before readback. Its normal
reset reopened the route and preserved the report. The repeat recipe uses
`--reset-before-readback` and verifies a new challenge per RAM boot so a
retained report from a prior run cannot qualify. Use these values for this
pair and measure each new pair with its own reader. No NOR or application
flash writes were issued. [Bench receipt](evidence/m23-nor-display-calibration-dec04.json)

### Compare the saved left and right NOR pin and power state

Offline comparison of the final December 4 calibration artifacts
(`nor-new-left-dec04` and `nor-new-right-dec04`). The local ELF and binary
artifacts matched the recorded probe hashes. Both NOR routines used the
same pin set and save/restore sequence. They read the Flash ID and records,
then restored six pad configurations and the CS, clock, and data-out
latches. The code restores pad mux before output latches, so the report
cannot rule out a brief electrical transition. There is no measured
post-probe pin or rail snapshot. The left probe made no direct temple
PMIC or power-control writes. The shared recovery loader can kick the
PMIC watchdog without changing its mode, target, or rail settings.

The right-only build also enabled IOM4 and the GPIO129 IMU rail, read two
extra calibration records, and checked the IMU. Its restore check
verified the sensor power/configuration registers. The code leaves host
IOM4 and the rail enabled through the end of the RAM probe. This is a
right-only difference, with no trace tying it to recovery UART2.

The boot and readback of each side used identical case UART register
values. All four retained bridge records had the same initial YHM2510
register image and matched it byte for byte on restore. The selected
register image differed by the expected side. Both final readbacks
received the recovery handshake after the intervening case reset and
proved report freshness. Both accepted CONTINUE and preserved the
65,408-byte installed application prefix. That confirms the left
recovery path was responsive after its NOR probe. The later fault
capture matched all 32 sampled PA3/PB9 GPIO tuples on the case MCU,
but the left returned zero UART bytes and the right returned 21.
The recordings do not establish whether the same signal reached the
temples or whether either temple rail was interrupted. No hardware was
accessed for this comparison.
[Calibration receipt](evidence/m23-g2-factory-display-and-imu-dec04.json) ·
[Case waveform receipt](evidence/m23-case-reset-waveform-comparison-dec04.json)

### Qualify the panel ID gate and read the IMU in RAM

The physical JBD4010 wire driver now checks the two middle bytes of its
four-byte ID reply before configuration. Run the production wire path with
the two Blackwall fixtures. The unknown reply must cause zero panel
configuration writes and zero frames. The supported reply must preserve
the 480-row startup black and all three frame checks.

```bash
python firmware/standalone/display-smoke.py --panel hardware-pio-unknown-id \
  --output build/panel-id-unknown
python firmware/standalone/display-smoke.py --panel hardware-pio-startup \
  --output build/panel-id-known
```

Read the left and right factory records with the
[USB-case runner](firmware/standalone/hardware/nor/README.md). Build `left` for
the left temple and `right-imu` for the right. Use `--calibration` for both and
`--live-imu` for the right. Leave both temples seated. Require the verified
installed prefix and normal boot release on both sides. The docked IMU check
requires ICM-45608 identity `0x81`, eight plausible accelerometer samples,
zero IOM4 errors, and exact readback of the original sensor settings.

December 4, 2026 results. Both emulator checks passed. The unknown reply
produced no writes or frames. The supported reply preserved the startup black
and completed three frames. The physical right temple passed the stationary
IMU check. Its stored `nvSCaldAG` record passed both CRC checks and a basic
mounting-matrix plausibility check. The head-up classifier remains on the
previously qualified orientation. This run did not exercise worn wake.

| Temple | Factory X/Y | Factory selector | Saved reduction | Luminance ceiling |
| --- | --- | ---: | ---: | ---: |
| Left | 2, 3 | 13 | 0 | 6,590 |
| Right | 2, 9 | 15 | 0 | 7,100 |

The right light sensor's `lux_base` was **62,845**, with a saved Q10 multiplier
of **1,024**. Both application checksums and normal boot releases passed.
No flash writes or phone changes were made.
[Calibration and IMU receipt](evidence/m23-g2-factory-display-and-imu-dec04.json)

Build the next live brightness candidate with the same connected RAM inputs
as the prior Daily test. Add
`--ambient-live --ambient-indoor-curve --factory-display-calibration evidence/m23-g2-factory-display-and-imu-dec04.json`.
The manifest must reproduce the values in the table and use the measured right
lux multiplier. Keep the 2,400 low-light baseline and the existing drive
current behavior. The candidate needs a worn bilateral edge-marker check and
a matched daylight brightness comparison against installed Daily.

### Replay archived Daily light samples against factory-calibrated brightness

Use the local Q25 Daily CSV and the manifest from the calibrated indoor RAM
build above. The replay compiles the firmware's curve and luminance functions
for the host. The standalone companion records sensor centilux divided by 100
in `lux_approx`. The column `als_raw` contains rounded decilux on this capture
path. The replay checks the two columns agree.

```bash
python firmware/standalone/replay-daily-brightness.py /path/to/brightness-lux.csv \
  /path/to/calibrated/manifest.json --date 2026-12-04 --timezone America/Edmonton
```

The installed curve reproduced 652 of 660 archived instantaneous targets and
all 112 targets at or above 10 sensor lux. At that bright end, the candidate
predicted a panel code at least as high as the installed committed level on
both eyes in all 112 samples. At the recorded 160-lux peak it predicted
6,590 left and 7,100 right, up from 4,800 each. The factory multiplier moves
the 100% target from 12.67 to 15.92 sensor lux. In the 2–5 lux interval the
median register increases were 357 left and 521 right. The replay is an
offline per-sample comparison. Commit timing, optical output, and whether
the peak coincided with the user's outdoor report remain unverified.
[Replay receipt](evidence/m23-calibrated-brightness-archive-replay-dec04.json)

### Attempt the indoor calibrated alignment check

Apply the [optical fixture](firmware/standalone/m23-indoor-optical-fixture.patch)
to `firmware/standalone/hardware/panel/panel-wire.c` in a disposable copy of
the calibrated indoor RAM source. The panel packer substitutes one grayscale
ramp, an outline and four out-of-legacy-crop markers on nonblack scenes.
It preserves startup black, sleeping frames and production gain handling.
The expected packed-plane signature is `cd0eb29d` on both sides. Use the
usual installed Daily identity and saved RAM bonds. The physical score needs
both panel IDs accepted, all four markers visible in both lenses, clean bars,
and matched brightness response during a shade and room-light transition.

December 4, 2026. The test stopped at the left bootloader beacon. The case
reported both contacts and completed its bridge arming stage. The left did
not answer after reseating, contact cleaning, the normal reset, and a
confirmed case USB restart. The right read-only control reached HOLD,
verified the installed application checksum, and released normal boot.
The case returned to 1.2.57 with both contacts detected. No RAM candidate
was loaded. Treat the left recovery route as the blocker before retrying
physical alignment or brightness.
[Loader preflight receipt](evidence/m23-indoor-calibration-loader-block-dec04.json)

With Q25 Bluetooth off and Faceclaw closed, the same left read-only control
still stopped before HOLD. The bridge armed and returned a valid case
restoration reply with status 6 where the temple beacon was expected.
Bluetooth was re-enabled and Faceclaw reopened. A seated bilateral phone
reconnect was not observed.

The independent right control used the [panel probe builder](firmware/standalone/hardware/panel/build-edge-probe.sh)
with the `prime` profile in a disposable copy, final offset (2, 9), and one
test frame before power cleanup. The runner verified the installed right
application and recovery bootloader before loading, checked the ITCM CRC,
and checked a new nonce on readback after a normal case reset. It accepted
panel ID `7b20807a`, transferred all 480 startup-black rows with signature
`84eb77cd`, and rendered one test frame. Panel power settings and normal
installed boot were verified afterward. This physically qualifies the right
ID gate and startup path. The left loader and bilateral optical acceptance
remain open.
[Isolated controls](evidence/m23-indoor-right-panel-loader-control-dec04.json)

The follow-up on installed Daily did not confirm a normal wake. Both temples
were undocked, the wearer reported no Faceclaw connection, and the Q25 did
not log a fresh bilateral frame. An independent 12-second PC LE scan did
not observe either saved Daily address. This is a bounded scan during the
failed session. After the owner flipped the USB cable, the PC detected the
case adapter again and case 1.2.57 reported both contacts seated. No boot
selection or flash was attempted during this follow-up.

Even documents five quick taps on both touchpads as a restart. The
published touch-controller source counts the taps and pulses a dedicated
output. The controller GPIO configuration names this the host-reset line.
That controller is separate from the Apollo510 application and bootloader.
[Even controls](https://support.evenrealities.com/hc/en-us/articles/13754911116047-How-to-Control) ·
[Touch gesture code](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/touch/gesture-machine/gesture.c) ·
[Touch GPIO configuration](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/touch/cycfg/cycfg.c)

After another normal case restart, the Q25 still listed both Daily bond
entries as public, matching the standalone advertising configuration.
The PC did not observe either saved address in the 25-second docked scan
or the 45-second undocked scan. The wearer reported no tone or display
response to five simultaneous taps on both pads. No new pairing started
and both saved bonds were preserved. Both contacts were present after
reseating and Q25 Bluetooth was on. No firmware was flashed.

### Compare the case reset waveform with the left beacon timeout

Use the pinned B200 1.2.57 recovery bridge with an SRAM-only diagnostic
wrapper around its relocated reset waveform. Have the wrapper call the
original GPIO write, then record the mask, requested level, GPIO input,
and output latch for up to 32 writes at case SRAM `0x20011600`. In the
reset-and-receive function, record the selected route, whether the reset
routine returned, the received beacon byte count, and any UART errors.
Read the trace through the case ROM loader before restoring the normal
case application. Use the right route first as a positive control. Release
the right HOLD normally. Do not select a temple RAM image.

December 4, 2026. The right route completed the waveform and received its
21-byte beacon. A left attempt stopped before arming with case status 3.
On retry the confirmed left route completed the reset routine. The two
routes matched on all 32 sampled writes and readings at the case MCU.
The left receiver logged zero bytes and zero UART errors before timing
out. Both runs restored the normal case application with no flash writes.
This confirms the case generates the pulse on its own GPIOs. An electrical
measurement at the left pogo interface or an independent left boot marker
is still required to show whether the reset reached the temple.
[Case reset comparison](evidence/m23-case-reset-waveform-comparison-dec04.json)

### Check for an application reply after the normal case reset

Leave the lid open with both temples seated and the case connected over
USB. Use the normal B200 console at 1,000,000 baud and the bench lock.
Query `DEA3`, send one `DEB0`, and wait for the case's reset dispatch
message. Close the console, wait 6.5 seconds, reopen it, and collect
`DEA3` and ordinary case log output for at least 28 seconds. Look for
a fresh per-side temple reply. A case reset dispatch, a seated flag, and
a temple reply measure different stages. Even an ordinary reply only
confirms application execution at the time of the reply. A startup-only
marker or a temple-side reset witness is required to verify a reboot.

December 4, 2026. Normal case firmware confirmed `reset gls L & R,
reason: cmd`. Both seated flags remained set. After reopening the
console, polls reached failure count nine on each side and produced
two `No reply` lines per side. The right-hand recovery beacon from the
previous test is a separate positive control for the recovery route.
The ordinary application-reply test yielded no positive control, so
left reboot status remains unknown. No bridge or temple image was
loaded, no pairing was changed, and no flash operation ran.

The pinned openCFW case source at `6ef58ebfabe35e8bcdb8009bdf503324093dc353`
shows separate left and right ADC sensing paths in
`application_policy_service_update_candidate.c` and trimmed averaging
in `application_policy_sensor_lowers_candidate.c`. In normal sensing,
the case switches each side's electrical probe state and compares the
ADC reading to code 620, using a second probe state when the first
reading is at or below the threshold. The result updates the flags
reported by `DEA3` as `GLS_L` and `GLS_R`. Separately, a temple's
`0x13` UART reply can confirm its charging state.

With the lid open and no reset command in the seat-check capture, the
owner reported lifting and reseating first the left temple and then
only the right, about five seconds per lift. The left lift changed
`GLS_L/GLS_R` from `1/1` to `0/0` and back. The right lift changed
the flags from `1/1` to `0/1` and back. The case also logged the
respective both-out and left-out transitions. Both flags returned to
`1/1` after the final reseat and neither side gave a normal status
reply. These two movements did not establish a one-to-one mapping
from a physical lift to a case flag on this setup. Case sensing,
mechanical coupling at the contacts, and side naming were not
independently isolated. Both raw console captures stay local.

The owner clarified that the first lift instructions had been
misunderstood. In the corrected repeat, sides were identified from the
wearer's perspective and the opposite temple was held against its
contacts. With the lid open, the observed `GLS_L/GLS_R` sequence was
`1/1 → 0/1 → 1/1 → 1/0 → 1/1`, in order for left lift, left reseat,
right lift, and right reseat. This replaces the earlier sequence as the
valid side-mapping check. The case still logged normal UART reply
failures on both sides. There was no reset command or flash operation.
Left reboot remains unverified.

### Bracket the left boot announcement with right controls

With both temples seated, run the pinned SRAM-only case diagnostic from
the [waveform comparison](#compare-the-case-reset-waveform-with-the-left-beacon-timeout)
three times in order: right, left, right. Use a separate output directory
per trial. Count UART bytes and error flags after the case reset
waveform. A valid 21-byte `HELO` followed by the challenge-dependent
`OKAY` proves the selected temple's recovery boot code ran. Release
HOLD using CONTINUE. No temple image is selected or loaded.

December 4, 2026. Both right controls returned a valid `HELO` and
`OKAY` and accepted CONTINUE. The left route completed the sampled
waveform and returned zero UART bytes with zero logged UART errors.
The case returned to 1.2.57 after all three legs. No flash was written.
The left temple's actual reset and recovery boot execution are still
unverified. A boot announcement can also be absent if the bootloader
runs but its UART startup or the return path fails.

The owner could see both entries in Faceclaw and reported they would
not match. Capture read-only Q25 `BluetoothLeScanner` logcat while the
owner undocks and revisits the same screen. Compare incoming local
names and visible address suffixes with the installed Daily manifest,
and check for the Even manufacturer field. The repeat logged scanner
callbacks from surrounding devices but none matching either expected
temple or the Even field. The local Faceclaw source at `da6c1662`,
`app/g2/pairing-candidates.ts`, can list Android bonded entries and
groups arms by the serial learned from manufacturer data. The phone
capture is consistent with saved rows and does not establish why
matching failed. Pairing and app settings were left in place.

### Trace DEB0 to the left pogo route offline

The saved B200 1.2.57 application matches the read-back case image
(SHA-256 `773b6d4cfdaf0a5a74a557e3babe8222a0ae813436b76a7437c1096d2c60d677`).
In the console handler, `DEB0` reaches the branch at `0x08000b2e`
and posts event flag `0x100`. The case task handles the flag at
`0x08006fcc`, logs the dual-temple reset, and calls `0x08009a9c`
with both routes enabled. For the left side, the dispatcher sets the
YHM2510 route through `0x0800be90`, runs the shared PA3/PB9 GPIO
waveform at `0x0800b678`, and restores the route. The command path
drives the case-side waveform without sending a temple PMIC register
write over UART2.

The retained waveform trace measured case MCU pin and latch state.
It gives no direct measurement at the left pogo contacts, the Apollo
reset input, the nPM1300 SHPHLD input, or the temple's system rails.
The right route previously produced a valid recovery beacon. The
left route produced no bytes during the 45-second comparison.
Neither result identifies the downstream reset circuit. The reach
of DEB0 to the left PMIC and a complete left power cycle remain open.
[Waveform receipt](evidence/m23-case-reset-waveform-comparison-dec04.json) ·
[Nordic SHPHLD reset behavior](https://docs.nordicsemi.com/r/bundle/ps_npm1300/page/chapters/core_components/reset/doc/frontpage.html)

After the undocked hold, a checksum-valid application status or
version reply qualifies the left pogo data path for further review of
Even's wired stock application update. A fresh patched-loader HELO
followed by its challenge-matched OKAY instead qualifies the separate
bootloader recovery path. Verify the installed bootloader and read
the update flag and application identity before considering an
official application restore. This check establishes neither an
Ambiq ROM/SBL handshake nor a complete factory restore. No hardware
was accessed during this trace.
[Wired stock application scope](https://github.com/AM-Guru/evenRealities-webflasher/blob/main/README.md) ·
[Patched loader recovery](https://github.com/drdaeman/g2-bootloader-patch/tree/42e27e9c999a340e8b7af406b83a52dc56fcf926#main-application-recovery)

### Compare the left and right pogo return paths offline

OpenCFW revision `a134413b1d6d39482dfb6cf16a9d4f8b6ea4ab63` uses
one reset routine and one case USART3 receive profile for both temples.
The reset selects YHM2510 register 3 and route 3 for the left, or
register 4 and route 5 for the right. The shared route mode is `0xc1`.
The archived successful NOR sessions and later left-only captures
matched the expected selected route and restored the original register
image. The bridge changes PB9 from the reset waveform output to the
USART3 input. The case-side reset trace and readback prove the GPIO
calls and route settings reached the case controller. They leave the
electrical signal at the pogo contacts unmeasured.

In the right–left–right capture, both right controls received the
21-byte HELO at 269 ms and the left returned zero bytes or UART error
flags in 45 seconds. A later left-only receive run logged zero bytes
and errors in 90 seconds. A separate 92.718-second weak-pull capture
logged PB9 high throughout, including with the left lifted and with
weak pull-down. Therefore the high level cannot identify an active
left TX driver. Three left application status requests each recorded
seven transmitted bytes at the case and no return. That counts case
transmission without proving delivery at the temple.

OpenCFW's application `box_uart_mgr` handles pogo status messages.
The pinned patched bootloader emits HELO separately, before it
requires a host challenge response. Its hook can skip the worker if
the UART2 runtime state differs from the expected state, if UART2
fails to wake, or if worker creation fails. Those conditions were
not read on the failing left. The available evidence narrows the
failure to the left electrical reset or UART route, or to temple
startup or UART2 initialization before emission. An independent
temple-side boot witness would distinguish those branches from a
missing return signal. No hardware was accessed for this comparison.
[OpenCFW reset dispatcher](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/a134413b1d6d39482dfb6cf16a9d4f8b6ea4ab63/g2/src/case/startup/application_policy_no_reply_reset_candidate.c) ·
[OpenCFW receive profile](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/a134413b1d6d39482dfb6cf16a9d4f8b6ea4ab63/g2/src/case/startup/application_boot_sensor_probe_reconfigure_candidate.c) ·
[Patched UART2 worker](https://github.com/drdaeman/g2-bootloader-patch/blob/42e27e9c999a340e8b7af406b83a52dc56fcf926/src/bootloader.c)

### Verify the installed case application against the stock image

December 4, 2026. With both temples out, acquire the bench lock and
verify normal B200 1.2.57 telemetry. Use the pinned recovery tool's
`g2patch.case_rom` to enter the STM32 ROM loader and verify its identity.
Read 55,752 bytes beginning at `0x08000000` in blocks of at most 256
bytes. Reset the case into its installed application even if readback
fails. Require the startup banner and fresh absent flags for both
temples.

The complete active application matched
`public/firmware-updates/g2/2.2.6.10/firmware_box.raw.bin` in WebFlasher
commit `2fcdb888facfe9c56672cbe2a3da741b44033c44`, with zero differing
bytes and SHA-256
`773b6d4cfdaf0a5a74a557e3babe8222a0ae813436b76a7437c1096d2c60d677`.
B200 1.2.57 booted normally and reported both temples out again.
No firmware was written. The inactive OTA bank and per-case identity
areas were outside this comparison. It did not exercise the pogo
electrical paths. The raw image remains local.

### Retry both recovery reads after cleaning the case pogo pins

December 4, 2026. After the owner cleaned the case's exposed pogo pins,
keep both temples seated with the lid open. Use the pinned `observed-00`
SRAM case bridge and read-only temple helpers. Read the update flag and
compare the CRC32 of the first 65,408 installed application bytes against
the Daily image. Release any completed HOLD and verify that the normal
case application returns.

The right control verified the installed prefix and released normal boot.
The left route closed with case status 6 before HOLD. The 13 bytes read
by the host were the case's status frame, not a temple boot beacon.
Cleaning did not recover the left read. The case returned to application
1.2.57 and no flash write was performed.

An unloaded DC-voltage comparison at the two exposed contacts on each
side is pending meter availability. It can detect a steady voltage
asymmetry. It does not qualify the reset waveform, the UART return
path, or behavior under a seated temple's load.

The owner then held the left temple gently against its pogo contacts
during a single read-only retry. Preflight reported both temples
seated. The left route again returned case status 6 before HOLD,
with no temple boot beacon or application read. Case firmware 1.2.57
returned normally. No firmware was written. The pressure test did not
distinguish a left electrical path fault from missing temple startup.

### Listen for the left temple through the right UART0 receiver

December 4, 2026. With both temples seated, the right recovery
bootloader ran a 292-byte volatile listener using the pinned SRAM case
bridge. The listener configured only UART0 RX on GPIO2 with the
standalone driver's line settings. It restored the prior pad, UART,
and power settings on return. No data was driven on the peer link.
Ten fresh nonce-checked reports covered ten windows of 24 million
poll iterations each. Across about 46 seconds including host exchanges,
the right reported zero incoming UART words and zero RX errors.
The left pad was inaccessible in the dock, so there was no deliberate
touch stimulus during the capture. The right accepted CONTINUE, the
case route restored, and case 1.2.57 returned normally. No flash writes.

The installed Daily left has no unconditional UART0 ping reply. The
ambient PREPARE reply depends on a live connection and a rendered frame
under an active framebuffer lease. The standalone disconnected
peer-sleep ACK handler is absent from the installed Daily left image.
Passive silence with the left in this state cannot establish whether it
is executing or whether the physical UART0 line works.

### Retain the right UART0 log across undock and reseat

December 4, 2026. Run the [retained UART0 recorder](firmware/standalone/hardware/peer-listener/README.md)
with the left on installed Daily and the right on the temporary ITCM
recorder (template SHA-256
`928ebea78482092730e0092172fda3acc768870675a017482ae18889e6441ccc`).
Cue the owner to undock, double-tap the left pad twice about three
seconds apart, and reseat. Verify the right report challenge after
reseat and restore the right installed boot.

Readback recovered 46.366 seconds of logging with 89 undocked and
97 docked PMIC samples and no PMIC read failures. The right receiver
recorded 57 words, all `0x500` (zero payload with UART framing and
break flags). No valid UART0 words or packets were received. The
measurements do not tie these events to either gesture or verify left
execution. The right's application prefix and bootloader checks passed
on both legs, and normal boot release and case route restore passed.
No flash writes occurred.

### Check whether right UART0 breaks recur while stationary

December 4, 2026. The original 57 words were all `0x500`. The Ambiq
UART data register defines bit 8 as a missing stop bit and bit 10 as
RX held low longer than a word. The capture had three bursts starting
at 8.361, 25.905, and 26.271 seconds, with a median inter-word gap of
16.663 ms. Neither the count divided by run time nor the within-burst
spacing measures the left temple's reset cadence.

A stationary dock/undock comparison captured 431 flagged words and
zero clean words over 119.259 seconds. The 192-word ring retained two
bursts at 49.703–52.319 and 101.539–102.087 seconds with the same
16.663 ms median within-burst spacing. The oldest 239 words rolled out
of the ring. The first VBUS changes were startup transients, so this
capture could not place the missing bursts relative to handling.

Repeat without pad input using the retained recorder with the complete
per-second timeline (template SHA-256
`307496701e7fda7c56c1b534882c301e66a7d40a5981ebd454341f7a02665197`).
The 79.447-second readback had zero UART words, zero errors, and no
PMIC sample failures. It contained 39 contiguous fully undocked
one-second buckets and a seated interval on each side. The burst
signature did not reproduce. The right accepted normal boot release
and the case route restored in both runs. No flash writes occurred.
Left reset status and the left power rails were outside this measurement.

### Measure right GPIO2 with weak pull-up and pull-down

December 4, 2026. Build the retained listener in
[`bias` mode](firmware/standalone/hardware/peer-listener/README.md) and
boot only the right temple from ITCM (template SHA-256
`a2101d218f1491d58e94afeb6b2a8a7f7fe35df505a2b5ae3a282946c213488c`).
Capture both VBUS states while the wearer undocks and reseats without
touching either pad. GPIO2 is an input with its output driver disabled.
Each cycle samples no pull, 50 kΩ up, and 50 kΩ down. Qualify each mode
by pad register readback and allow about 1 ms settling before taking
eight GPIO samples. Restore the pad at the end of each cycle.

The retained 49.996-second run reported zero configuration or sample
failures. With right VBUS present, high counts were 8/880 without a
pull, 880/880 with pull-up, and 0/880 with pull-down. With right VBUS
absent those counts were 0/720, 720/720, and 0/720. The right receiver
followed both weak pulls. This shows it had no opposing drive strong
enough to hold a valid logic state in the sampled windows. It cannot
locate a frame connection break or distinguish one from high impedance
at the left TX. Right installed boot and case route restoration passed.
No firmware was written.

### Compare live UART0 receive with and without a weak pull-up

December 4, 2026. Build the retained right recorder in
[`pull-uart` mode](firmware/standalone/hardware/peer-listener/README.md)
(template SHA-256
`e484d4727b6d729fc5836ae05ad958e3f7198199237309ed0f694f8c02ef87c0`).
Keep the left installed and leave the glasses stationary undocked.
Capture both alternating modes with UART0 receiving. The retained
77.452-second run covered 19 fully undocked no-pull epochs and 20
fully undocked pull-up epochs. Both modes logged zero UART words or
errors. The raw pin read high on all 19,703 no-pull samples and all
19,429 pull-up samples. Pad readback passed. Earlier no-pull GPIO-mode
samples were mostly low, so the two configurations and runs cannot
be combined into one idle-level result. The prior bursts did not
reproduce, and suppression by the pull-up remains unverified.
Right installed boot and case route restoration passed. No flash writes.

The case's `DEA3 cur` is the case CW2217 battery fuel-gauge
measurement (register `0x0e`), not a direct left rail measurement.
Four retained left-only case samples and four right-only samples from
the earlier isolated lift check both had median 36.5 and range 35–40
in that field. They cannot identify pogo current or periodic left
power interruption. The per-temple charger current printed by the
case parser comes from each temple's UART status reply, which was
absent on the left. No verified per-side current monitor or inline
pogo fixture was available. The left pogo rail current was not measured.

### Charge with the lid closed and check for a delayed left boot beacon

December 4, 2026. Leave both temples seated in the plugged-in case
with its lid closed for 30 elapsed minutes. Reopen the lid and use the
same pinned reset waveform, read-only route, and case GPIO trace as
the earlier right–left–right comparison. The new case SRAM image
(SHA-256 `5985700f365ab5e712176728512f2dd8f6a790b6c1092a7594ce3284c555687c`)
uses TIM2 to listen up to 45 seconds after the waveform, records the
first clean byte and UART error flags, and checks complete HELO
framing before returning it to the host. It services the case
watchdog between received bytes. Offline tests passed early and late
valid beacons, an intervening UART error and bad checksum, and a
silent route through the deadline.

Both right controls received 21 clean bytes and a valid HELO at
269 ms, completed HOLD, and accepted CONTINUE. The left completed the
same 32 sampled case GPIO writes, reached 45,000 ms with eight
watchdog feeds, and returned zero bytes and zero UART errors. It
never reached HOLD. The case restored 1.2.57 after each leg. A separate
75-second PC LE scan covered the owner's 30-second undock, heard
nearby devices, and saw neither saved Daily temple address. Q25
Bluetooth was already off and stayed off. Both seats were verified
afterward. Nothing was flashed. Charging duration alone does not
establish left cell charging, and its reset remains unverified.

The stock case's 180-second no-reply policy starts counting after
more than seven failed polls and has state guards that can suppress
a reset request. See the pinned openCFW
[policy source](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/case/startup/application_policy_no_reply_candidate.c).
The post-charge capture measured forced reset and receive, not the
automatic reset interval. The similar
[upstream HELO report](https://github.com/drdaeman/g2-bootloader-patch/issues/1)
used an earlier bootloader. This pair had previously verified
[the NOR deferral revision](https://github.com/drdaeman/g2-bootloader-patch/commit/42e27e9c999a340e8b7af406b83a52dc56fcf926).

### Check right-temple startup and prepare a short battery capture

With both contacts seated at the owner's direction, the extended-listen
case diagnostic targeted only the right route. It received 21 clean HELO
bytes beginning at 268 ms, validated the HOLD reply, and accepted CONTINUE.
The case returned to 1.2.57. This proves the right recovery bootloader ran.

The pinned charger probe ran from right ITCM. Its retained report contained
the start marker and zero samples. The retained board word differed from
the mode-5 value required by that probe, so it stopped before reading the
charger. The standard bridge stalled before readback and restored the case
on interruption. The extended-listen bridge recovered the report and
released installed boot. In the 22-second console capture, the normal case
reported repeated right status timeouts. Active right charging and normal
application startup remain unverified. No flash writes were made.

For a short contact after the undocked hold, use the
[quick right-temple capture](firmware/standalone/hardware/power/README.md#quick-right-temple-battery-capture).
The offline test accepted an injected right battery report and rejected case
percentage and left reports. The bench capture had no successful right
battery reply to replay. [Receipt](evidence/m23-right-case-startup-battery-dec04.json)

December 5, 2026. After more than ten hours undocked, the short right
battery tool initially saw no right contact. The brief repeat logged
seating flags left/right `0/0 → 0/1 → 0/0`, and the case reported
right seating confirmed. No right battery status frame arrived in the
three-second window. The owner confirmed the right was lifted again.
Charge level and the amount discharged remain unmeasured. The tool
issued only the case telemetry query. The raw serial capture stays local.

### Check for a left Apollo application reply without the case

After the undocked hold, keep both temples out of the case. On Linux,
use the existing BLE bench Python environment and the private manifest
for the installed Daily firmware. Keep the Q25 from competing for the
glasses connection during this check. Run the left check first, then run
the right with `--side right` as a control if needed.

```bash
python firmware/standalone/hardware/stereo/boot-witness.py /path/to/installed-daily/manifest.json
```

The check looks for the exact saved address and the openFCLW manufacturer
payload for that temple. After discovery it opens only the selected BLE
link, subscribes to the standard notify characteristic, and sends one
ordinary SID 0x09 settings read with a fresh sequence and token. The
probe makes no pairing request and sends no settings changes. If the OS
requests pairing, leave it unconfirmed. The witness requires a valid
checksum and the same sequence and token in the response on that link.
The installed Apollo application generates this response, so acceptance
proves execution through the BLE application handler. An advertisement
alone establishes radio activity. No reply leaves Apollo execution
unverified because the radio, BLE link, or application may be silent.

Offline qualification used mock discovery and GATT callbacks to check
identity matching, mismatched tokens and CRCs, truncated replies, and
the advertisement-only and silent outcomes. An independent replay
matched all four equivalent settings reads in four archived openFCLW
captures. Test Python 3.11 or newer with the existing bench Bleak
dependency. No Bluetooth adapter or hardware was opened during
qualification. Live execution after discharge remains open.

December 5, 2026. With both temples still out after more than ten hours
undocked, the CachyOS bench tested the saved Daily left address first and
the right second, 30 seconds per side. The installed manifest matched both
saved addresses and the Q25 Bluetooth adapter was already off. Neither
side produced the expected advertisement, so the tool opened no GATT
connection and sent no application query. The right did not supply a
positive control for the installed application. An additional ten-second
scan without the payload filter saw 26 distinct BLE addresses, zero
callbacks at either saved address, and zero Even manufacturer callbacks.
This confirms the scanner received nearby traffic. Neither Apollo's
current execution was established. The case and glasses were left
untouched. The scan summaries remain local.

December 5, 2026. A separate short case-console capture after the BLE
check used only the normal read-only `DEA3` telemetry query. Both
temples were seated briefly, with a lift cue after ten seconds of
detected contact. The case reported `0/0 → 1/1 → 0/0`. The owner saw
an orange LED on insertion and removal. The case recorded eight receive
header timeouts per side followed by a no-reply line for each. Neither
temple returned a battery status. The final seating flags confirmed
both temples were out. Battery level and installed application
execution remain unverified. The raw console capture stays local.

### Check for a recovery beacon after the undocked hold

December 5, 2026. Both temples were seated only for the recovery
comparison. The case confirmed contact before running the pinned short
SRAM bridge (SHA-256
`7deeb41e6bf8cc1dd080a478d4bad46c9f408f67328ad368448437a59d4a9f05`).
The left produced no host-visible bytes in the ten-second wait for
HELO. The retained trace had all 32 sampled reset GPIO writes with
matching pad and latch states. It was still in receive phase when
interrupted, so its final UART byte and error counters were unavailable.

The first right attempt ended before UART arming. The retry used the
previously verified timed-listen case SRAM image (SHA-256
`5985700f365ab5e712176728512f2dd8f6a790b6c1092a7594ce3284c555687c`).
The right returned a valid 21-byte HELO, with the first byte at
268 ms and the full beacon by 269 ms. HOLD authenticated and CONTINUE
released the installed boot. Every leg restored case 1.2.57. Neither
temple received a RAM application or a flash write. The owner confirmed
both temples were out afterward. This proves right recovery execution.
Left Apollo startup and both installed applications remain unverified.
Raw captures remain local.

### Detect the temple board from a fresh ADC sample

Rev 45's application samples GPIO16 on Apollo510 GPADC channel 3 and writes
its board classification to SRAM. Both standalone images now sample that
channel at startup using Rev 45's HFRC and repeating ADC timer sequence.
They keep the result in their own BSS for display resumes and the case UART. Three slot-3 conversions must fall in the supported range
of 101–249 mV. Failure leaves the panel, touch, and peer transport inactive.
The BLE controller can still advertise a nonconnectable `openFCLW L board`
or `openFCLW R board` diagnostic name without the Faceclaw pairing record.
The retained ADC report records power timeout (1), ADC busy (2), conversion
timeout (3), unsupported voltage (4), success (5), or unexpected slot (6),
followed by raw code, millivolts, and the assembled board value.

Build the isolated RAM pair and run the Cortex-M55 check with the Renode
version pinned in [TOOLCHAIN.md](TOOLCHAIN.md). Use a fresh output directory.

```bash
bench=firmware/standalone/hardware/stereo
python3 "$bench/build.py" --output "$images" --zlib-source "$zlib" \
  --cordio-archive "$cordio" --pair-index 129 --no-ambient-live --no-forced-disconnect
python3 "$bench/board-adc-check.py" --renode "$renode" --images "$images"
```

Each of the three build profiles passes the six scenarios with
`0x2007763c` seeded to `0x200497dc`. The tested profiles are isolated ITCM,
ITCM with case UART, and the application images with persistent bonds. A valid sample enters normal panel initialization
and emits normal BLE advertising commands. An unsupported sample and a
missing conversion both produce the diagnostic advertisement without panel
initialization. The PMIC, ADC input and controller replies are modeled. The
test does not measure physical voltage or verify an over-the-air advertisement.
[Emulator receipt](evidence/openfclw-fresh-board-adc-renode.json)

**Right-only RAM bench, December 5, 2026.** The initial single-scan
implementation timed out on the physical ADC. The right still reached
controller-ready in diagnostic mode. Three ordinary case bridge readbacks
ended before HOLD. The pinned timed receiver recovered the RAM counters,
verified the right recovery beacon and released the installed boot.

Repeat the isolated RAM recipe with the Rev 45 timer sequence, using the
right route only. Check the resident bootloader and immutable application
CRC, clear update flag, and ITCM upload CRC before release. Run a 15-second
PC scan without pairing. Use the [timed case receiver](#bracket-the-left-boot-announcement-with-right-controls)
to read `physical_board_adc_report`, `transport_report`, and
`ble_startup_step` and then release the installed boot. The final seated run
reported ADC code 563 (163 mV), board `0x00a30501`, controller-ready, 17 HCI
events, and no transport error. The PC did not decode the trial advertisement
during the seated scan. The right returned a 21-byte HELO with zero UART
errors and accepted CONTINUE. The case returned to 1.2.57. The left route
was never selected and neither temple was flashed. Undocked reception and
a fresh frame remain open. [Physical RAM receipt](evidence/openfclw-fresh-board-adc-right-ram.json)

**Follow-up after parity.** Compare the standalone and Rev 45 ADC readings
on the same pair across docked and undocked boots. Record raw-code spread,
voltage and time to the first advertisement before adjusting the detection
window.

### Verify signed BLE recovery transfers in RAM

December 5, 2026. Build the separate right-temple ITCM image with a local
P-256 public key using the [BLE recovery bench guide](firmware/standalone/hardware/recovery-ble/README.md).
Renode verified a signed 46,692-byte image and checked 813 ATT replies.
Tampering, a signed image for the other side, a premature finish and an
incorrect offset were rejected. The disconnect and idle timeout erased
partial transfers. The full emulated MRAM range remained unchanged.

On the seated right temple, the first PC trial acknowledged a partial
write but the BlueZ D-Bus connection closed during disconnect. Case
readback showed one interrupted transfer and zero bytes retained. The
retry allowed a fresh D-Bus connection and required that it read the
interrupted state. It confirmed the 12-byte partial transfer was gone,
then sent a fresh 588-byte package and verified its signed 512-byte
test image. The retained report read `2, 0, 1, 0, 1, 512`. The payload
contains a vector table prefix and a Thumb self-loop. The linked ITCM
recovery image contains no NOR, littlefs or MSPI routines. The right
recovery beacon and installed boot release passed. The case returned
to 1.2.57. No flash writes or left-route operations were issued.

**Follow-up after parity.** Measure BLE staging throughput for a full
application-sized image before considering persistent installation.
Compare 15-byte data chunks with negotiated larger chunks and count
retries on the same bench. Application activation and rollback still
require their own verification.
[Receipt](evidence/openfclw-ble-recovery-ram.json)

### Test persistent BLE OTA power loss and rollback in Renode

December 5, 2026. Build the signed receiver, managed ITCM candidate and
fixed-entry supervisor using the [persistent layout guide](firmware/standalone/hardware/recovery-ble/persistent/README.md).
The Renode fixture provisioned a confirmed baseline in one MRAM slot and
installed a signed 48,404-byte update over modeled BLE to the other. The
explicit install issued 196 modeled ROM program calls. Verification
alone and an attempted install without the supervisor layout wrote
nothing. The live slot was byte-for-byte unchanged.

Fresh machines booted the confirmed slot from all eight sampled torn
installation writes. A completed install booted the candidate once.
Reboot before confirmation restored the previous slot, including after
a partial trial marker. A cut before any trial-marker bytes were written
left the candidate eligible. An eight-byte confirmation prefix fell
back, while the complete 16-byte marker kept the candidate. A corrupted
image was rejected. A subsequent update used the opposite slot and
rolled back to the newer confirmed image when the trial was unconfirmed.

The supervisor and OTA receiver use internal MRAM only, and the linked
artifacts contain no linked NOR-reading or littlefs routines. Controller
events and the ROM programming operation were modeled. The emulator
invoked confirmation after verifying the handoff to the real candidate
image. It did not exercise the physical first-frame path or supply
actual power-loss data. Both temples were left alone.
[Receipt](evidence/openfclw-persistent-ota-power-cut.json)

**Follow-up after parity.** If the new layout is later provisioned on
a development temple, compare the recovered slot and immutable baseline
hash at the ready, trial and confirmation write boundaries. Measure
first-frame time and confirmation latency against the current
single-slot build before choosing a watchdog timeout.

## Verify right Home in RAM after a Faceclaw restart

**Passed December 6, 2026.** The 46,836-byte standalone control booted
in ITCM on the right through the pinned right-only case route. The
wearer confirmed visible Home at launch and after a fresh Faceclaw
process. A same-process reconnect also acknowledged a fresh frame.
The restarted process took 8,115 ms from its connection attempt to
the next PRESENT ACK. The test left the RAM build running. Rev 45
right-only remained installed. The left received no recovery command.

Use the archived right image and build manifest from the previous
visible Home run. The source pin is `46f2053`, with full-panel output,
panel crystal delays, fresh board-ID detection, and development
bonds seeded in RAM. Pairing data and the compiled binary belong in
the private bench archive. Use [the physical bench guide](firmware/standalone/hardware/README.md)
for the local dependencies. The CachyOS workspace replay command
below runs from the pinned recovery-tool checkout. Omit `--load`
to read only case telemetry. Choose a fresh output directory for a
load.

```bash
"$bench_python" "$workspace/outputs/right-home-recheck/boot-control.py" \
  --port "$case_port" --load "$trial_output"
```

Select the archived right-only Lab pairing in Faceclaw 9018, confirm
right Home visually, restart Faceclaw, and verify a new PRESENT ACK
and visible Home. Keep the Daily and stereo Lab pairings intact.
[Receipt](evidence/right-home-ram-recheck.json)

**Follow-up after parity.** The right-only Rev 45 application still
acknowledges PRESENT with a dark panel in the previous hardware
test. Use this working RAM image as the optical control for a
right-only Rev 45 trace of held PRESENT, nonblack framebuffer handoff,
panel scan enable, and frame commit.

## Verify the right Rev 45 scan delta and optical result

**December 6, 2026.** Right-only installation and BLE reconnect passed.
Optical Home failed at launch and after a Faceclaw process restart.
The right authenticated and acknowledged fresh PRESENTs in both
sessions. Both wear-enable requests still timed out. There was no
hardware trace of the display hook's handoff or JBD scan state, so
the optical failure remains open.

The right loader pinned the installed Rev 45 application, recovery
bootloader, case bridge, and Blackwall candidate. A raw MRAM read
starting at `0x400000` timed out before writing. The subsequent
right-only session saved and CRC-verified the 3,993,984-byte range
`[0x410000, 0x7df180)`, including the bootloader, complete installed
application, and alignment bytes around the overlay. It programmed
and read back the 192-byte overlay block before the 16-byte branch
block, then matched the post-write CRC across the entire backed-up
range and confirmed the OTA flag was clear. The case returned to
1.2.57. There was no left recovery command, case firmware write, or
NOR access. The candidate remained installed on the right.

The local bench runner at
`outputs/rev45-right-scan-hardware/apply-scan.py` checks the
image without hardware by default. The bench archive retains the
original binary, patched candidate, backup, and transport logs.
Next distinguish a held PRESENT from a handed-off frame by capturing
the real display hook result, display-on guard, and scan/commit
commands on the right. [Receipt](evidence/right-rev45-scan-fix-hardware.json)

## Observe the stock case's automatic left-temple reset

Use the stock 1.2.57 console at 1,000,000 baud and issue only the read-only
`DEA3` telemetry query. Establish both seating flags before a left-only
lift and reseat with the right kept seated. Record the raw console through
both timeout windows. Measure the elapsed time from the final stable reseat.

December 6, 2026. The right remained seated and continued returning charging
telemetry. After the final left reseat the case ran its automatic left reset
routine and logged the later error LED. The left never returned a charging
report. The case log establishes that its firmware requested reset. The
voltage on the left contacts and reset delivery to the Apollo were unmeasured.
[Receipt](evidence/left-stock-case-retry-and-reset.json)

## Verify right-only Rev 45 wear routing

December 6, 2026. The right-only overlay dispatches the authenticated,
right-role wear-enable request to the original local settings worker. The
offline replay verified both message ID lengths and a queued settings reply.
Blackwall matched 165,888 Home-region pixels on scan-enabled launch. The
reconnect lane acknowledged and handed off a fresh frame without an
observed matching panel transfer. In the explicit sleep lane both PRESENTs
were acknowledged and held.

Build against the exact previously verified Rev 45 right scan candidate from
the private bench archive. The builder checks its SHA-256 before generating
the application image.

```sh
python3 firmware/rev45-right-wear/build.py /path/to/rev45-right-scan-candidate.bin /path/to/new-candidate.bin
```

The physical check used the right-only route and a CRC-verified backup of
the resident bootloader and application. Only the 144-byte overlay block
and 16-byte hook block were written. Both verified on readback and matched
the expected CRC of the full backed-up range. Faceclaw Lab received a fresh
right wear ACK and PRESENT ACKs at launch and after process restart. The
wearer saw darkness both times. Physical display handoff and panel scan/commit
remain open. [Receipt](evidence/right-rev45-wear-routing-hardware.json)
