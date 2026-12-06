"""Build physical standalone RAM trials or development application images."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys

from fixture import identity

root = Path(__file__).resolve().parent
fw = root.parents[1]
sys.path.insert(0, str(fw))
from bond_mram_layout import APPLICATION_BASE, BOND_SIZE, BOND_START
spec = importlib.util.spec_from_file_location('transport_smoke', fw / 'transport-smoke.py')
transport = importlib.util.module_from_spec(spec)
spec.loader.exec_module(transport)
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output', type=Path, required=True, help='New build directory')
parser.add_argument('--zlib-source', type=Path, required=True)
parser.add_argument('--cordio-archive', type=Path, required=True)
parser.add_argument('--application-image', action='store_true',
                    help='Link the connected development pair for the MRAM main application slot')
parser.add_argument('--persistent-bonds', action='store_true',
                    help='Enable the Apollo510 MRAM journal in a development application image')
parser.add_argument('--seed-ram-bonds', action='store_true',
                    help='Seed a RAM-only trial from the installed development journal')
audio = parser.add_mutually_exclusive_group()
audio.add_argument('--audio-replay', type=Path, help='Replay a five-frame LC3 group after a Q25 mic start')
audio.add_argument('--audio-live', type=Path, metavar='LIBLC3', help='Capture live GX8002 audio with pinned liblc3')
parser.add_argument('--wake-word-runtime', type=Path,
                    help='Enable the pretrained Okay Nabu detector in a live-audio RAM build')
parser.add_argument('--audio-newlib', type=Path, help='ARM newlib sysroot for --audio-live')
parser.add_argument('--audio-mtu-check', action='store_true',
                    help='Qualify the 220-byte right-link audio MTU in RAM')
parser.add_argument('--audio-tx-trace', action='store_true',
                    help='Record audio submissions and controller ACL credits in RAM')
parser.add_argument('--audio-open-trace', action='store_true',
                    help='Retain power and UART state for the first two codec opens in RAM')
parser.add_argument('--audio-credit-limit', type=int, choices=range(1, 5),
                    help='Skip new mic groups while right-link ACL packets awaiting credits reach this limit')
parser.add_argument('--audio-latency-zero', action='store_true',
                    help='Request 15 ms interval and zero peripheral latency when the right mic starts')
parser.add_argument('--right-persistent-ota', action='store_true',
                    help='Enable MRAM installation using the provisioned OTA slot supervisor')
parser.add_argument('--right-managed-ota-app', action='store_true',
                    help='Build a right ITCM application that confirms an OTA boot after presenting a frame')
parser.add_argument('--right-ble-recovery-key', type=Path,
                    help='Build a right-only ITCM recovery trial with a raw 64-byte P-256 public key')
parser.add_argument('--pair-index', type=int, default=5)
parser.add_argument('--live-log', action='store_true', help='Broadcast RAM-only diagnostic samples while connected')
parser.add_argument('--run-ticks', type=int, default=340, help='Firmware runtime cutoff in lease ticks')
parser.add_argument('--hack-lab-assets', type=Path, help='Generated Hack atlas for RAM-only label rendering')
parser.add_argument('--full-panel', action=argparse.BooleanOptionalAction,
                    help='Use negotiated 640x480 frames for connected RAM trials (default); disable for legacy replays')
parser.add_argument('--scene-cache', action='store_true', help='Enable the two-slot scene cache')
parser.add_argument('--install-scene-cache', action='store_true',
                    help='Explicitly qualify the persistent paired application with the scene cache')
parser.add_argument('--ack-history', action='store_true', help='Include recent CFW successes in RAM trial ACKs')
parser.add_argument('--hci-read-retry', action='store_true', help='Try bounded SPI header recovery in a RAM build')
parser.add_argument('--daily-als-telemetry', action='store_true', help='Report right-temple ambient measurements to the paired phone')
parser.add_argument('--fast-link-request', action='store_true', help='Request Rev 45 timing after the first accepted CFW record')
parser.add_argument('--stack-watermark', action='store_true',
                    help='Paint unused stack at RAM boot and measure the touched span during case readback')
parser.add_argument('--ambient-display', action='store_true',
                    help='Run a docked two-eye auto-brightness probe without BLE')
parser.add_argument('--ambient-sync', action='store_true',
                    help='Measure scheduled stereo panel commits over the peer UART')
ambient = parser.add_mutually_exclusive_group()
ambient.add_argument('--ambient-live', action='store_true',
                     help='Apply UART-synchronized auto-brightness to live standalone frames')
ambient.add_argument('--no-ambient-live', action='store_true',
                     help='Disable default live auto-brightness for isolated diagnostics')
parser.add_argument('--factory-display-calibration', type=Path,
                    help='Use a verified bilateral USB-case calibration receipt in a RAM brightness trial')
parser.add_argument('--ambient-reference-curve', action='store_true',
                    help='Use the OpenCFW nominal curve instead of the monitor thresholds')
parser.add_argument('--ambient-indoor-curve', action='store_true',
                    help='Use the tuned standalone brightness curve with a 35%% minimum')
parser.add_argument('--opencfw-brightness', action='store_true',
                    help='Use the openCFW nominal target with the synchronized RAM panel luminance driver')
parser.add_argument('--battery-report', action='store_true', help='Reply with live nPM1300 charging and a bench voltage-based battery estimate')
parser.add_argument('--case-battery-telemetry', action='store_true',
                    help='Include case battery and charging on right-temple RAM case queries')
case_uart = parser.add_mutually_exclusive_group()
case_uart.add_argument('--case-uart', choices=('off', 'left', 'both'),
                       help='Case UART responder scope (default: both for application images, off for RAM trials)')
case_uart.add_argument('--case-uart-reply', dest='case_uart', action='store_const', const='left',
                       help='Use the original left-only Trial 114 responder configuration')
parser.add_argument('--power-status', action='store_true', help='Include read-only PMIC status in the live capture')
parser.add_argument('--hci-read-trace', action='store_true', help='Record controller SPI ingress diagnostics in RAM')
parser.add_argument('--ready-trace', action='store_true', help='Retain READY, GPIO IRQ and IOM6 receive history in RAM')
parser.add_argument('--loop-trace', action='store_true',
                    help='Retain seated transport stages and VBUS changes on the left RAM build')
parser.add_argument('--idle-trace', action='store_true',
                    help='Break down the left RAM transport idle path into individual calls')
parser.add_argument('--controller-probe-after', type=int, choices=range(1, 601), metavar='SECONDS',
                    help='Send one local HCI query after the indicated RAM transport uptime')
parser.add_argument('--undock-trace', action='store_true', help='Sample PMIC events and controller state at a higher rate')
parser.add_argument('--panel-luminance-probe', action='store_true',
                    help='Measure JBD4010 read timing at luminance 2400 and unity gain in a connected RAM pair')
parser.add_argument('--panel-crystal-delays', action='store_true', help='Use the resident 32,768 Hz crystal for panel waits')
parser.add_argument('--panel-timing', action='store_true', help='Broadcast first cold panel timings from the resident crystal timer')
parser.add_argument('--awake-touch', action='store_true', help='Read physical taps while the display lease is active')
parser.add_argument('--imu-probe', action='store_true', help='Read physical right-temple IMU samples over IOM4')
head_up = parser.add_mutually_exclusive_group()
head_up.add_argument('--head-up-axis', choices=('x-',),
                     help='Compatibility flag for explicitly enabling calibrated head-up wake')
head_up.add_argument('--no-head-up', action='store_true',
                     help='Disable default head-up wake for isolated diagnostics')
parser.add_argument('--connected-sleep', action='store_true',
                    help='Measure bounded MCU core deep sleep during a connected dark display')
parser.add_argument('--wear-report', action='store_true', help='Send physical right-temple proximity reports')
parser.add_argument('--awake-swipe-check', action='store_true',
                    help='Compatibility flag for older commands. Awake touch always forwards swipes.')
parser.add_argument('--peer-uart-trace', action='store_true', help='Retain UART0 relay bytes and parser decisions in RAM')
parser.add_argument('--peer-uart-probe', action='store_true', help='Send two known left touch records during a local awake capture')
parser.add_argument('--touch-bus-input', action='store_true', help='Enable input buffers for the IOM5 pin trace')
bus_diagnostics = parser.add_mutually_exclusive_group()
bus_diagnostics.add_argument('--touch-bus-bits', action='store_true', help='Capture consecutive pin and flag samples around the first IOM5 pointer write')
bus_diagnostics.add_argument('--touch-bus-trace', action='store_true', help='Sample IOM5 pin levels during the touch pointer write')
parser.add_argument('--touch-local-display', action='store_true', help='Show a local pattern during a touch-only hardware check')
parser.add_argument('--connected-wake-fallback', action='store_true',
                    help='Enable bilateral local touch fallback in RAM trials (on by default in application images)')
parser.add_argument('--touch-local-wake', action='store_true', help='Wake both lenses to a local pattern while disconnected')
parser.add_argument('--touch-local-panel-off', action='store_true',
                    help='Cycle both panel rails around a disconnected local touch wake')
parser.add_argument('--touch-local-deep-sleep', action='store_true',
                    help='Probe one temple at a time for offline GPIO wake from MCU deep sleep')
parser.add_argument('--touch-local-peer-sleep', action='store_true',
                    help='Arm both temples for local touch and GPIO2 peer wake')
parser.add_argument('--touch-local-system-sleep', action='store_true',
                    help='Gate device domains and reinitialize peripherals around local peer sleep')
parser.add_argument('--touch-wait-cmdact', action='store_true', help='Wait for IOM5 STATUS.CMDACT to clear')
parser.add_argument('--touch-iom-trace', action='store_true', help='Record IOM5 status and FIFO snapshots during touch reads')
parser.add_argument('--touch-wait-rx', action='store_true', help='Wait for each touch RX word before draining it')
parser.add_argument('--touch-low-reread', action='store_true', help='Read one extra touch report if GPIO27 stays low')
parser.add_argument('--no-forced-disconnect', action='store_true', help='Disable the deliberate post-bond right disconnect')
args = parser.parse_args()
recovery_key = None
if args.right_persistent_ota and not args.right_ble_recovery_key:
    parser.error('--right-persistent-ota requires a recovery signing key')
if args.right_managed_ota_app and (args.right_ble_recovery_key or args.application_image or
                                  args.persistent_bonds or args.seed_ram_bonds or args.audio_live):
    parser.error('The managed OTA application uses the standard ITCM layout and volatile bonds')
if args.right_ble_recovery_key:
    if args.application_image or args.persistent_bonds or args.seed_ram_bonds:
        parser.error('BLE recovery staging is allowed only in a volatile ITCM trial')
    recovery_key = args.right_ble_recovery_key.read_bytes()
    if len(recovery_key) != 64:
        parser.error('Expected the raw P-256 public point as 64-byte X || Y')

if args.hack_lab_assets and not args.scene_cache:
    parser.error('--hack-lab-assets requires --scene-cache')
if args.install_scene_cache != (args.application_image and args.scene_cache):
    parser.error('--install-scene-cache is required with --application-image --scene-cache and only applies to that configuration')
if args.install_scene_cache and not args.persistent_bonds:
    parser.error('--install-scene-cache requires the persistent development bond journal')
if args.application_image and (args.ack_history or args.hci_read_retry or args.fast_link_request):
    parser.error('Bluetooth parity experiments require a RAM build')
if args.stack_watermark and args.application_image:
    parser.error('--stack-watermark is for RAM trials')
if args.ready_trace and (args.application_image or not args.hci_read_trace):
    parser.error('--ready-trace requires a RAM build with --hci-read-trace')
if args.idle_trace and not args.loop_trace:
    parser.error('--idle-trace requires --loop-trace')
if args.loop_trace and not (args.ready_trace and args.undock_trace):
    parser.error('--loop-trace requires --ready-trace and --undock-trace')
if args.controller_probe_after and not args.ready_trace:
    parser.error('--controller-probe-after requires --ready-trace')
if args.audio_replay:
    replay = args.audio_replay.read_bytes()
    if not args.audio_mtu_check or not args.awake_touch or len(replay) != 200:
        parser.error('--audio-replay requires --audio-mtu-check, --awake-touch and a 200-byte LC3 group')
if bool(args.audio_live) != bool(args.audio_newlib):
    parser.error('--audio-live and --audio-newlib are required together')
if args.audio_live:
    if not (args.audio_mtu_check and args.awake_touch and args.panel_crystal_delays) or args.connected_sleep:
        parser.error('--audio-live requires the awake, verified crystal-clock audio RAM trial')
    lc3 = args.audio_live.resolve()
    newlib = args.audio_newlib.resolve()
    lc3_pin = '96a3af0beb5487aca3b98a4b992a539a1f6d80d1'
    if (subprocess.check_output(['git', '-C', lc3, 'rev-parse', 'HEAD'], text=True).strip() != lc3_pin
            or subprocess.check_output(['git', '-C', lc3, 'status', '--porcelain', '--untracked-files=no'], text=True)):
        parser.error(f'Expected a clean liblc3 at {lc3_pin}')
    lc3_sources = sorted((lc3 / 'src').glob('*.c'))
    audio_libs = tuple(newlib / 'lib/thumb/v8-m.main+fp/softfp' / name for name in ('libm.a', 'libc.a'))
    if not (newlib / 'include/math.h').is_file() or not all(path.is_file() for path in audio_libs):
        parser.error('Expected the ARM newlib softfp headers and libraries')
wake_libs = ()
if args.wake_word_runtime:
    if not args.audio_live or args.application_image:
        parser.error('--wake-word-runtime requires a live-audio RAM build')
    runtime = args.wake_word_runtime.resolve()
    wake_libs = tuple(runtime / name for name in
                      ('libfaceclaw-wake.a', 'libtensorflow-microlite.a', 'libwake-gcc.a'))
    if not all(path.is_file() for path in wake_libs):
        parser.error('Build the wake runtime first with build-wake-runtime.sh')
if args.audio_mtu_check and args.application_image:
    parser.error('--audio-mtu-check requires a verified RAM build')
if args.audio_tx_trace and not args.audio_live:
    parser.error('--audio-tx-trace requires --audio-live')
if args.audio_open_trace and not args.audio_live:
    parser.error('--audio-open-trace requires --audio-live')
if args.audio_credit_limit and not args.audio_tx_trace:
    parser.error('--audio-credit-limit requires --audio-tx-trace')
if args.audio_latency_zero and (not args.audio_live or args.audio_credit_limit):
    parser.error('--audio-latency-zero requires an uncapped live microphone build')
if args.persistent_bonds and not args.application_image:
    parser.error('--persistent-bonds requires --application-image')
if args.seed_ram_bonds and (args.application_image or args.pair_index != 130):
    parser.error('--seed-ram-bonds requires the installed development identities in a RAM-only build')
if args.application_image:
    if (args.live_log or args.touch_local_display or args.touch_local_wake
            or (args.ambient_display and not args.ambient_live) or args.connected_sleep):
        parser.error('--application-image requires the connected driver without RAM-only experiments')
    args.no_forced_disconnect = args.awake_touch = args.panel_crystal_delays = True
    args.touch_wait_rx = args.touch_wait_cmdact = True
    args.connected_wake_fallback = True
if args.case_uart is None:
    args.case_uart = 'both' if args.application_image else 'off'
if args.case_uart != 'off' and (not args.panel_crystal_delays or args.touch_local_display
                               or args.touch_local_wake or (args.ambient_display and not args.ambient_live)):
    parser.error('The case UART responder requires the connected crystal-clock driver')
if args.case_battery_telemetry and (args.application_image or args.case_uart != 'both'):
    parser.error('--case-battery-telemetry requires a bilateral RAM case UART build')
if args.connected_wake_fallback and (not args.awake_touch
                                     or args.touch_local_wake or args.touch_local_display):
    parser.error('--connected-wake-fallback requires the connected awake-touch driver')
if (not args.head_up_axis and not args.no_head_up and args.awake_touch
        and args.panel_crystal_delays and not (args.touch_local_display or args.touch_local_wake)):
    args.head_up_axis = 'x-'
if args.head_up_axis:
    args.imu_probe = args.wear_report = True
if args.opencfw_brightness:
    if (args.application_image or args.ambient_indoor_curve or args.no_ambient_live
            or not (args.awake_touch and args.panel_crystal_delays)):
        parser.error('--opencfw-brightness requires connected crystal-clock RAM with no indoor override')
    args.ambient_live = args.ambient_reference_curve = True
if (args.awake_touch and args.panel_crystal_delays and not args.ambient_display
        and not (args.touch_local_display or args.touch_local_wake or args.no_ambient_live)
        and not args.ambient_live):
    args.ambient_live = args.ambient_indoor_curve = True
if args.connected_sleep and (not args.head_up_axis or not args.no_forced_disconnect
                             or args.touch_local_display or args.touch_local_wake):
    parser.error('--connected-sleep requires connected head-up wake and --no-forced-disconnect')
if args.imu_probe and not (args.awake_touch and args.panel_crystal_delays):
    parser.error('--imu-probe requires --awake-touch and --panel-crystal-delays')
if args.wear_report and not args.awake_touch:
    parser.error('--wear-report requires --awake-touch')
if args.ambient_indoor_curve:
    if not args.ambient_live:
        parser.error('--ambient-indoor-curve requires --ambient-live')
    args.ambient_reference_curve = True
if args.case_battery_telemetry:
    args.battery_report = True
if args.ambient_reference_curve and not args.ambient_live:
    parser.error('--ambient-reference-curve requires --ambient-live')
if args.ambient_live:
    if args.touch_local_display or args.touch_local_wake:
        parser.error('--ambient-live requires a connected display build')
    args.ambient_display = args.ambient_sync = True
full_panel_trial = not (args.application_image or args.scene_cache or args.touch_local_display
                        or args.touch_local_wake or (args.ambient_display and not args.ambient_live))
if args.full_panel is None:
    args.full_panel = full_panel_trial
elif args.full_panel and not full_panel_trial:
    parser.error('--full-panel requires a connected RAM build without the legacy scene-cache experiment')
if args.daily_als_telemetry and not (args.ambient_live and args.awake_touch):
    parser.error('--daily-als-telemetry requires the connected ambient driver')
if args.panel_luminance_probe and (args.application_image or not (args.ambient_live
        and args.ambient_indoor_curve and args.awake_touch and args.panel_crystal_delays)):
    parser.error('--panel-luminance-probe requires a connected RAM build with --ambient-live '
                 '--ambient-indoor-curve --awake-touch --panel-crystal-delays')
if args.ambient_sync and not args.ambient_display:
    parser.error('--ambient-sync requires --ambient-display')
if args.ambient_display and (not args.panel_crystal_delays or (args.awake_touch and not args.ambient_live)):
    parser.error('--ambient-display requires crystal panel delays and supports awake touch only in live mode')
if args.awake_swipe_check and not args.awake_touch:
    parser.error('--awake-swipe-check requires --awake-touch')
if args.peer_uart_probe and not (args.peer_uart_trace and args.touch_local_display):
    parser.error('--peer-uart-probe requires --peer-uart-trace and --touch-local-display')
if args.peer_uart_trace and not args.awake_touch:
    parser.error('--peer-uart-trace requires --awake-touch')
if args.touch_bus_bits and not (args.touch_bus_input and args.touch_wait_cmdact):
    parser.error('--touch-bus-bits requires --touch-bus-input and --touch-wait-cmdact')
if args.touch_bus_input and not (args.touch_bus_trace or args.touch_bus_bits):
    parser.error('--touch-bus-input requires --touch-bus-trace or --touch-bus-bits')
if args.touch_bus_trace and not args.awake_touch:
    parser.error('--touch-bus-trace requires --awake-touch')
if args.touch_local_display and not args.awake_touch:
    parser.error('--touch-local-display requires --awake-touch')
if args.touch_local_wake and (not args.awake_touch or args.touch_local_display):
    parser.error('--touch-local-wake requires --awake-touch without --touch-local-display')
if args.touch_local_panel_off and not args.touch_local_wake:
    parser.error('--touch-local-panel-off requires --touch-local-wake')
if args.touch_local_deep_sleep and not args.touch_local_panel_off:
    parser.error('--touch-local-deep-sleep requires --touch-local-panel-off')
if args.touch_local_peer_sleep and not args.touch_local_deep_sleep:
    parser.error('--touch-local-peer-sleep requires --touch-local-deep-sleep')
if args.touch_local_system_sleep and not args.touch_local_peer_sleep:
    parser.error('--touch-local-system-sleep requires --touch-local-peer-sleep')
if args.touch_wait_cmdact and not args.awake_touch:
    parser.error('--touch-wait-cmdact requires --awake-touch')
if args.touch_iom_trace and not args.awake_touch:
    parser.error('--touch-iom-trace requires --awake-touch')
if args.touch_wait_rx and not args.awake_touch:
    parser.error('--touch-wait-rx requires --awake-touch')
if args.touch_low_reread and not args.awake_touch:
    parser.error('--touch-low-reread requires --awake-touch')
if not 340 <= args.run_ticks <= 65535:
    parser.error('--run-ticks must be between 340 and 65535')
if args.power_status and not args.live_log:
    parser.error('--power-status requires --live-log')
if args.undock_trace and args.live_log and not args.power_status:
    parser.error('Broadcasting --undock-trace requires --power-status')
if args.panel_timing and (not args.live_log or args.power_status):
    parser.error('--panel-timing requires --live-log and uses the advertising payload in place of PMIC data')
try:
    trial = identity(args.pair_index)
except ValueError as error:
    parser.error(str(error))
if recovery_key is not None:
    trial["addresses"]["right"] = trial["addresses"]["right"].replace("C2:", "C3:", 1)
display_calibration = None
if args.factory_display_calibration:
    if (args.application_image or not args.ambient_live or not args.ambient_reference_curve
            or args.panel_luminance_probe):
        parser.error('--factory-display-calibration requires a reference or indoor live curve in RAM')
    try:
        receipt = json.loads(args.factory_display_calibration.read_text())
        display_calibration = {}
        for side in ('left', 'right'):
            record = receipt['temples'][side]
            values = record['factory']
            fields = {
                'canvas_x': (values['canvas_x'], 2, 22),
                'canvas_y': (values['canvas_y'], 2, 18),
                'max_luminance': (record['panel_maximum_luminance'], 2400, 7100),
            }
            if side == 'right':
                fields['lux_base'] = (values['lux_base'], 1, 0x7fffffff)
            if (record['side'] != side or not record['fresh'] or not record['normal_boot_released']
                    or not record['installed_application_preserved']
                    or any(type(value) is not int or not lower <= value <= upper
                           for value, lower, upper in fields.values())):
                raise ValueError(f'{side} report did not pass calibration validation')
            display_calibration[side] = {name: bounds[0] for name, bounds in fields.items()}
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.error(f'Invalid factory display calibration receipt: {error}')
    trial['factory_display_calibration'] = display_calibration
zlib = args.zlib_source.resolve()
cordio = args.cordio_archive.resolve()
if subprocess.check_output(['git', '-C', zlib, 'rev-parse', 'HEAD'], text=True).strip() != transport.compressed.REVISION:
    parser.error(f'Expected zlib at {transport.compressed.REVISION}')
subprocess.run(['git', '-C', zlib, 'diff', '--quiet', 'HEAD'], check=True)
output = args.output.resolve()
output.mkdir(parents=True)
trial['images'] = {}
if args.seed_ram_bonds:
    trial['seed_ram_bonds'] = True
if args.audio_mtu_check:
    trial['audio_mtu_check'] = True
    trial['audio_mtu_verified_boot'] = True
if args.audio_tx_trace:
    trial['audio_tx_trace'] = True
if args.audio_open_trace:
    trial['audio_open_trace'] = True
if args.audio_credit_limit:
    trial['audio_credit_limit'] = args.audio_credit_limit
if args.audio_latency_zero:
    trial['audio_latency_zero'] = True
if args.application_image:
    trial['application_base'] = APPLICATION_BASE
    trial['power_cycle_bonds_persist'] = args.persistent_bonds
    if args.persistent_bonds:
        trial['bond_mram'] = {'start': BOND_START, 'length': BOND_SIZE}
if args.case_uart != 'off':
    trial['case_uart'] = args.case_uart
if args.case_battery_telemetry:
    trial['case_battery_telemetry'] = True
if (args.ambient_indoor_curve or args.opencfw_brightness) and not args.panel_luminance_probe:
    trial['ambient_panel_luminance'] = True
if args.opencfw_brightness:
    trial['opencfw_brightness'] = True
if args.panel_luminance_probe:
    trial['panel_luminance_probe'] = True
if args.ambient_display:
    trial['ambient_display'] = True
if args.ambient_sync:
    trial['ambient_sync'] = True
if args.ambient_live:
    trial['ambient_live'] = True
if args.ambient_reference_curve:
    trial['ambient_reference_curve'] = True
if args.ambient_indoor_curve:
    trial['ambient_indoor_curve'] = True
if args.connected_sleep:
    trial['connected_sleep'] = True
    trial['connected_sleep_report_version'] = 2
if args.imu_probe:
    trial['imu_probe'] = True
if args.head_up_axis:
    trial['head_up_axis'] = args.head_up_axis
if args.wear_report:
    trial['wear_report'] = True
if args.live_log:
    trial['live_log'] = args.pair_index
if args.run_ticks != 340:
    trial['runtime_ticks'] = args.run_ticks
if args.ack_history:
    trial['ack_history'] = True
if args.hci_read_retry:
    trial['hci_read_retry'] = True
if args.fast_link_request:
    trial['fast_link_request'] = True
if args.power_status:
    trial['power_status'] = True
if args.battery_report:
    trial['battery_report'] = True
if args.hci_read_trace:
    trial['hci_read_trace'] = True
if args.ready_trace:
    trial['ready_trace'] = True
if args.controller_probe_after:
    trial['controller_probe_after'] = args.controller_probe_after
if args.undock_trace:
    trial['undock_trace'] = True
if args.panel_crystal_delays:
    trial['panel_crystal_delays'] = True
if args.panel_timing:
    trial['panel_timing'] = True
if args.no_forced_disconnect:
    trial['forced_right_disconnect'] = False
if args.awake_touch:
    trial['awake_touch'] = True
    trial['awake_swipe_check'] = True
if args.connected_wake_fallback:
    trial['connected_wake_fallback'] = True
if args.touch_local_wake:
    trial['touch_local_wake'] = True
if args.touch_local_panel_off:
    trial['touch_local_panel_off'] = True
if args.touch_local_deep_sleep:
    trial['touch_local_deep_sleep'] = True
if args.touch_local_peer_sleep:
    trial['touch_local_peer_sleep'] = True
if args.touch_local_system_sleep:
    trial['touch_local_system_sleep'] = True
if args.peer_uart_trace:
    trial['peer_uart_trace'] = True
if args.peer_uart_probe:
    trial['peer_uart_probe'] = True
if args.touch_low_reread:
    trial['touch_low_reread'] = True
if args.touch_wait_rx:
    trial['touch_wait_rx'] = True
if args.touch_iom_trace:
    trial['touch_iom_trace'] = True
if args.touch_wait_cmdact:
    trial['touch_wait_cmdact'] = True
if args.touch_local_display:
    trial['touch_local_display'] = True
if args.touch_bus_trace:
    trial['touch_bus_trace'] = True
if args.touch_bus_input:
    trial['touch_bus_input'] = True
if args.touch_bus_bits:
    trial['touch_bus_bits'] = True
if args.audio_live:
    trial['audio_live_lc3_commit'] = lc3_pin
if wake_libs:
    trial['wake_word'] = 'Okay Nabu'
    trial['wake_runtime_sha256'] = {path.name: hashlib.sha256(path.read_bytes()).hexdigest()
                                    for path in wake_libs}
if args.daily_als_telemetry:
    trial['daily_als_telemetry'] = True
if args.full_panel:
    trial['full_panel'] = True
if args.scene_cache:
    trial['scene_cache'] = True
if args.hack_lab_assets:
    trial['hack_atlas_sha256'] = hashlib.sha256((args.hack_lab_assets / 'hack-lab-atlas.inc').read_bytes()).hexdigest()
if args.install_scene_cache:
    trial['installed_scene_cache_opt_in'] = True
trial['source_commit'] = subprocess.check_output(['git', '-C', fw, 'rev-parse', 'HEAD'], text=True).strip()
if args.stack_watermark:
    trial['stack_watermark'] = True


def build(out, sources, flags, link_flags, source_flags):
    generated = out / 'src'
    # Cordio stores __FILE__ in assertions. Preserve the two archived debug
    # paths for index 5, and use one reproducible prefix for subsequent trials.
    reference = {'left': 'n9981gx3', 'right': 'e3siixa0'}
    prefix = (f'/tmp/faceclaw-cordio-src-{reference[out.name]}/stacks-3656312d'
              if args.pair_index == 5 else '/faceclaw/deps/cordio')
    cordio_root = next(parent for src in sources for parent in src.parents if parent.name == 'stacks-3656312d')
    objects = []
    audio_build = args.audio_live and out.name == 'right'
    if audio_build:
        audio_flags = ('-mfloat-abi=softfp', '-mfpu=fpv5-sp-d16', '-isystem', str(newlib / 'include'),
                       '-I' + str(lc3 / 'include'), '-fno-math-errno', '-O2',
                       '-DLC3_PLUS=0', '-DLC3_PLUS_HR=0')
        source_flags = {**source_flags, root / 'gx8002-live.c': audio_flags}
        # Cordio's minimal string shim precedes system include directories.
        lc3_flags = audio_flags + (('-Oz', '-flto') if wake_libs else ())
        source_flags.update({src: (*lc3_flags, '-include', str(newlib / 'include/string.h'),
                                   '-Wno-unused-parameter') for src in lc3_sources})
    for src in [fw / 'startup.c', *sources]:
        build_src = generated / src.name if src.parent == fw and (generated / src.name).exists() else src
        obj = out / (src.stem + '.o')
        subprocess.run(['clang', '--target=arm-none-eabi', '-mcpu=cortex-m55', '-mthumb', '-mfloat-abi=soft',
                        '-ffreestanding', '-fno-builtin', '-fstack-usage', '-Wall', '-Wextra', '-Werror', '-Oz',
                        *flags, f'-ffile-prefix-map={cordio_root}={prefix}', *source_flags.get(src, ()), '-c', build_src, '-o', obj], check=True)
        objects.append(obj)
    elf = out / 'faceclaw.elf'
    layout = generated / 'itcm.ld'
    if audio_build:
        ram_layout = layout.read_text()
        start = 'ORIGIN = 0x2007a000, LENGTH = 11K'
        stack = 'stack_top - 3072'
        if ram_layout.count(start) != 1 or ram_layout.count(stack) != 1:
            raise RuntimeError('Unexpected physical audio RAM layout')
        layout = generated / 'audio-itcm.ld'
        # Keep the existing stack top. LC3's MDCT alone uses about 2 KiB.
        layout.write_text(ram_layout.replace(start, 'ORIGIN = 0x20079000, LENGTH = 15K')
                          .replace(stack, 'stack_top - 5120'))
    if audio_build and wake_libs:
        ram_layout = layout.read_text()
        layout = generated / 'wake-itcm.ld'
        layout.write_text(ram_layout
                          .replace('ORIGIN = 0x20079000, LENGTH = 15K',
                                   'ORIGIN = 0x20078000, LENGTH = 19K')
                          .replace('stack_top - 5120', 'stack_top - 9216')
                          .replace('    PANEL (rw)', '    WAKE (rw) : ORIGIN = 0x20120000, LENGTH = 48K\n'
                                   '    PANEL (rw)')
                          .replace('    .panel (NOLOAD)', '    .wake (NOLOAD) : { *(.wake) } > WAKE\n\n'
                                   '    .panel (NOLOAD)')
                          .replace('+ SIZEOF(.staging)', '+ SIZEOF(.wake) + SIZEOF(.staging)'))
    if args.application_image:
        ram_layout = layout.read_text()
        layout = generated / 'application.ld'
        start = 'ORIGIN = 0x1000, LENGTH = 0x3f000'
        if ram_layout.count(start) != 1:
            raise RuntimeError('Unexpected physical image layout')
        layout.write_text(ram_layout.replace(start, 'ORIGIN = 0x438000, LENGTH = 0x3c6000'))
    runtime_libs = audio_libs if audio_build else ()
    if audio_build and wake_libs:
        runtime_libs = ('--icf=all', '--start-group', *wake_libs, *runtime_libs, '--end-group')
    subprocess.run(['ld.lld', '-T', layout, '-Map', out / 'faceclaw.map',
                    *link_flags, '-o', elf, *objects, *runtime_libs], check=True)
    flat = out / 'faceclaw.bin'
    subprocess.run(['llvm-objcopy', '-O', 'binary', elf, flat], check=True)
    symbols = {}
    for item in subprocess.check_output(['llvm-nm', elf], text=True).splitlines():
        address, _, name = item.split()
        if args.stack_watermark and name in ('bss_end', 'stack_top', 'static_ram_bytes'):
            symbols[name] = int(address, 16)
        if name in ('report', 'transport_report', 'physical_links', 'physical_disconnects',
                    'present_diagnostics', 'last_present_rows', 'hack_lab_report', 'forced_disconnect_attempts', 'physical_acks', 'physical_present_acks', 'physical_visible_checksum',
                    'physical_bonds', 'physical_audio_mtu_report', 'physical_audio_replay_report', 'physical_live_mic_report', 'physical_live_mic_close_report',
                    'physical_live_mic_open_trace', 'physical_live_mic_sent', 'bond_store_report', 'physical_reencrypted', 'ram_bond_repair_requests', 'physical_connection_event', 'physical_acl_event',
                    'panel_report', 'cordio_crypto_observation', 'ble_startup_step', 'panel_wire_status', 'panel_drive_probe',
                    'panel_initial_luminance', 'physical_ambient_luminance_readbacks',
                    'panel_startup_black_report', 'physical_undock_trace', 'panel_timing_ticks',
                    'physical_hci_read_trace', 'physical_ready_irq_trace', 'physical_ready_host_trace',
                    'physical_controller_probe', 'physical_loop_trace', 'physical_idle_trace', 'case_uart_report',
                    'cordio_tick', 'lease_tick', 'scene_clock_ms',
                    'physical_audio_tx_trace', 'physical_audio_tx_entries',
                    'physical_audio_credit_skips',
                    'physical_battery_report', 'physical_touch_report',
                    'touch_frames_read', 'touch_invalid_frames', 'touch_last_result', 'physical_touch_trace',
                    'physical_touch_gpio_trace', 'physical_touch_iom_trace', 'physical_touch_local_picture',
                    'physical_touch_bus_trace', 'physical_touch_bus_bits', 'physical_peer_uart_trace',
                    'physical_peer_uart_pads', 'physical_local_wake_report',
                    'physical_local_panel_power_report', 'physical_touch_sleep_report',
                    'physical_peer_sleep_report', 'physical_peer_sleep_events',
                    'physical_system_sleep_report', 'physical_ambient_display_report', 'physical_ambient_sync_report', 'physical_imu_report', 'physical_connected_sleep_report', 'physical_peer_touch_overflows',
                    'physical_connected_wake_fallback_report', 'physical_wake_word_report',
                    'physical_board_adc_report', 'physical_recovery_ble_report'):
            symbols[name] = int(address, 16)
    (out / 'symbols.json').write_text(json.dumps(symbols, indent=2) + '\n')
    print(flat, flat.stat().st_size, {k: hex(v) for k, v in symbols.items()})
    return flat

transport.build = build
for side, role in [('left', 76), ('right', 82)]:
    address = int(trial['addresses'][side][-2:], 16)
    out = output / side
    subprocess.run([sys.executable, root / 'prepare.py', side, output, trial['serial']], check=True)
    sources = [
        *(fw / (name + '.c') for name in (
            'transport', 'ble-session', 'ble-pairing-probe', 'session-controls',
            'cfw-record', 'flat-scene', 'rev45-scene', 'scene-session')),
        root / 'display-physical.c', root / 'board-adc.c',
        root.parent / 'panel' / 'panel-wire.c',
        *(zlib / name for name in transport.compressed.SOURCES),
    ]
    flags = [
        '-I' + str(fw), '-I' + str(root), '-I' + str(zlib),
        '-DNO_GZIP', '-DZ_SOLO', '-DFACECLAW_TRANSPORT_SMOKE', '-DFACECLAW_COLD_START',
        '-DFACECLAW_LIVE_HCI', '-DFACECLAW_PAIR_DISCOVERY', '-DFACECLAW_PAIRING_PROBE',
        '-DFACECLAW_PHYSICAL_TRANSPORT', '-DFACECLAW_FRESH_BOARD_ADC',
        '-DFACECLAW_COMPRESSED', '-DFACECLAW_APP_DISPLAY', f'-DPHYSICAL_ROLE={role}',
        f'-DPHYSICAL_ADDRESS_LOW={address}',
        f'-DPHYSICAL_RUN_TICKS={args.run_ticks}',
    ]
    if recovery_key is not None and side == 'right':
        recovery = root.parent / 'recovery-ble'
        sources.extend([recovery / 'recovery-ble.c', recovery / 'sha256.c'])
        out.mkdir(parents=True, exist_ok=True)
        encoded = ', '.join(f'0x{byte:02x}' for byte in recovery_key)
        (out / 'recovery-public-key.inc').write_text(f'static const uint8_t recovery_public_key[] = {{{encoded}}};\n')
        flags.extend(['-DFACECLAW_BLE_RAM_RECOVERY', '-I' + str(recovery), '-I' + str(out)])
        trial['right_ble_recovery_key_sha256'] = hashlib.sha256(recovery_key).hexdigest()
    if side == 'right' and (args.right_persistent_ota or args.right_managed_ota_app):
        recovery = root.parent / 'recovery-ble'
        persistent = recovery / 'persistent'
        sources.extend([persistent / 'slots.c', persistent / 'mram.c'])
        flags.append('-I' + str(persistent))
        if args.right_persistent_ota:
            flags.append('-DFACECLAW_BLE_PERSISTENT_OTA')
            trial['right_persistent_ota'] = True
        else:
            sources.append(recovery / 'sha256.c')
            flags.append('-DFACECLAW_MANAGED_OTA_APP')
            trial['right_managed_ota_app'] = True
    if display_calibration:
        inputs = display_calibration[side]
        offset = inputs['canvas_x'] | inputs['canvas_y'] << 8
        flags += [f'-DPHYSICAL_PANEL_OFFSET={offset}',
                  f'-DPHYSICAL_PANEL_MAX_LUMINANCE={inputs["max_luminance"]}']
        if side == 'right':
            flags.append(f'-DAMBIENT_REFERENCE_LUX_BASE={inputs["lux_base"]}u')
    if args.stack_watermark:
        flags.append('-DFACECLAW_STACK_WATERMARK')
    if not args.persistent_bonds:
        flags.append('-DFACECLAW_VOLATILE_BOND_STORE')
    if args.seed_ram_bonds:
        flags.append(f'-DFACECLAW_RAM_BOND_SEED={BOND_START}')
    if args.audio_mtu_check:
        if side == 'right':
            flags.append('-DFACECLAW_PHYSICAL_AUDIO_MTU')
    if args.audio_replay and side == 'right':
        encoded = ', '.join(f'0x{value:02x}' for value in replay)
        (out / 'audio-replay-data.h').write_text(f'static const uint8_t audio_replay[] = {{{encoded}}};\n')
        flags.extend(['-DFACECLAW_PHYSICAL_AUDIO_REPLAY', '-I' + str(out)])
        trial['audio_replay_sha256'] = hashlib.sha256(replay).hexdigest()
    if args.audio_live and side == 'right':
        sources.extend([root / 'gx8002-live.c', *lc3_sources])
        flags.append('-DFACECLAW_PHYSICAL_AUDIO_LIVE')
        if wake_libs:
            flags.append('-DPHYSICAL_WAKE_WORD')
        if args.audio_tx_trace:
            flags.append('-DPHYSICAL_AUDIO_TX_TRACE')
        if args.audio_open_trace:
            flags.append('-DPHYSICAL_AUDIO_OPEN_TRACE')
        if args.audio_credit_limit:
            flags.append(f'-DPHYSICAL_AUDIO_CREDIT_LIMIT={args.audio_credit_limit}')
        if args.audio_latency_zero:
            flags.append('-DPHYSICAL_AUDIO_LATENCY_ZERO')
    if args.ambient_display:
        flags.append(f'-DPHYSICAL_AMBIENT_DISPLAY={args.pair_index}')
        if not args.awake_touch:
            sources.append(fw / 'input-peer.c')
    if args.ambient_sync:
        flags.append('-DPHYSICAL_AMBIENT_SYNC')
    if args.ambient_live:
        flags.append('-DPHYSICAL_AMBIENT_LIVE')
    if (args.ambient_indoor_curve or args.opencfw_brightness) and not args.panel_luminance_probe:
        flags.append('-DPHYSICAL_AMBIENT_PANEL_LUMINANCE')
    if args.panel_luminance_probe:
        flags.append('-DPHYSICAL_PANEL_LUMINANCE_PROBE')
    if args.ambient_reference_curve:
        flags.append('-DPHYSICAL_AMBIENT_REFERENCE_CURVE')
    if args.ambient_indoor_curve:
        flags.append('-DPHYSICAL_AMBIENT_INDOOR_CURVE')
    if args.application_image:
        flags.append('-DPHYSICAL_APPLICATION_IMAGE')
    if args.connected_sleep:
        flags.append('-DPHYSICAL_CONNECTED_SLEEP')
    if args.imu_probe:
        flags.append('-DPHYSICAL_IMU_PROBE')
    if args.head_up_axis:
        flags.append('-DPHYSICAL_IMU_HEAD_UP')
    if args.wear_report:
        flags.append('-DPHYSICAL_WEAR_REPORT')
    if args.live_log:
        flags.append(f'-DPHYSICAL_LOG_TRIAL={args.pair_index}')
    if args.case_uart == 'both' or (args.case_uart == 'left' and side == 'left'):
        sources.append(root.parent / 'power' / 'case-uart.c')
        flags.extend(['-DFACECLAW_CASE_UART_REPLY', '-DFACECLAW_CASE_UART_CONNECTED'])
    if args.power_status:
        flags.append('-DPHYSICAL_POWER_STATUS')
    if args.case_battery_telemetry and side == 'right':
        flags.append('-DFACECLAW_CASE_BATTERY_TELEMETRY')
    if args.battery_report:
        flags.append('-DFACECLAW_PHYSICAL_BATTERY')
    if args.hci_read_trace:
        flags.append('-DPHYSICAL_HCI_READ_TRACE')
    if args.full_panel:
        flags.append('-DFACECLAW_FULL_PANEL')
    if args.scene_cache:
        flags.append('-DFACECLAW_SCENE_CACHE')
    if args.daily_als_telemetry and side == 'right':
        flags.append('-DFACECLAW_DAILY_ALS_TELEMETRY')
    if args.hack_lab_assets:
        sources.append(fw / 'hack-lab.c')
        flags.extend(['-DFACECLAW_HACK_LAB', '-I' + str(args.hack_lab_assets.resolve())])
    if args.ack_history:
        flags.append('-DFACECLAW_ACK_HISTORY')
    if args.hci_read_retry:
        flags.append('-DFACECLAW_HCI_READ_RETRY')
    if args.fast_link_request:
        flags.append('-DFACECLAW_FAST_LINK_REQUEST')
    if args.ready_trace:
        flags.append('-DPHYSICAL_READY_TRACE')
    if args.loop_trace and side == 'left':
        flags.append('-DPHYSICAL_LOOP_TRACE')
    if args.idle_trace and side == 'left':
        flags.append('-DPHYSICAL_IDLE_TRACE')
    if args.controller_probe_after and side == 'left':
        flags.append(f'-DPHYSICAL_CONTROLLER_PROBE={args.controller_probe_after}')
    if args.undock_trace:
        flags.append('-DPHYSICAL_UNDOCK_TRACE')
    if args.panel_crystal_delays:
        flags.append('-DPHYSICAL_PANEL_XTAL_DELAYS')
    if args.panel_timing:
        flags.append('-DPHYSICAL_PANEL_TIMING')
    if args.no_forced_disconnect:
        flags.append('-DPHYSICAL_NO_FORCED_DISCONNECT')
    if args.awake_touch:
        sources.extend([fw / 'touch-input.c', fw / 'input-peer.c'])
        flags.extend(['-DFACECLAW_TOUCH_GPIO', '-DPHYSICAL_AWAKE_TOUCH'])
    if args.peer_uart_trace:
        flags.append('-DPHYSICAL_PEER_UART_TRACE')
    if args.peer_uart_probe:
        flags.append('-DPHYSICAL_PEER_UART_PROBE')
    if args.touch_bus_input:
        flags.append('-DPHYSICAL_TOUCH_BUS_INPUT')
    if args.touch_bus_bits:
        flags.append('-DPHYSICAL_TOUCH_BUS_BITS')
    if args.touch_bus_trace:
        flags.append('-DPHYSICAL_TOUCH_BUS_TRACE')
    if args.touch_local_display:
        flags.append('-DPHYSICAL_TOUCH_LOCAL_DISPLAY')
    if args.connected_wake_fallback:
        flags.append('-DPHYSICAL_CONNECTED_WAKE_FALLBACK')
    if args.touch_local_wake:
        flags.append('-DPHYSICAL_TOUCH_LOCAL_WAKE')
    if args.touch_local_panel_off:
        flags.append('-DPHYSICAL_TOUCH_LOCAL_PANEL_OFF')
    if args.touch_local_deep_sleep:
        flags.append('-DPHYSICAL_TOUCH_LOCAL_DEEP_SLEEP')
    if args.touch_local_peer_sleep:
        flags.append('-DPHYSICAL_TOUCH_LOCAL_PEER_SLEEP')
    if args.touch_local_system_sleep:
        flags.append('-DPHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP')
    if args.touch_wait_cmdact:
        flags.append('-DPHYSICAL_TOUCH_WAIT_CMDACT')
    if args.touch_iom_trace:
        flags.append('-DPHYSICAL_TOUCH_IOM_TRACE')
    if args.touch_wait_rx:
        flags.append('-DPHYSICAL_TOUCH_WAIT_RX')
    if args.touch_low_reread:
        flags.append('-DPHYSICAL_TOUCH_LOW_REREAD')
    flags += ['-DFACECLAW_PANEL_STARTUP_BLACK', '-DFACECLAW_PANEL_OFFSET_SWEEP']
    image = transport.build_transport(out, sources, flags, cordio, True, True, True, False,
                                      args.persistent_bonds)
    trial['images'][side] = hashlib.sha256(image.read_bytes()).hexdigest()
(output / 'manifest.json').write_text(json.dumps(trial, indent=2) + '\n')
