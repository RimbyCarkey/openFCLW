#!/usr/bin/env bash
# Build only. This image can be started at 0x1000 by the recovery loader.
set -euo pipefail
if [[ $# != 1 ]]; then
    printf 'Usage: %s OUTPUT_DIRECTORY\n' "$0" >&2
    exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
mkdir -- "$1"
out=$(realpath -- "$1")
# Use the report and stack region qualified by the prior right-temple ITCM test.
sed -e 's/0x00438000, LENGTH = 0x3c0000/0x1000, LENGTH = 0x3f000/' \
    -e 's/0x20080000, LENGTH = 8K/0x2007c000, LENGTH = 3K/' \
    "$here/application.ld" > "$out/itcm.ld"
objects=()
for file in startup rev45-ram-test rev45-scene flat-scene scene-session; do
    abi=soft
    if [[ $file == rev45-scene ]]; then abi=softfp; fi
    clang --target=arm-none-eabi -mcpu=cortex-m55 -mthumb -mfloat-abi="$abi" \
        -ffreestanding -fno-builtin -fstack-usage -ffp-contract=off \
        -Wall -Wextra -Werror -Oz -DFACECLAW_REV45_RAM_TEST \
        -c "$here/$file.c" -o "$out/$file.o"
    objects+=("$out/$file.o")
done
ld.lld -T "$out/itcm.ld" -Map "$out/faceclaw.map" -o "$out/faceclaw.elf" "${objects[@]}"
llvm-objcopy -O binary "$out/faceclaw.elf" "$out/faceclaw.bin"
llvm-nm "$out/faceclaw.elf" | rg ' (rev45_report|reset_handler|fault_handler)$'
sha256sum "$out/faceclaw.bin"
