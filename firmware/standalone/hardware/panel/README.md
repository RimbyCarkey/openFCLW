# JBD4010 edge-noise investigation

The wearer observed different top and bottom static in each lens. On the right temple, the static persisted while the displayed image alternated with an all-zero source plane. The RAM buffer hash matched and the Apollo controller completed all 480 rows. A controller completion does not verify the panel's stored pixels or emitted light. The height test confirmed that the border moved and the noise persisted. It did not pin down the artifact's exact physical row locations. [Black-frame check](../../../../RUNBOOK.md#215-compare-black-and-bordered-frames-on-the-right-lens) · [Height check](../../../../RUNBOOK.md#216-move-the-right-lens-border-vertically-from-ram) · [Per-eye observation](../../../../evidence/hardware-mac-neural-band-trial-007.json)

The checked-in OpenCFW reconstruction shows an initialization step the RAM driver skips. Stock visits four corner positions using the JBD4010 offset register, commits each position, then centers the display. It later applies a saved offset. The RAM driver applies a fixed center offset. Panel initialization and scanout are the leading hypothesis. The stock startup differs in other ways, including the initial full-frame transfer and mode timing. [Pinned OpenCFW startup reference](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/drivers/display/display-uled/display_driver_uled_type0_configure.c)

## Why the image can look smaller

The standalone Android lab center-crops the compositor output to 576 × 288. The right-lens RAM probe generates a separate 576 × 288 canvas locally and insets its rectangle by another 24 pixels on each side. The rectangle spans 528 × 240 pixels, half the height of the 640 × 480 transfer. The driver centers the canvas at (32, 96) without scaling and writes the outermost dashes directly into the packed transfer on rows 0–1 and 478–479. The apparent size through the optics has not been measured. [Android lab source](../android/q25-lab.patch) · [RAM probe](panel-probe.c) · [Panel placement](panel-wire.c)

Regular Faceclaw has the 288-pixel-tall stock Band layout plus Tall and Full Screen layouts that can use the full height. The size difference the wearer reported is consistent with one of the taller layouts. The RAM probe's rectangle dimensions come from its local drawing code. The OpenCFW-derived panel initialization and its effect on physical scanout are a separate question. [Faceclaw layout source](https://github.com/OWNER/PRIVATE-COMPANION/blob/da6c1662/app/ui/dashboard-settings.ts#L457-L493)

The offset sweep leaves the crop and packed pixels unchanged. A follow-up size comparison should use the same known-size pattern in the regular Faceclaw layout and standalone mode, then test a taller canvas separately from the edge-noise probe.

## Build the offset comparison

From the repository root, with the [pinned tools](../../../../TOOLCHAIN.md) on PATH:

```bash
bash firmware/standalone/hardware/panel/build-edge-probe.sh "$(mktemp -d)/edge-probe"
```

Both images alternate the same black frame and dim border as the original right-lens test. The offset-sweep build adds the four offset and commit steps before the existing center configuration. Each image includes its readback symbol listing. The expected packed-plane signatures are `84eb77cd` for black and `8e567b4d` for the border. The build has been verified off-device. Optical behavior remains untested.

For the next wearer check, run the swept image on the previously qualified right temple through the [RAM-only recovery workflow](../README.md#run-on-the-qualified-development-pair). Compare against the recorded right-lens black-phase result and use the control image if the comparison is ambiguous. Observe whether the edge artifact changes and whether it disappears when the probe finishes and powers the panel down. A photo is optional. Keep the existing physical recovery preflight and release to normal boot.

## Replay the panel write in Blackwall

Run the hardware PIO driver in Blackwall through the bounded MSPI0 fixture. It captures each row and commit. Keep the two runs sequential.

```bash
scratch="$(mktemp -d)"
python3 firmware/standalone/display-smoke.py --panel hardware-pio \
  --model-stale-edge-rows 8 --output "$scratch/control"
python3 firmware/standalone/display-smoke.py --panel hardware-pio-sweep \
  --output "$scratch/offset-sweep"
```

The `panel-pio-*.png` files show the captured bus data. The optional `hypothetical-*.png` files add separate model-only retained rows after the bus capture. The middle phase in each set is the black frame. Eight rows per edge is a visualization choice. The physical row count and location remain unknown. The [capture receipt](../../../../evidence/emulator-panel-pio-and-edge-scanout.json) records the clean transfers and offset commands.

## Locate the static with known rows

Build the right-lens RAM probe from the repository root:

```bash
bash firmware/standalone/hardware/panel/build-edge-probe.sh "$(mktemp -d)/row-markers" markers
```

The probe keeps the previous offset sweep and alternates an all-black transfer with the same dim inset border plus six centered ticks. The ticks are four panel rows high. From the border outward their widths are 72, 48, and 28 pixels on each side. The top ticks start at rows 62, 26, and 2, and the bottom ticks start at 414, 450, and 474. The expected packed-plane FNV-1a signatures are `84eb77cd` for black and `49b8910d` for the marked border. Use the RAM-only case preflight and restore normal boot after observation.

## Mark the first and last two rows

Use the same RAM-only workflow with the `outermost` build:

```bash
bash firmware/standalone/hardware/panel/build-edge-probe.sh "$(mktemp -d)/outermost" outermost
```

The reference ticks remain centered. The lit phase adds two brighter, 48-pixel dashes on rows 0–1 and two on rows 478–479. The dashes start at columns 220 and 372 on each edge. The blank phase is all black. The packed-plane signatures are `84eb77cd` for black and `91d84b0d` for the marked border.

## Show a full 640 × 480 border

```bash
bash firmware/standalone/hardware/panel/build-edge-probe.sh "$(mktemp -d)/full-border" full
```

Run `full-border.bin` on the right temple through the same RAM-only workflow. The lit phase places a four-pixel-wide border directly at the edges of the packed 640 × 480 transfer. The border uses level 4 of 15 and the interior is black. The offset sweep stays enabled. The expected report marker is `0x52504e4b` and the packed-plane signatures are `84eb77cd` for black and `1e4d614d` for the full border. Compare its apparent size with the regular Faceclaw layout and record where the static sits at the top and bottom. Seat both temples for readback and release to normal boot.

## Compare powered black with the panel off

```bash
bash firmware/standalone/hardware/panel/build-edge-probe.sh "$(mktemp -d)/black-vs-off" power
```

Run `black-vs-off.bin` on the qualified right temple through the same RAM-only workflow. A brief border cues the start of each cycle. The probe then submits an all-black frame, waits at least six seconds with the panel powered, holds the panel in reset, disables its two supply rails, and waits at least six seconds before the next cue. It starts each cycle only when both rails report inactive and restores the PMIC settings after each cycle.

Check `panel_report` for marker `0x52504e4c` and successful cleanup. The signatures are `84eb77cd` for black and `1e4d614d` for the cue. Read the three 32-bit words at `panel_power_report` for completed powered-black frames, verified supply shutdowns, and the latest off status. The status packs BUCKSTATUS above LDSWSTATUS, with the active bits covered by mask `0x040c`. Confirm both phase counters are nonzero and the active bits are clear. Seat both temples for readback and release to normal boot.

## Disable display output with the panel rails on

```bash
bash firmware/standalone/hardware/panel/build-edge-probe.sh "$(mktemp -d)/emission" emission
```

Run `black-vs-emission-off.bin` on the qualified right temple using the same RAM-only workflow. A brief green border cues each cycle. The probe submits black for six seconds with output enabled, then sends the JBD4010 display-disable command `0xa9` and commit `0x97`. The black payload stays in place for six more seconds. The next cycle starts with display-enable `0xa3` and commit. The probe keeps the reset released and checks the PMIC at the start of the enabled black phase and at both ends of the disabled phase. [Pinned OpenCFW display commands](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/drivers/display/display-uled/display_driver_uled_type0_set_offset.c#L39-L53)

Check `panel_report` for marker `0x52504e4d` and verify the black and cue signatures `84eb77cd` and `1e4d614d`. Read the four 32-bit words at `panel_emission_report` for enabled black frames, completed disabled intervals, and the latest rail status in each phase. Both counters should be nonzero, and both status words should yield `0x0404` under mask `0x040c`. These checks verify that the controller sent the commands and the PMIC reported both rails active. The wearer observation supplies the optical result.

## Send a black frame before the startup sweep

The pinned OpenCFW reconstruction starts a full-frame transfer after `0x01 0x10` and before the first offset write. It commits the offset sweep through center, runs two `0x73` sequences with delays before applying brightness, and later applies the saved offset. The RAM full-border reference first sends a frame after startup, uses one `0x73` sequence after display enable, and keeps the fixed center offset. Both paths issue `0x97` after a frame transfer. The reconstructed stock path queues the frame with MSPI DMA and waits before committing, then delays. The RAM path writes 480 addressed PIO rows before committing. [Stock startup reconstruction](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/drivers/display/display-uled/display_driver_uled_type0_configure.c#L26-L73) · [Stock frame commit reconstruction](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/drivers/display/display-uled/display_driver_uled_option_type0_frame_lower.c#L25-L50)

```bash
bash firmware/standalone/hardware/panel/build-edge-probe.sh "$(mktemp -d)/startup-black" prime
```

Run `startup-black.bin` on either qualified temple using the RAM-only workflow and check the selected route and board identity before loading. It adds one all-black transfer, a commit, and a short settling delay immediately after `0x01 0x10`. The sweep then runs with black already in the panel transfer path. The same PIO writer, fixed center, brightness settings, and black/full-border viewing phases let the wearer compare against the earlier full-border trial. Check `panel_report` for marker `0x52504e4e`. Read `panel_startup_black_report` for the startup signature `84eb77cd` and 480 transferred rows. Confirm the later black and border signatures `84eb77cd` and `1e4d614d` separately.

## Verify startup black through the normal packed canvas

The normal standalone stereo build enables the startup black transfer and offset sweep for both temples. To replay its PIO command order and normal canvas packing in Blackwall, run:

```bash
python3 firmware/standalone/display-smoke.py --panel hardware-pio-startup \
  --output "$(mktemp -d)/capture"
```

For a local bilateral RAM check, build the same driver and canvas with:

```bash
bash firmware/standalone/hardware/panel/build-edge-probe.sh "$(mktemp -d)/startup-black-canvas" prime-canvas
```

Load the same `startup-black-canvas.bin` into each qualified temple over its own case route. Leave the first lens running while starting the second. Both lenses alternate a local inset border and black. This exercises the normal panel packing path without a phone frame. The expected startup and viewing-black signatures are `84eb77cd`, with `8e567b4d` for the inset border. Verify 480 startup rows on each side, then restore normal boot.
