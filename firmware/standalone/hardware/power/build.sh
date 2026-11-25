#!/usr/bin/env bash
set -euo pipefail
source_dir=$(cd -- "$(dirname -- "$0")" && pwd)
mkdir -- "${1:?Specify a new output directory}"
out=$(cd -- "$1" && pwd)
flags=(--target=arm-none-eabi -mcpu=cortex-m55 -mthumb -mfloat-abi=soft
    -ffreestanding -fno-builtin -DFACECLAW_REV45_RAM_TEST -Wall -Wextra -Werror -Oz)
clang "${flags[@]}" -c "$source_dir/../../startup.c" -o "$out/startup.o"
clang "${flags[@]}" -c "$source_dir/docked.c" -o "$out/docked.o"
ld.lld -T "$source_dir/../panel/itcm.ld" -o "$out/faceclaw.elf" "$out/startup.o" "$out/docked.o"
llvm-objcopy -O binary "$out/faceclaw.elf" "$out/faceclaw.bin"
llvm-nm "$out/faceclaw.elf" > "$out/symbols.txt"
shasum -a 256 "$out/faceclaw.bin"
