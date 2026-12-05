#!/usr/bin/env bash
set -euo pipefail
source_dir=$(cd -- "$(dirname -- "$0")" && pwd)
mkdir -- "${1:?Specify a new output directory}"
out=$(cd -- "$1" && pwd)
flags=(--target=arm-none-eabi -mcpu=cortex-m55 -mthumb -mfloat-abi=soft
    -ffreestanding -fno-builtin -ffunction-sections -fdata-sections
    -Wall -Wextra -Werror -Oz -DFACECLAW_REV45_RAM_TEST)
case ${2:-listen} in
    listen) ;;
    bias) flags+=(-DPEER_PAD_BIAS) ;;
    pull-uart) flags+=(-DPEER_UART_PULL) ;;
    *) echo 'Choose listen, bias, or pull-uart.'  >&2; exit 2 ;;
esac
clang "${flags[@]}" -c "$source_dir/../../startup.c" -o "$out/startup.o"
clang "${flags[@]}" -Wno-unused-function -c "$source_dir/probe.c" -o "$out/probe.o"
ld.lld --gc-sections -T "$source_dir/../panel/itcm.ld" -o "$out/faceclaw.elf" "$out/startup.o" "$out/probe.o"
llvm-objcopy -O binary "$out/faceclaw.elf" "$out/faceclaw.bin"
llvm-nm "$out/faceclaw.elf" > "$out/symbols.txt"
sha256sum "$out/faceclaw.bin"
