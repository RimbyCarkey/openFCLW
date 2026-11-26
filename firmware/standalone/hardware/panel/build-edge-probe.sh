#!/usr/bin/env bash
set -euo pipefail
panel=$(cd -- "$(dirname -- "$0")" && pwd)
firmware=$(cd -- "$panel/../.." && pwd)
output=${1:?Specify a new output directory}
case ${2:-offset} in
    offset) variants=(control offset-sweep) ;;
    markers) variants=(row-markers) ;;
    *) echo 'Choose offset or markers.' >&2; exit 2 ;;
esac
mkdir -- "$output"
flags=(--target=arm-none-eabi -mcpu=cortex-m55 -mthumb -mfloat-abi=soft
       -ffreestanding -fno-builtin -Wall -Wextra -Werror -Oz
       -I "$firmware" -DFACECLAW_REV45_RAM_TEST -DFACECLAW_PANEL_EDGE_PROBE)
if [[ ${2:-offset} == markers ]]; then flags+=(-DFACECLAW_PANEL_ROW_MARKERS); fi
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
