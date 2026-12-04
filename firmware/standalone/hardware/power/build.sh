#!/usr/bin/env bash
set -euo pipefail
source_dir=$(cd -- "$(dirname -- "$0")" && pwd)
mkdir -- "${1:?Specify a new output directory}"
out=$(cd -- "$1" && pwd)
kind=${2:-docked}
source="$kind.c"
extra_objects=()
case "$kind" in
    docked|case-uart) defines=(-DFACECLAW_REV45_RAM_TEST) ;;
    case-uart-reply)
        source=case-uart.c
        defines=(-DFACECLAW_REV45_RAM_TEST -DFACECLAW_CASE_UART_REPLY -DFACECLAW_PHYSICAL_BATTERY -DFACECLAW_PHYSICAL_TRANSPORT)
        case "${3:-left}" in
            left) defines+=(-DFACECLAW_CASE_UART_PROBE_SIDE=0) ;;
            right) defines+=(-DFACECLAW_CASE_UART_PROBE_SIDE=1) ;;
            *) echo 'Choose left or right for the case reply probe.' >&2; exit 2 ;;
        esac
        ;;
    ambient)
        tag=${3:-21299}
        [[ $tag =~ ^[1-9][0-9]{0,4}$ ]] && ((tag <= 65535)) || {
            echo 'Ambient probe tag must be an integer from 1 to 65535.' >&2
            exit 2
        }
        defines=(-DFACECLAW_REV45_RAM_TEST "-DFACECLAW_AMBIENT_TAG=$tag")
        ;;
    codec-i2s-queued|codec-i2s-queued-long)
        source=codec.c
        defines=(-DFACECLAW_REV45_RAM_TEST -DFACECLAW_CODEC_I2S -DFACECLAW_CODEC_I2S_DMA -DFACECLAW_CODEC_I2S_QUEUED)
        if [[ $kind == codec-i2s-queued-long ]]; then defines+=(-DFACECLAW_CODEC_DMA_BLOCKS=128); fi
        ;;
    codec-i2s-dma)
        source=codec.c
        defines=(-DFACECLAW_REV45_RAM_TEST -DFACECLAW_CODEC_I2S -DFACECLAW_CODEC_I2S_DMA)
        ;;
    codec-i2s-words)
        source=codec.c
        defines=(-DFACECLAW_REV45_RAM_TEST -DFACECLAW_CODEC_I2S -DFACECLAW_CODEC_I2S_WORD_STREAM)
        ;;
    codec-i2s-untagged)
        source=codec.c
        defines=(-DFACECLAW_REV45_RAM_TEST -DFACECLAW_CODEC_I2S -DFACECLAW_CODEC_I2S_NO_CHANNEL_READ)
        ;;
    codec-i2s-16)
        source=codec.c
        defines=(-DFACECLAW_REV45_RAM_TEST -DFACECLAW_CODEC_I2S -DFACECLAW_CODEC_I2S_SHORT_SLOT)
        ;;
    codec-i2s)
        source=codec.c
        defines=(-DFACECLAW_REV45_RAM_TEST -DFACECLAW_CODEC_I2S)
        ;;
    codec) defines=(-DFACECLAW_REV45_RAM_TEST) ;;
    pdm) defines=(-DFACECLAW_REV45_RAM_TEST) ;;
    pdm-rail)
        source=pdm.c
        defines=(-DFACECLAW_REV45_RAM_TEST -DFACECLAW_PDM_SENSOR_RAIL)
        ;;
    pdm-powered)
        source=pdm.c
        defines=(-DFACECLAW_REV45_RAM_TEST -DFACECLAW_PDM_MIC_POWER)
        ;;
    pdm-right)
        source=pdm.c
        defines=(-DFACECLAW_REV45_RAM_TEST -DFACECLAW_PDM_RIGHT_LANE)
        ;;
    wake) defines=(-DFACECLAW_STIMER_WAKE_TEST) ;;
    system-wake)
        source=wake.c
        defines=(-DFACECLAW_STIMER_WAKE_TEST -DFACECLAW_SYSTEM_DEEP_SLEEP_TEST)
        ;;
    *) echo 'Unknown probe. Choose docked, case-uart, case-uart-reply, ambient, codec, codec-i2s, codec-i2s-16, codec-i2s-untagged, codec-i2s-dma, codec-i2s-queued, codec-i2s-queued-long, codec-i2s-words, pdm, pdm-rail, pdm-powered, pdm-right, wake, or system-wake.' >&2; exit 2 ;;
esac
flags=(--target=arm-none-eabi -mcpu=cortex-m55 -mthumb -mfloat-abi=soft
    -ffreestanding -fno-builtin "${defines[@]}" -Wall -Wextra -Werror -Oz)
link_flags=()
if [[ $kind == case-uart-reply ]]; then
    flags+=(-ffunction-sections -fdata-sections -I"$source_dir/../..")
    clang "${flags[@]}" -c "$source_dir/../stereo/display-physical.c" -o "$out/battery.o"
    extra_objects+=("$out/battery.o")
    link_flags+=(--gc-sections)
fi
clang "${flags[@]}" -c "$source_dir/../../startup.c" -o "$out/startup.o"
clang "${flags[@]}" -c "$source_dir/$source" -o "$out/probe.o"
ld.lld "${link_flags[@]}" -T "$source_dir/../panel/itcm.ld" -o "$out/faceclaw.elf" "$out/startup.o" "$out/probe.o" "${extra_objects[@]}"
llvm-objcopy -O binary "$out/faceclaw.elf" "$out/faceclaw.bin"
llvm-nm "$out/faceclaw.elf" > "$out/symbols.txt"
shasum -a 256 "$out/faceclaw.bin"
