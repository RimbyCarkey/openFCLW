#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 4 ]]; then
    echo "usage: $0 OUTPUT TFLITE_MICRO TENSORFLOW_FRONTEND MODELS" >&2
    exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
out=$(realpath -m "$1")
tflm=$(realpath "$2")
tf=$(realpath "$3")
models=$(realpath "$4")
expected_revisions=(
    4952ab5ce4a291ec56a8e427b45756590601d4d0
    72fbba3d20f4616d7312b5e2b7f79daf6e82f2fa
    40ff33f57f8fc6ad71a75ef085abbf742495b225
)
repos=("$tflm" "$tf" "$models")
for i in "${!repos[@]}"; do
    [[ $(git -C "${repos[i]}" rev-parse HEAD) == "${expected_revisions[i]}" ]]
    git -C "${repos[i]}" diff --quiet HEAD
done

mkdir -p "$out"
python3 - "$models/models/v2/okay_nabu" "$out/wake-model.inc" <<'PY'
from hashlib import sha256
import json
from pathlib import Path
import sys

model_path = Path(sys.argv[1])
model = model_path.with_suffix(".tflite").read_bytes()
assert sha256(model).hexdigest() == "0689abe1912a95a3318a0d8cb2e67bad0cbcfe3e24dd6e050c75debddfb6f891"
settings = json.loads(model_path.with_suffix(".json").read_text())["micro"]
with Path(sys.argv[2]).open("w") as out:
    print(f"#define WAKE_TENSOR_ARENA {settings['tensor_arena_size']}", file=out)
    print(f"#define WAKE_FEATURE_STEP_MS {settings['feature_step_size']}", file=out)
    print(f"#define WAKE_SCORE_WINDOW {settings['sliding_window_size']}", file=out)
    print(f"#define WAKE_SCORE_CUTOFF {int(settings['probability_cutoff'] * 255)}", file=out)
    print("alignas(16) static const uint8_t wake_model[] = {", file=out)
    for pos in range(0, len(model), 16):
        print("    " + ", ".join(f"0x{b:02x}" for b in model[pos:pos + 16]) + ",", file=out)
    print("};", file=out)
PY

make_dir=tensorflow/lite/micro/tools/make
target=cortex-m55+nofp
(cd "$tflm" && make -f "$make_dir/Makefile" -j4 TARGET=cortex_m_generic TARGET_ARCH="$target"     BASE_GENDIR=gen-faceclaw-wake BUILD_TYPE=release \
    CORE_OPTIMIZATION_LEVEL=-Oz KERNEL_OPTIMIZATION_LEVEL=-Oz microlite)
dependencies="$tflm/$make_dir/downloads"
toolchain="$dependencies/gcc_embedded/bin/arm-none-eabi"
frontend="$tf/tensorflow/lite/experimental/microfrontend/lib"
kiss="$dependencies/kissfft"
target_flags=(-mcpu="$target" -mthumb -mfloat-abi=soft)
flags=("${target_flags[@]}" -Os -ffunction-sections -fdata-sections -DNDEBUG
       -fno-unwind-tables -fno-asynchronous-unwind-tables
       -I"$tf" -I"$tflm" -I"$kiss" -I"$dependencies/flatbuffers/include" -I"$out")
allocation=(--redefine-sym malloc=wake_frontend_alloc --redefine-sym calloc=wake_frontend_calloc
            --redefine-sym free=wake_frontend_free --redefine-sym fputs=wake_frontend_log
            --redefine-sym _impure_ptr=wake_no_console)
objects=()
for src in "$frontend"/{filterbank,filterbank_util,frontend,frontend_util,log_lut,log_scale,log_scale_util,noise_reduction,noise_reduction_util,pcan_gain_control,pcan_gain_control_util,window,window_util}.c "$kiss"/{kiss_fft,kiss_fftr}.c; do
    name=$(basename "${src%.c}")
    "$toolchain-gcc" "${flags[@]}" -DFIXED_POINT=16 -c "$src" -o "$out/$name.o"
    "$toolchain-objcopy" "${allocation[@]}" "$out/$name.o"
    objects+=("$out/$name.o")
done
for src in "$frontend"/{fft,fft_util}.cc; do
    name=$(basename "${src%.cc}")
    "$toolchain-g++" "${flags[@]}" -std=c++17 -fno-exceptions -fno-rtti         -c "$src" -o "$out/$name.o"
    "$toolchain-objcopy" "${allocation[@]}" "$out/$name.o"
    objects+=("$out/$name.o")
done
"$toolchain-g++" "${flags[@]}" -DTF_LITE_STRIP_ERROR_STRINGS -std=c++17 -fno-exceptions -fno-rtti     -c "$here/wake-word.cc" -o "$out/wake-word.o"
"$toolchain-ar" rcs "$out/libfaceclaw-wake.a" "$out/wake-word.o" "${objects[@]}"
cp "$tflm/gen-faceclaw-wake/cortex_m_generic_${target}_release_gcc/lib/libtensorflow-microlite.a" "$out/"
cp "$("$toolchain-gcc" "${target_flags[@]}" -print-libgcc-file-name)" "$out/libwake-gcc.a"
