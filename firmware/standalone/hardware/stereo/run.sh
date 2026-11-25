#!/usr/bin/env bash
# Use the pinned recovery tool and lab app. Only RAM programs are loaded.
set -euo pipefail
scripts=$(cd -- "$(dirname -- "$0")" && pwd)
probe=$(cd -- "${1:?Supply the build output directory}" && pwd)
hold=0
auto_pair=0
for option in "${@:2}"; do
    case "$option" in
        --hold) hold=1 ;;
        --auto-pair) auto_pair=1 ;;
        *) echo "Usage: $0 OUTPUT [--hold] [--auto-pair]" >&2; exit 2 ;;
    esac
done
: "${FACECLAW_RECOVERY:?Set the pinned recovery checkout path}"
: "${FACECLAW_WEBFLASHER:?Set the pinned WebFlasher checkout path}"
: "${FACECLAW_CASE_PORT:?Set the USB case serial device}"
: "${FACECLAW_Q25_SERIAL:?Set the Q25 adb serial}"
export FACECLAW_WEBFLASHER=$(cd -- "$FACECLAW_WEBFLASHER" && pwd)
cd -- "$FACECLAW_RECOVERY"
q25=(adb -s "$FACECLAW_Q25_SERIAL")
test -f "$probe/manifest.json"
test ! -e "$probe/phase"
lab=com.faceclaw.app.cfwlab
regular=com.faceclaw.app
export PYTHONDONTWRITEBYTECODE=1
export PYTHONPATH="$PWD/tools:$FACECLAW_WEBFLASHER/scripts${PYTHONPATH:+:$PYTHONPATH}"

"${q25[@]}" shell pm path "$lab" | grep -q '^package:'
if ((auto_pair)) && ! python3 "$scripts/pair-q25.py" "$probe" --prepare; then
    echo 'Q25 pairing helper did not build. Use normal Android pairing prompts.' >&2
fi
python3 "$scripts/scan.py" "$probe" &
scan_pid=$!
log_pid=
pair_pid=
lab_started=false
cleanup() {
    touch "$probe/scanner.done"
    if [[ -n $pair_pid ]]; then
        wait "$pair_pid" || true
    fi
    if [[ -n $log_pid ]]; then
        kill "$log_pid" 2>/dev/null || true
        wait "$log_pid" 2>/dev/null || true
    fi
    if $lab_started; then
        "${q25[@]}" shell am force-stop "$lab"
        "${q25[@]}" shell am start -n "$regular/com.tns.NativeScriptActivity"
    fi
    wait "$scan_pid" || true
}
trap cleanup EXIT
for attempt in {1..30}; do
    [[ ! -f "$probe/scanner.ready" ]] || break
    kill -0 "$scan_pid"
    sleep 0.2
done
test -f "$probe/scanner.ready"
echo boot > "$probe/phase"
python3 "$scripts/hardware.py" "$probe/right"
sleep 8
python3 "$scripts/hardware.py" "$probe/left"
for attempt in {1..16}; do
    [[ ! -f "$probe/overlap.json" ]] || break
    sleep 1
done
if [[ -f "$probe/overlap.json" ]]; then
    python3 "$scripts/prepare-q25.py" "$probe"
    "${q25[@]}" shell am force-stop "$regular"
    lab_started=true
    "${q25[@]}" logcat -v time -T 1 FaceclawComm:I FaceclawDeviceInfo:I FaceclawBle:I BluetoothRemoteDevices:I AndroidRuntime:E '*:S' > "$probe/q25-session.log" &
    log_pid=$!
    if ((auto_pair)) && [[ -f "$probe/pair-trial.jar" ]]; then
        python3 "$scripts/pair-q25.py" "$probe" > "$probe/pairing-helper.log" 2>&1 &
        pair_pid=$!
        for attempt in {1..30}; do
            [[ -f "$probe/pairing.ready" ]] && break
            kill -0 "$pair_pid" 2>/dev/null || break
            sleep 0.2
        done
        if [[ ! -f "$probe/pairing.ready" ]]; then
            echo 'Q25 pairing helper did not start. Use normal Android pairing prompts.' >&2
        fi
    fi
    "${q25[@]}" shell am start -n "$lab/com.tns.NativeScriptActivity"
    touch "$probe/q25.ready"
    echo "Fresh Q25 test session started."
elif ((hold)); then
    echo "No bilateral advertisement overlap. Check the scan before ending this RAM session." >&2
fi
if [[ -f "$probe/q25.ready" ]] || ((hold)); then
    if ((hold)); then
        echo "Holding the RAM session until viewer.done is created."
    fi
    for ((attempt = 0; attempt < 275 || hold; attempt++)); do
        [[ ! -f "$probe/viewer.done" ]] || break
        sleep 1
    done
fi
echo readback > "$probe/phase"
result=0
python3 "$scripts/hardware.py" "$probe/left" || result=1
sleep 10
python3 "$scripts/hardware.py" "$probe/right" || result=1
exit "$result"
