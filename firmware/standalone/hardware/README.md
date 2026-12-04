# Physical G2 and Q25 test bench

The current reference is the [Milestone 21.13 stereo recovery run](../../../RUNBOOK.md#2113-restore-stereo-display-after-the-right-reconnects). It used separate RAM images, forced a right disconnect, and confirmed a stereo frame after the right link restored encryption. The Q25 also blanked and restored the pattern. The next acceptance work is low-power sleep, hardware wake, and charging.

## Use this from a new Mac

Clone the private firmware and phone repos with the account that can access them. Start with [HANDOFF.md](../../../HANDOFF.md) and the [bug list](../../../BUGS.md). The files here contain the successful test's source and the Android changes. Build products, vendor firmware, raw USB traces, full phone logs, and device credentials stay local.

- **stereo/** builds the right and left RAM images and drives the latest physical test.
- **panel/** contains the qualified mode-5 panel power and transfer reference used by the build.
- [nor/](nor/README.md) reads the per-temple display calibration through the USB case with a temporary ITCM probe.
- **android/** contains the full lab patch against the private phone source and the Gradle init script for the side-by-side lab app.

The on-device stereo run was verified on the Linux bench. A [Mac replay](../../../RUNBOOK.md#2116-replay-the-stereo-pattern-on-macos) also produced a wearer-confirmed stereo pattern over wireless ADB. The scripts accept explicit serial paths and can match scan records without a host-visible MAC for macOS. Local firmware builds need Python 3.12 or newer, Git, and the LLVM 23.1.5 cross-compilation tools on PATH.

## Rebuild the physical RAM images

From the firmware repo root, place the dependency checkouts and archive in local storage:

```bash
mkdir -p build/deps
git clone https://github.com/madler/zlib.git build/deps/zlib
git -C build/deps/zlib checkout --detach 99623ef7097352da7993ba614161fd6a311e046e
curl -fL https://codeload.github.com/packetcraft-inc/stacks/tar.gz/3656312d -o build/deps/cordio.tar.gz
shasum -a 256 build/deps/cordio.tar.gz
```

The Cordio SHA-256 must be `753c3fc589aefb6e89309500fea3b739fdfbae3b1cc069806be1231407897f13`. The builder also checks it. The current build enables the JBD4010 startup black transfer and offset sweep on both sides:

```bash
bench=firmware/standalone/hardware/stereo
python3 "$bench/build.py" --output build/stereo-reference \
  --zlib-source build/deps/zlib --cordio-archive build/deps/cordio.tar.gz
python3 "$bench/verify_pattern.py" 2
```

The connected build with `--awake-touch --panel-crystal-delays` enables calibrated head-up wake and physical wear reports by default. Use `--no-head-up --no-ambient-live --imu-probe` to isolate accelerometer sampling. Local touch display and local wake probes keep their existing defaults. See [21.65](../../../RUNBOOK.md#2165-enable-head-up-wake-in-the-connected-standalone-build). The connected build uses the right light sensor and the indoor thresholds to set synchronized panel luminance. It starts at 2,400 with a provisional cap of 4,800. Use `--no-ambient-live` for fixed-gain comparisons. [Upper-range calibration](../../../RUNBOOK.md#integrate-panel-luminance-into-synchronized-auto-brightness) remains open.

Use a new output directory and an unused `--pair-index` for each physical pairing round. Android retains its bonds and an ITCM reboot discards the trial's bond. The build manifest records the selected identities, firmware commit, and freshly built image hashes.

## Rebuild the side-by-side phone lab

The current Q25 bench uses regular Faceclaw’s built-in Lab Mode. The separate APK was removed from the Q25 with its app data retained. The pinned side-by-side build remains available for reproducing older trials whose runner expects that package.

Use a disposable checkout of the private phone repo at `8daa61dc7cee3c03c54ce0a91fa02506951e7a06`. Start with [q25-lab.patch](android/q25-lab.patch). It already contains the standalone display, onboarding, input-lab helpers, and Hack 15 opt-in fixes from the successful lab tree. Keep the user's working `neural-band` checkout separate.

Use Node, a full JDK with `javac` (JDK 21 worked for the lab), Android SDK, and that checkout's normal NativeScript Android preparation. Follow the [Android toolchain notes](../../../TOOLCHAIN.md#android-input-lab) to produce the shared Kotlin AAR and app assets, then assemble with:

```bash
# Run from the disposable phone checkout's platforms/android directory.
./gradlew assembleDebug -x prepareFaceclawLlama --max-workers=1 \
  -I /absolute/path/to/faceclaw-g2-firmware/firmware/standalone/hardware/android/lab-app.gradle
```

If the app bundle is prepared with standalone webpack, preserve the generated app `package.json` as described in the toolchain notes. Verify the APK package with `aapt dump badging` before installing. It must be `com.faceclaw.app.cfwlab`. Use an arm64 build on the Q25. The test only writes the lab package's preferences and workload file.

## Prepare the physical Neural Band test

On the same disposable checkout, apply [the optional Neural Band trace patch](android/neural-band-trace.patch) after the lab patch and rebuild the side-by-side APK. Use the Q25 lab's Neural Band screen to connect the wearable through its normal phone-side path. The lab has its own app storage. If Android or the band requests pairing or account consent, have the owner complete it. Leave the band setup in regular Faceclaw available for comparison.

Capture the result locally while the wearer performs an index double tap, middle-finger hold and release, and one more double tap. Begin with the display blank. Check wake, system menu, release, and return to the prior image. For the reconnect check, watch for the ordinary connection-status transition and try the same gestures again after the band reconnects.

```bash
adb -s "$FACECLAW_Q25_SERIAL" logcat -v threadtime \
  -s 'FaceclawBandLab:I' 'FaceclawNeuralBand:I' 'FaceclawComm:I' '*:S'
```

The `FaceclawBandLab` tag marks gestures as `source=device` when they came from the band event handler and `source=fixture` when the lab injected them. A real input pass requires device-tagged gestures, corresponding display behavior, and another successful gesture after reconnect. Keep the raw connection log local. Only the trace's event type, finger index, source, and verification result belong in a receipt.

## Add first-frame replay diagnostics

Apply [the replay and Band press patch](android/q25-replay-and-band-press.patch) after the lab and Neural Band trace patches. Rebuild the shared Kotlin AAR and Android APK. The emulator uses the unmodified application ID, while the Q25 uses the side-by-side lab ID from the Gradle init script.

When the standalone app aborts an image replay window, capture the `standalone replay blocked` log alongside the firmware receipt. It reports the first image candidate's message ID, lens, required and received ACK masks, age, and replay window size. Its reason distinguishes NACK, a due deadline, and a message included because of queue order. The patch also adds a middle-finger press command to the emulator lab. [Replay commands](../../../RUNBOOK.md#2127-identify-the-unresolved-replay-message-and-exercise-press-before-hold)

## Time cold panel startup on both temples

Build a fresh stereo RAM pair with `--live-log --panel-timing --no-forced-disconnect` and use `run.sh` with `--hold`. The timing option uses the manufacturer payload in place of PMIC samples. It uses the existing 32,768 Hz system timer and requires the known crystal configuration at both ends of the measurement. No clock controls are written. The Mac scanner records the first completed cold presentation from each temple in `panel-timing.jsonl`. The same five tick counts remain available in RAM for case readback.

Add `--panel-crystal-delays` to time panel waits with the same crystal while preserving the requested wait lengths and command order. The timed wait returns an error if the resident clock configuration changes or the counter stops advancing.

The report measures power and reset setup, the black transfer through its commit, the offset sweep through centering and display enable, and the final visible frame through its commit. The total also includes initialization and settling between those phases. To convert raw ticks, multiply by 1,000 and divide by 32,768. The advertisement is sent after firmware submits the presentation ACK. Use the Q25 log for app timeouts and accepted frames. Advertisement receipt time is independent of measured panel timing.

## Trace display ACKs on the physical Q25

Use the Mac or Linux bench with the USB case, the side-by-side lab app, and wireless ADB explicitly targeting the Q25. Build a fresh RAM-only pair with `--no-forced-disconnect`. The [trial 020 analysis](../../../RUNBOOK.md#2141-trace-the-left-draw-band-ack-deadline-in-trial-020) describes the measurements to compare. The Q25 path provides Android's host-controller boundary. Capture `FaceclawBle` and `FaceclawComm` in parallel using the normal bench runner.

When full HCI logging has been enabled for the test, stream the file through the decoder. The Mac receives only trial link and display ACK metadata in the output file. Android keeps its raw capture locally. Use `shell -T` to preserve the binary stream with the Q25 root shell. The default `btsnooz` file truncates ACL data and cannot establish draw-band delivery. Full logging takes effect after restarting Android Bluetooth. Restore the previous setting and restart Bluetooth again when capture is complete. [Android HCI logging](https://source.android.com/docs/core/connect/bluetooth/verifying_debugging#debugging-with-logs)

```bash
set -o pipefail
adb -s "$FACECLAW_Q25_SERIAL" shell -T su -c '"cat /data/misc/bluetooth/logs/btsnoop_hci.log"' |
  python3 firmware/standalone/hardware/stereo/q25-ack-snoop.py "$trial" > "$trial/q25-ack-wire.jsonl"
```

The decoder timestamps events in Android Unix milliseconds. Compare each side's transfer tail and ACK to the app's log for the same message ID. A controller-bound write shows host submission to the controller. The matching return notification shows that the controller delivered the ACK to Android.

## Read controller SPI ingress from RAM

Add `--hci-read-trace` to the stereo build. The trace counts SPI read headers, bad or empty headers, post-header READY low, receive FIFO timeouts, malformed H4, and fully assembled disconnect events before handle translation. It also records the last packet and anomaly ticks and counts LE Set Advertising Data completions. The trace makes an extra READY read and stores counters in RAM. Existing read and retry decisions stay the same. The case returns the trace under `physical_session.hci_read_trace` during readback.

Use `--undock-trace` to keep PMIC VBUS and controller snapshots in RAM. To compare with diagnostic broadcasts, add `--live-log --power-status` to one build. Those two flags also enable the charger-status reads that populate the broadcasts. Capture the Q25 HCI log in both trials and use the app's bilateral authentication and frame ACKs as the reference.

## Bond the Q25 test temples one at a time

Run the physical stereo runner with `--hold --sequential-pair`. It boots the left temple from RAM, opens a single GATT connection on the Q25, and starts the normal Faceclaw authentication exchange. The helper confirms the two distinct Android consent contexts for that address once each per bond attempt. The runner requires Android to report the left bonded before it boots the right temple. After the right passes the same check, it opens the stereo lab app and keeps the case readback pending while held. Use a fresh trial identity so both contexts can be observed. The sequential option takes the place of `--auto-pair`. Existing phone bonds and the regular app's preferences are preserved.

## Trace the Band menu on the Q25

Apply [the Band menu route patch](android/q25-band-menu-route.patch) after the replay and Band press patch. Rebuild the app bundle using the [Android toolchain notes](../../../TOOLCHAIN.md#android-input-lab), then assemble the lab APK. During the live menu check, capture the native `FaceclawBandLab` and the NativeScript `JS` tags. Filter the latter for `FaceclawBandRoute`. Compare `band=queued`, the controller decision, and the shell decision for the same hold. Pair the result with the corresponding display frame and the wearer's observation. [Emulator baseline](../../../RUNBOOK.md#222-trace-the-band-menu-through-the-controller-and-shell)

## Test staging both lenses before PRESENT

Apply [the stereo staging patch](android/q25-stage-stereo-before-present.patch) to the disposable lab checkout and rebuild the shared Kotlin AAR and the APK. In the physical check, compare the first right and left `PRESENT` acknowledgments and the first successful stereo frame after any timeout. [Emulator verification and replay](../../../RUNBOOK.md#2128-stage-both-eyes-before-queueing-either-present)

## Run on the qualified development pair

Use the development pair and case from [Milestone 20](../../../RUNBOOK.md#207-development-pair-recovery-acceptance) with the already-installed custom recovery bootloader. The current bench uses case 1.2.57 and the verified `observed-00` profile. The source here does not install that bootloader.

1. Prepare the [pinned recovery checkout](https://github.com/drdaeman/g2-bootloader-patch/tree/42e27e9c999a340e8b7af406b83a52dc56fcf926), including its exact `build/case.bin`, `ramload`, `dump`, and `checksum` artifacts. [Runbook 20.3](../../../RUNBOOK.md#203-verify-the-right-recovery-bootloader-on-hardware) records the validated hashes. Toolchain versions for the recovery build differ from those for the RAM firmware.
2. Check out [WebFlasher at the verified commit](https://github.com/AM-Guru/evenRealities-webflasher/tree/2fcdb888facfe9c56672cbe2a3da741b44033c44) and have Node 22 or newer on PATH. In a Python environment, install `bleak==0.22.3`, `pyserial==3.5`, and `crc==7.1.0`. Allow Bluetooth scanning in the terminal's OS permissions. The runner validates the bridge bytes, case firmware, seating, and OTA flag before selecting a RAM boot.
3. Set `FACECLAW_RECOVERY` and `FACECLAW_WEBFLASHER` to absolute checkout paths, `FACECLAW_CASE_PORT` to the actual case serial device, and `FACECLAW_Q25_SERIAL` to the Q25 identifier from `adb devices -l`. Start `bash "$bench/run.sh" build/<new-output>`. Keep the host awake.
4. When the lab app opens, accept the Android dialogs for the two temporary identities in the build manifest. In a second terminal with the Q25 variable set, run `python3 "$bench/drive.py" build/<new-output>`. It sends the new pattern only after the right disconnect, reconnect, and authentication ACK. Ask the wearer to confirm the pattern in both lenses before proceeding.
5. Optionally run `python3 "$bench/blank_wake.py" build/<new-output>` after the visual confirmation. For multiple checks in one RAM session, start the runner with `bash "$bench/run.sh" build/<new-output> --hold`. This keeps the active test session open while the wearer checks the lenses and input. When finished, seat both temples and create `viewer.done` in the output directory. The runner reads back both RAM reports, releases default boot, and reopens regular Faceclaw. Without `--hold`, the viewing window is 275 seconds. Keep logs and raw case transactions local and track summarized evidence in the repo.

Add `--auto-pair` to start a temporary pairing listener on the physical Q25. The Mac validates the RAM trial manifest, builds the listener with Android SDK Platform 35 and Build Tools 36.0.0, and starts it under the phone's ADB shell. Set `ANDROID_HOME` if the SDK is outside the default macOS location and use JDK 17 or later. The Q25 already grants the shell the Bluetooth permissions this uses. The listener matches both complete trial addresses and accepts only consent-only requests while the peer is bonding. Android handles the bond and the Faceclaw lab app handles the connection. The listener logs confirmation and bond-state changes by side, stops after four minutes or when the bench session ends, and removes its temporary DEX archive. If startup fails, use the normal Android prompts.

No firmware needs to be flashed for this test. Image readback hashes for the archived source were compared with both already-qualified RAM images. The generalized runner was checked without repeating the previous hardware test.

### Queue a RAM bench session

Build each trial in a fresh directory with a unique pair index, live power status and the undock trace. Then run:

```bash
python3 "$bench/session.py" --cycles 2 --readback build/<held-trial> build/<next-trial>
```

Seat both temples before using `--readback`. Pass more prebuilt trial directories to queue further runs. The session starts the existing runner with auto-pairing, waits for two distinct samples per temple at each VBUS stage, and sends a fresh pattern at baseline, after undock, and after redock. It keeps the Mac logs running during the 30-second undock observation. If a physical step is complete and the stream cannot confirm both sides, create the named `.confirm` file in that trial directory. Confirming seating authorizes the queued readback before moving to the next image. The final trial remains held. Review `session.json` for per-stage power evidence, pairing state, and frame ACKs. Raw captures and runner logs stay local.

### Capture live temple diagnostics on the Mac

Add `--no-forced-disconnect` to the build when comparing docked and undocked link or frame behavior without the intentional right-link drop. The manifest records `forced_right_disconnect: false`. The deliberate reconnect test and its `drive.py` trigger still use the default build. For an undocked frame in the no-drop build, send a fresh `burst 2 2` using the lab workload file and check both frame acknowledgments.

Add `--live-log` and an unused `--pair-index` to the stereo build command. Run the same case and Q25 sequence with `--hold`. Each RAM image starts a non-connectable diagnostic broadcast after its first display ACK. The Mac scanner writes `temple-live.jsonl` beside `q25-session.log`. Follow both logs while the trial runs. Each diagnostic record includes the side, firmware tick, error byte, link and disconnect counters, completed presents, a cutoff flag, and the Mac receipt time. The broadcast carries neither user content nor bond data.

The opt-in image temporarily uses its legacy advertising set for diagnostics and restores normal pairing advertisements on link loss while the firmware is still running. The default cutoff is 340 firmware ticks. Add `--run-ticks 720` for an approximately 31-minute run at the measured bench rate. A repeated advertisement after the last new tick may be controller-cached, so use the last distinct sample and the Q25 link events when comparing times. Keep the raw captures local.

For the dock check, also pass `--power-status`. Once both sides are streaming, record readings with the temples docked, undocked, and redocked. Wait for multiple samples at each position. The capture adds read-only nPM1300 VBUS, charge-state, and charger-error readings. VBUS and charger state are separate readings, and this path does not supply a battery percentage to the Q25. The stock hardware reference maps VBUS detection to the case path and the touch controller's proximity channel to wear detection. [OpenCFW G2 hardware notes](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/55c7582ed30d8770813e9d4b0f448996143e29ca/docs/hardware/g2-glasses.md) · [Nordic charger reference](https://docs.nordicsemi.com/r/bundle/ps_npm1300/page/chapters/charger.html)

Add `--undock-trace` with `--power-status` to sample `EVENTSVBUSIN0SET` and `VBUSINSTATUS` every four firmware Cordio ticks. This reads the event latches without clearing them. The capture adds the controller READY pin, whether an H4 packet is buffered, transport state, phone handle, packet count, and last HCI event. It publishes VBUS changes as soon as the advertising command can be sent. The RAM report preserves the first fresh removal event or VBUS falling edge and the last sample, so the case can recover those details if the live stream stops. An event bit already set in the docked baseline is historical. A missing edge record leaves the transition unobserved. [Nordic PMIC event registers](https://docs.nordicsemi.com/r/bundle/ps_npm1300/page/chapters/core_components/ctrl_reg/doc/main-registers.html)
