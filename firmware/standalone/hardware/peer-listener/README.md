# Retained right-temple UART0 recorder

The right probe listens on GPIO2 and stores the last 128 UART0 words and
their crystal-clock timestamps in retained SRAM. It also records total
words, UART error words, elapsed ticks, and right PMIC VBUS samples so
a readback can show whether the recorder was running out of the case. The first undock and
first subsequent reseat have timestamps at the PMIC sample cadence.
The per-second timeline preserves word counts and VBUS sample counts
for the entire capture, including after the raw ring rolls over.
It uses only the existing PMIC watchdog feed and VBUS status read.
The left stays on its installed firmware.

Build with `bash build.sh /absolute/path/to/new-image-directory`. The
runner uses the recovery checkout and environment described in the
[NOR probe guide](../nor/README.md). Supply the right installed image
and both independently recorded SHA-256 digests. Create an empty run
directory first. From the recovery checkout, run:

```bash
python /absolute/path/to/peer-listener/run.py boot IMAGE_DIR RUN_DIR \
  --sha256 IMAGE_SHA --installed-image RIGHT_DAILY_BIN \
  --installed-sha256 RIGHT_DAILY_SHA --bench-lock BENCH_LOCK
```

Undock within three minutes of boot, perform the stimulus, and reseat.
Run the same command with `readback` in place of `boot`. A matching
challenge and stage 2 or 3 establish that the probe ran. Require
`undocked_samples > 0` for an out-of-case capture. The readback restores
the installed right application and saves the raw words in
`RUN_DIR/result.json`. Stage 3 ends capture at 180 seconds and leaves
the normal watchdog feed active until readback. No flash write is
required. The probe itself emits no UART0 frames, and a quiet capture
does not establish the left temple's boot state.
