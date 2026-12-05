#!/usr/bin/env bash
set -euo pipefail
source_dir=$(cd -- "$(dirname -- "$0")" && pwd)
mkdir -- "${1:?Specify a new output directory}"
out=$(cd -- "$1" && pwd)
flags=(--target=arm-none-eabi -mcpu=cortex-m55 -mthumb -mfloat-abi=soft
    -ffreestanding -fno-builtin -Wall -Wextra -Werror -Oz -DFACECLAW_REV45_RAM_TEST)
case ${2:-id} in
    id) ;;
    left) flags+=(-DOPENFCLW_NOR_CALIBRATION -DOPENFCLW_NOR_RIGHT=0) ;;
    right) flags+=(-DOPENFCLW_NOR_CALIBRATION -DOPENFCLW_NOR_RIGHT=1) ;;
    right-imu) flags+=(-DOPENFCLW_NOR_CALIBRATION -DOPENFCLW_NOR_RIGHT=1 -DOPENFCLW_NOR_IMU) ;;
    *) echo 'Choose id, left, right or right-imu.' >&2; exit 2 ;;
esac
clang "${flags[@]}" -c "$source_dir/../../startup.c" -o "$out/startup.o"
clang "${flags[@]}" -c "$source_dir/identify.c" -o "$out/probe.o"
ld.lld -T "$source_dir/../panel/itcm.ld" -o "$out/faceclaw.elf" "$out/startup.o" "$out/probe.o"
llvm-objcopy -O binary "$out/faceclaw.elf" "$out/faceclaw.bin"
llvm-nm "$out/faceclaw.elf" > "$out/symbols.txt"
shasum -a 256 "$out/faceclaw.bin"
