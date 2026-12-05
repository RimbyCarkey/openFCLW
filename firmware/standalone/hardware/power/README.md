# Physical power probes

Use the [qualified hardware bench](../README.md#run-on-the-qualified-development-pair). Keep both temples seated for the docked baseline. This probe reads PMIC status through IOM7. It writes the PMIC register address to perform each read and sends no configuration value. It loads into ITCM for one boot.

```bash
# Run from the firmware repo root.
bench="$PWD/firmware/standalone/hardware/power"
out="$PWD/build/docked-charging"
mkdir -p "$PWD/build"
bash "$bench/build.sh" "$out"
```

Use the SHA-256 printed by the build. The case session uses the same Python packages and case environment variables as the stereo bench. From the pinned recovery checkout, add its tools and WebFlasher scripts to the Python path. Read each temple separately:

```bash
export PYTHONPATH="$PWD/tools:$FACECLAW_WEBFLASHER/scripts${PYTHONPATH:+:$PYTHONPATH}"
python3 "$bench/run.py" "$out" right --image-sha256 <SHA-256>
```

Let the case settle before repeating with `left`. Keep the raw case traces local. The [reference receipt](../../../../evidence/hardware-npm1300-docked-baseline.json) includes the verified sample bytes. The time series can show brief changes during case recovery. Use stable samples when comparing docked and undocked readings. Neither VBUS presence nor the charger state is a battery percentage.

## Normal sleep and timer wake

With both temples seated, build the isolated timer probe with the same toolchain. The probe uses the 32,768 Hz crystal selected by recovery on the qualified pair. It records two returns from normal CPU sleep and requires the timer compare interrupt and elapsed tick count to agree. It leaves power domains and PMIC settings alone.

```bash
bash "$bench/build.sh" "$out" wake
python3 "$bench/run.py" "$out" right --probe wake --image-sha256 <SHA-256>
```

Use a fresh output directory. Let the case settle before repeating with `left`. The [validated receipt](../../../../evidence/hardware-stimer-normal-sleep.json) records the accepted timer and the per-temple wake counts.

## Quick right-temple battery capture

Start with the case plugged in and the right temple off its contacts. Run the
tool with Python and pyserial, using the case device path if it differs from
the default.

```bash
python firmware/standalone/hardware/power/read-right-battery.py
```

Wait for **Ready**, seat the right temple once, and lift it when prompted.
The capture ends at the first fresh right-temple battery report or three
seconds after the case detects contact. The tool uses the normal case
console and only sends the read-only `DEA3` query. A case battery percentage,
left response, or right contact indication alone yields no right battery
reading. The offline fixture covered fragmented replies, immediate exit,
missing replies, and an already-seated temple. Live battery readback is open.
