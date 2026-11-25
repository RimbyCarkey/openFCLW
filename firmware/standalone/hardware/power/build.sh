#!/usr/bin/env bash
set -euo pipefail
source_dir=$(cd -- "$(dirname -- "$0")" && pwd)
mkdir -- "${1:?Specify a new output directory}"
out=$(cd -- "$1" && pwd)
kind=${2:-docked}
case "$kind" in
    docked) define=FACECLAW_REV45_RAM_TEST ;;
    wake) define=FACECLAW_STIMER_WAKE_TEST ;;
    *) echo 'Unknown probe. Choose docked or wake.' >&2; exit 2 ;;
esac
flags=(--target=arm-none-eabi -mcpu=cortex-m55 -mthumb -mfloat-abi=soft
    -ffreestanding -fno-builtin -D"$define" -Wall -Wextra -Werror -Oz)
clang "${flags[@]}" -c "$source_dir/../../startup.c" -o "$out/startup.o"
clang "${flags[@]}" -c "$source_dir/$kind.c" -o "$out/probe.o"
ld.lld -T "$source_dir/../panel/itcm.ld" -o "$out/faceclaw.elf" "$out/startup.o" "$out/probe.o"
llvm-objcopy -O binary "$out/faceclaw.elf" "$out/faceclaw.bin"
llvm-nm "$out/faceclaw.elf" > "$out/symbols.txt"
shasum -a 256 "$out/faceclaw.bin"
