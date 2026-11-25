# Emulator and build inputs

Keep scripts, test fixtures, dependency pins, notes, and small verification receipts in this repository. Before adding third-party files, check their redistribution terms. Keep device backups and credentials local. Keep Even firmware bundles, extracted stock binaries, and generated memory dumps in local storage.

| Dependency | Pin |
| --- | --- |
| LLVM tools on PATH | Clang, LLD, llvm-objcopy, and llvm-nm `23.1.5` |
| [Blackwall](https://github.com/hmmhmmhm/blackwall) | `0f6c94fbbb7681b48faecfa8566e692f874e8dd4` |
| [Renode Linux x86-64 portable](https://github.com/renode/renode/releases/tag/v1.17.0) | `1.17.0`. Archive SHA-256 `4ba7c68b59e2447f188ef4b4b112fcccd2802582c460beedceb63b84e5605a5f`. |
| [AmbiqSuite](https://contentportal.ambiq.com/en/apollo510b) | `5.2.0` selected for future Apollo510B peripheral work. The current startup image has no SDK dependency. |

The boot milestone needs only the Blackwall board model and Renode. From a clone of this repo with LLVM and Python on PATH, the following prepares local dependencies and runs the smoke test:

```bash
set -e
mkdir -p build/tools
git clone https://github.com/hmmhmmhm/blackwall.git build/tools/blackwall
git -C build/tools/blackwall checkout --detach 0f6c94fbbb7681b48faecfa8566e692f874e8dd4
curl -fL https://github.com/renode/renode/releases/download/v1.17.0/renode-1.17.0.linux-portable.tar.gz -o build/tools/renode.tar.gz
printf '%s\n' '4ba7c68b59e2447f188ef4b4b112fcccd2802582c460beedceb63b84e5605a5f  build/tools/renode.tar.gz' | sha256sum -c -
mkdir -p build/tools/renode
tar -xzf build/tools/renode.tar.gz -C build/tools/renode --strip-components=1
python3 firmware/standalone/smoke.py \
  --blackwall build/tools/blackwall \
  --renode build/tools/renode/renode \
  --output "$(mktemp -d build/boot.XXXXXX)/evidence"
```

For an existing setup, pass the paths to your installed Blackwall and Renode. Keep the checked-in receipt as the initial known-good reference. [Smoke test and input parity matrix](firmware/standalone/README.md)


## Android input lab

Use the private phone pin and the read-only Android API 37 AVD from [the runbook](RUNBOOK.md#7-real-android-app-prelude-and-reconnect-against-both-virtual-temples). Apply the lab patches in runbook order. Platform source changes require the normal NativeScript prepare step. Changes under the shared Kotlin tree require a fresh AAR and APK. The Neural Band display fixture changes Android platform sources only and can reuse the AAR from the preceding Wear fixture. On the build workstation, use a JDK that includes javac and can build both Gradle projects. The JDK 17 under the PrismLauncher Java runtime directory passed on this workstation.

From the disposable phone checkout, run the following with Android SDK tools on PATH. The existing prepared Android platform, SSH AAR and llama libraries can be reused.

```bash
node scripts/kotlin-build.cjs android debug
cd platforms/android
./gradlew assembleDebug -x prepareFaceclawLlama --max-workers=2 --offline
```

For the GPIO fixture, the transport runner uses the reusable IOM5 report peer from the pinned Blackwall tools alongside its stock board model. The live dual-temple run also needs pinned zlib and the Android AVD's localhost Netsim HCI port. The Wear and phone keyboard fixtures use Tesseract on PATH to read the Calculator results on both temple captures. The mixed microphone and phone voice fixtures use host liblc3 to encode a deterministic tone. The platform-only mixed-microphone patch can reuse the shared Kotlin AAR. The voice fixture additionally uses Tesseract and a temporary loopback transcription server. The R1 and HID accessories use a separate localhost Netsim controller and Bumble `0.0.226`. The R1 run reuses the mixed-microphone lab APK. The HID lab patch changes TypeScript and reuses that APK's native AAR and platform sources. In the prepared disposable phone checkout, `node_modules/.bin/nativescript-webpack build --env.android --env.appPath=app` rebuilds the app bundle. If building directly with webpack, save and restore the prepared app's `platforms/android/app/src/main/assets/app/package.json` because the bundle step cleans the assets directory. Keep the generated source manifest free of a `package` attribute and verify that the assembled APK's ID is `com.faceclaw.app` before installing on the disposable emulator. Keep APKs, image binaries and full logs in local output directories.

## Physical G2 bench

See the [physical bench guide](firmware/standalone/hardware/README.md) for a fresh Mac or Linux checkout, exact physical build pins, and the separate Q25 lab app.
