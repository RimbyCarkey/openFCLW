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

For a GPIO-level check, pass `bias` after the output directory to
`build.sh`. Use the resulting image with the same two-phase runner.
This variant samples
GPIO2 as an input with its output driver disabled. In each cycle it
reads eight samples each with no pull, a 50 kΩ pull-up, and a 50 kΩ
pull-down, allowing settling time and verifying the pin configuration
by readback. It restores the previous pad configuration after each
cycle. The report separates high samples by the right temple's VBUS
state. Divide each high count by eight times that state's cycle count.
A level that follows the pulls shows little opposing drive at the
right receiver. It cannot distinguish a high-impedance left output
from an open path. A level that resists both pulls can be actively
driven or held by a board-level bias or fault.

Use `pull-uart` to keep UART0 receiving while alternating between no
pull on even seconds and a 50 kΩ pull-up on odd seconds. The pad
output stays disabled. The recorder discards transition artifacts
during the first two milliseconds of each epoch and counts raw high
samples, received words, and error words separately for each mode.
Use the VBUS timeline to compare stationary windows. A quiet run
under both modes cannot establish that the pull-up suppresses a burst
seen on a different run.
