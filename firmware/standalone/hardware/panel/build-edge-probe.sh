#!/usr/bin/env bash
set -euo pipefail
panel=$(cd -- "$(dirname -- "$0")" && pwd)
firmware=$(cd -- "$panel/../.." && pwd)
output=${1:?Specify a new output directory}
case ${2:-offset} in
    offset) variants=(control offset-sweep) ;;
    markers) variants=(row-markers) ;;
    outermost) variants=(outermost-markers) ;;
    full) variants=(full-border) ;;
    power) variants=(black-vs-off) ;;
    emission) variants=(black-vs-emission-off) ;;
    prime) variants=(startup-black) ;;
    prime-canvas) variants=(startup-black-canvas) ;;
    *) echo 'Choose offset, markers, outermost, full, power, emission, prime, or prime-canvas.' >&2; exit 2 ;;
esac
mkdir -- "$output"
flags=(--target=arm-none-eabi -mcpu=cortex-m55 -mthumb -mfloat-abi=soft
       -ffreestanding -fno-builtin -Wall -Wextra -Werror -Oz
       -I "$firmware" -DFACECLAW_REV45_RAM_TEST -DFACECLAW_PANEL_EDGE_PROBE)
case ${2:-offset} in
    markers) flags+=(-DFACECLAW_PANEL_ROW_MARKERS) ;;
    outermost) flags+=(-DFACECLAW_PANEL_ROW_MARKERS -DFACECLAW_PANEL_OUTERMOST_MARKERS) ;;
    full) flags+=(-DFACECLAW_PANEL_FULL_BORDER) ;;
    power) flags+=(-DFACECLAW_PANEL_FULL_BORDER -DFACECLAW_PANEL_POWER_COMPARE) ;;
    emission) flags+=(-DFACECLAW_PANEL_FULL_BORDER -DFACECLAW_PANEL_EMISSION_COMPARE) ;;
    prime) flags+=(-DFACECLAW_PANEL_FULL_BORDER -DFACECLAW_PANEL_STARTUP_BLACK) ;;
    prime-canvas) flags+=(-DFACECLAW_PANEL_STARTUP_BLACK) ;;
esac
clang "${flags[@]}" -c "$firmware/startup.c" -o "$output/startup.o"
clang "${flags[@]}" -c "$panel/panel-probe.c" -o "$output/probe.o"
for variant in "${variants[@]}"; do
    define=()
    if [[ $variant != control ]]; then define=(-DFACECLAW_PANEL_OFFSET_SWEEP); fi
    clang "${flags[@]}" "${define[@]}" -c "$panel/panel-wire.c" -o "$output/$variant.o"
    ld.lld -T "$panel/itcm.ld" -o "$output/$variant.elf" \
        "$output/startup.o" "$output/probe.o" "$output/$variant.o"
    llvm-objcopy -O binary "$output/$variant.elf" "$output/$variant.bin"
    llvm-nm "$output/$variant.elf" > "$output/$variant.symbols"
    shasum -a 256 "$output/$variant.bin"
done
