# Read G2 display calibration through the USB case

This temporary ITCM application uses the Apollo510 pads for the MX25U25643G.
It identifies the chip twice with RDID (9Fh). Calibration builds then use
READ4B (13h) only in the factory and sysenv partitions. The report contains
the factory panel-ratio selector, saved X/Y display offset, and the selected
eye's saved reduction. The right report also includes the factory light sensor
multiplier, the learned light scale when present, and the validation result
for the stored IMU calibration.
FlashDB headers and matching payloads stay in scratch RAM and are never
returned to the host. The probe restores the pad configuration when done.

The layout follows openCFW v2.2.6.10 at
[6ef58eb](https://github.com/kalanihelekunihi/evenRealities-openCFW/tree/6ef58ebfabe35e8bcdb8009bdf503324093dc353)
and its pinned [FlashDB 714d615](https://github.com/armink/FlashDB/tree/714d6159e7e6afb267a3953756abca445c350e61).
The probe requires one committed, CRC-validated record of each expected version
on the selected temple. It rejects conflicting or malformed candidates.

Run the build from the firmware repo root with `id`, `left`, or `right`.

```bash
bash firmware/standalone/hardware/nor/build.sh build/nor-right right
```

Use the pins and recovery-tool setup in the [bench guide](../README.md).
Set `FACECLAW_CASE_PORT` and `FACECLAW_WEBFLASHER` and include the firmware
`hardware/stereo` directory, recovery `tools`, and WebFlasher `scripts` in
`PYTHONPATH`. Run the following from the recovery-tool checkout with absolute
paths. Keep both temples seated. The reader requires case firmware 1.2.57, the pinned recovery bootloader
already installed, and a clear update flag. It checks the supported left or
right G2 board ID. If the running firmware did not leave the board ID in RAM,
supply `--installed-image` and its recorded `--installed-sha256` from a verified
build for that G2 temple. The runner checks the installed prefix against the
reference and compares the prefix checksum before and after the operation.

```bash
python /path/to/firmware/standalone/hardware/nor/run.py right --calibration \
  --build /path/to/build/nor-right --sha256 BUILD_SHA \
  --output /path/to/new-run \
  --bench-lock /path/to/build/module-console/bench.lock
```

Use `left` for both build and run on the left temple. If the case bridge
closes the route before readback, add `--reset-before-readback`. This uses
the normal case reset on both seated temples. The runner inserts a unique challenge into each RAM boot and requires that
same value in the report after reset, even when the saved calibration is identical. For a chip-ID-only
control, build `id` and omit `--calibration`. A physical pass requires the
matching JEDEC ID, a fresh complete report, both validated settings fields,
the installed application checksum preserved, and confirmed release to normal
boot. A restored case console alone does not verify temple boot.

Each successful report includes that temple's calculated panel luminance
ceiling. Use the two reports as per-device inputs when building a calibrated
brightness candidate. Other board IDs, case firmware, and recovery bootloaders
need their own validation. This reader does not install a recovery bootloader.

For the docked right IMU check, build with `right-imu` and add `--live-imu`
to the right-side run. It checks the ICM-45608 identity, samples acceleration
eight times through IOM4, and verifies restoration of the original sensor
settings. This measures the stationary sensor path. A worn movement test is
needed to verify the wake classifier.

For a compatible pair with a verified bilateral receipt, the stereo builder
can use the saved offsets, right light-sensor multiplier, and per-eye
luminance ceilings in a RAM build with
`--ambient-live --ambient-indoor-curve --factory-display-calibration PATH`. The learned user scale and IMU coefficients are diagnostic
only in this build.
