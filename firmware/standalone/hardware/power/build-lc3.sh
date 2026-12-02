#!/usr/bin/env bash
set -euo pipefail
source_dir=$(cd -- "$(dirname -- "$0")" && pwd)
newlib=$(realpath "${2:?Provide an ARM newlib sysroot}")
lc3=$(realpath "${3:?Provide the pinned liblc3 source checkout}")
expected=96a3af0beb5487aca3b98a4b992a539a1f6d80d1
test "$(git -C "$lc3" rev-parse HEAD)" = "$expected"
test -z "$(git -C "$lc3" status --porcelain --untracked-files=no)"
mkdir -- "${1:?Specify a new output directory}"
out=$(cd -- "$1" && pwd)

flags=(--target=arm-none-eabi -mcpu=cortex-m55 -mthumb -mfloat-abi=softfp
    -mfpu=fpv5-sp-d16 -ffreestanding -fno-math-errno -ffunction-sections -fdata-sections
    -isystem "$newlib/include" -I "$lc3/include" -O2)
clang "${flags[@]}" -DFACECLAW_REV45_RAM_TEST -c "$source_dir/../../startup.c" -o "$out/startup.o"
probe_flags=(-Wall -Wextra -Werror)
case "${4:-synthetic}" in
    synthetic) ;;
    codec|codec-queued|codec-queued-long)
        probe_flags+=(-DFACECLAW_CODEC_I2S -DFACECLAW_CODEC_I2S_DMA -DFACECLAW_CODEC_I2S_LC3)
        if [[ $4 == codec-queued* ]]; then probe_flags+=(-DFACECLAW_CODEC_I2S_QUEUED); fi
        if [[ $4 == codec-queued-long ]]; then
            probe_flags+=(-DFACECLAW_CODEC_DMA_BLOCKS=128 -DFACECLAW_CODEC_LC3_CONTINUOUS)
        fi
        clang "${flags[@]}" "${probe_flags[@]}" -c "$source_dir/codec.c" -o "$out/codec.o"
        ;;
    *) echo 'Choose synthetic, codec, codec-queued, or codec-queued-long' >&2; exit 2 ;;
esac
clang "${flags[@]}" "${probe_flags[@]}" -c "$source_dir/lc3.c" -o "$out/probe.o"
for source in "$lc3"/src/*.c; do
    clang "${flags[@]}" -DLC3_PLUS=0 -DLC3_PLUS_HR=0 -c "$source" -o "$out/${source##*/}.o"
done
sed 's/0x2007c000, LENGTH = 3K/0x2007a000, LENGTH = 11K/' "$source_dir/../panel/itcm.ld" > "$out/itcm.ld"
libs="$newlib/lib/thumb/v8-m.main+fp/softfp"
ld.lld --gc-sections -T "$out/itcm.ld" -o "$out/faceclaw.elf" "$out"/*.o "$libs/libm.a" "$libs/libc.a"
llvm-objcopy -O binary "$out/faceclaw.elf" "$out/faceclaw.bin"
llvm-nm "$out/faceclaw.elf" > "$out/symbols.txt"
sha256sum "$out/faceclaw.bin"
