"""Prepare a physical RAM trial from the matching virtual transport and panel probe."""
from pathlib import Path
import sys

root = Path(__file__).resolve().parent
fw = root.parents[1]
prior = root.parent / 'panel'
side = sys.argv[1]
out = Path(sys.argv[2]) / side / 'src'
serial = sys.argv[3]
out.mkdir(parents=True, exist_ok=True)


def save(name, source):
    (out / name).write_text(source.replace('FCG2RAMLINK005', serial))


def replace(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f'Expected one matching source anchor: {old}')
    return source.replace(old, new, 1)


source = (fw / 'transport.c').read_text()
source = replace(source, 'void transport_run(void)', 'void physical_watchdog_poll(void);\nvoid physical_display_stop(void);\n\nvoid transport_run(void)')
source = replace(source, '    POWER_ENABLE |= IOM6_POWER;', '''#if defined(PHYSICAL_AMBIENT_DISPLAY) && !defined(PHYSICAL_AMBIENT_LIVE)
    extern void physical_ambient_display_run(bool right);
    physical_ambient_display_run(PHYSICAL_ROLE == 82);
    return;
#endif
    POWER_ENABLE |= IOM6_POWER;''')
source = replace(source, '    for (uint32_t received = 0;;) {', '    for (uint32_t watchdog_at = 0;;) {')
source = replace(source, '        while (received == transport_report.interrupts) {',
                 '''        if (cordio_tick - watchdog_at >= 16u) {
            physical_watchdog_poll();
            watchdog_at = cordio_tick;
        }
        if (lease_tick >= 340u) {
            physical_display_stop();
            return;
        }
#ifdef PHYSICAL_AMBIENT_LIVE
        extern void physical_ambient_live_poll(bool eligible);
        physical_ambient_live_poll(transport_report.handle && control_state.framebuffer_active
                                   && !app_suspended && transport_report.rendered);
#endif
        while (!(READY & RADIO_PIN) && !h4_used) {''')
source = replace(source, '            __asm volatile("wfe" ::: "memory");', '''#ifdef PHYSICAL_CONNECTED_SLEEP
            if (!h4_used) poll_connected_sleep();
#endif
            break;''')
source = replace(source, '    for (uint32_t watchdog_at = 0;;) {', '''#ifdef FACECLAW_DAILY_ALS_TELEMETRY
    uint32_t ambient_telemetry_at = 0;
#endif
    for (uint32_t watchdog_at = 0;;) {''')
source = replace(source, '        while (!(READY & RADIO_PIN) && !h4_used) {', '''#ifdef FACECLAW_DAILY_ALS_TELEMETRY
        if (transport_report.handle && control_state.framebuffer_active && !app_suspended
                && !(READY & RADIO_PIN) && !h4_used && scene_clock_ms - ambient_telemetry_at >= 5000u) {
            extern bool physical_ambient_telemetry(uint32_t *, uint8_t *, uint8_t *);
            extern bool ble_notify_als(uint16_t, uint32_t, uint8_t, uint8_t, uint32_t);
            uint32_t centilux;
            uint8_t level, target;
            if (physical_ambient_telemetry(&centilux, &level, &target)) {
                ambient_telemetry_at = scene_clock_ms;
                (void)ble_notify_als((uint16_t)transport_report.handle, centilux, level, target, scene_clock_ms);
            }
        }
#endif
        while (!(READY & RADIO_PIN) && !h4_used) {''')
source = replace(source, '        ++received;', '')
source = replace(source, '''        if (!length) {
            transport_report.error = 3;
            return;
        }''', '''        if (!length) continue;
        ++transport_report.interrupts;''')
source = replace(source, '            ++transport_report.acknowledged;',
                 '            ++transport_report.acknowledged;\n'
                 '            ++physical_acks;\n'
                 '            if (scene_result == SCENE_PRESENTED) ++physical_present_acks;')
source = replace(source, 'void physical_watchdog_poll(void);',
                 '''void physical_watchdog_poll(void);
extern volatile uint32_t physical_bonds;
volatile uint32_t forced_disconnect_attempts;
#ifndef PHYSICAL_NO_FORCED_DISCONNECT
static uint32_t disconnect_at;
#endif
''')
source = replace(source, '        if (lease_tick >= 340u) {',
                 '''#ifndef PHYSICAL_NO_FORCED_DISCONNECT
        if (PHYSICAL_ROLE == 82 && transport_report.handle && physical_bonds && physical_present_acks >= 2
            && !forced_disconnect_attempts) {
            if (!disconnect_at) disconnect_at = lease_tick + 5u;
            if (lease_tick >= disconnect_at) {
                uint8_t command[] = {1, 6, 4, 3, 0, 0, 0x13};
                set_u16(command + 4, (uint16_t)transport_report.handle);
                ++forced_disconnect_attempts;
                if (!transport_send(command, sizeof(command))) {
                    transport_report.error = 20;
                    return;
                }
            }
        }
#endif
        if (lease_tick >= 340u) {''')
source = replace(source, '        if (lease_tick >= 340u) {', '''#ifdef PHYSICAL_LOG_TRIAL
#ifdef FACECLAW_PHYSICAL_BATTERY
        bool log_connected = transport_report.handle != 0;
#else
        bool log_connected = transport_report.handle && physical_present_acks;
#endif
        physical_log_poll(lease_tick, log_connected,
                          transport_report.error, physical_links, physical_disconnects,
                          physical_present_acks);
#endif
#ifndef PHYSICAL_APPLICATION_IMAGE
        if (lease_tick >= PHYSICAL_RUN_TICKS) {
            physical_display_stop();
            return;
        }
#endif''')
source = replace(source, '''            physical_display_stop();
            return;
        }
#ifdef PHYSICAL_AMBIENT_LIVE''', '''#ifdef PHYSICAL_AMBIENT_LIVE''')
source = replace(source, 'void physical_watchdog_poll(void);', '''void physical_watchdog_poll(void);
#ifdef PHYSICAL_LOOP_TRACE
#include "physical-loop-trace.inc"
#define LOOP_EDGE(stage, edge) loop_edge(stage, edge)
#else
#define LOOP_EDGE(stage, edge) ((void)0)
#endif
#ifndef PHYSICAL_IDLE_TRACE
#define IDLE_EDGE(stage, edge) ((void)0)
#define IDLE_CHECK() (!(READY & RADIO_PIN) && !h4_used)
#define IDLE_CALL(stage, call) (call)
#endif
#ifdef PHYSICAL_UNDOCK_TRACE
#include "physical-undock.inc"
#endif
#ifdef PHYSICAL_LOG_TRIAL
void physical_log_poll(uint32_t tick, bool connected, uint32_t error,
                       uint32_t links, uint32_t disconnects, uint32_t presents);
bool physical_log_receive(const uint8_t *packet, size_t length);
#endif''')
source = replace(source, '        ++transport_report.interrupts;\n#ifdef FACECLAW_COLD_START',
                 '''        ++transport_report.interrupts;
#ifdef PHYSICAL_UNDOCK_TRACE
        undock_record_hci_event(packet, length);
#endif
#ifdef PHYSICAL_CONTROLLER_PROBE
        if (controller_probe_receive(packet, length)) continue;
#endif
#ifdef PHYSICAL_LOG_TRIAL
        if (physical_log_receive(packet, length)) continue;
#endif
#ifdef FACECLAW_COLD_START''')
source = replace(source, '            watchdog_at = cordio_tick;\n        }', '''            watchdog_at = cordio_tick;
        }
#ifdef PHYSICAL_UNDOCK_TRACE
        undock_poll();
#endif
#ifdef PHYSICAL_CONTROLLER_PROBE
        controller_probe_poll();
#endif''')
source = replace(source, 'volatile uint32_t forced_disconnect_attempts;',
                 '''volatile uint32_t forced_disconnect_attempts;
/* Complete PRESENT records, rejected records, panel errors, and completed
 * PRESENT acknowledgments. Index 0 is before the deliberate disconnect. */
volatile uint32_t present_diagnostics[2][4];
''')
source = replace(source, '            enum SceneResult scene_result = scene_session_record',
                 '''            const bool is_present = message.length == 1 && message.body[0] == PRESENT;
            unsigned epoch = forced_disconnect_attempts != 0;
            if (is_present) ++present_diagnostics[epoch][0];
            enum SceneResult scene_result = scene_session_record''')
source = replace(source, '            if (scene_result == SCENE_OUTPUT_ERROR) {',
                 '''            if (scene_result == SCENE_OUTPUT_ERROR) {
                if (is_present) ++present_diagnostics[epoch][2];''')
source = replace(source, '            if (scene_result == SCENE_REJECTED) {',
                 '''            if (scene_result == SCENE_REJECTED) {
                if (is_present) ++present_diagnostics[epoch][1];''')
source = replace(source, '            if (scene_result == SCENE_PRESENTED) ++physical_present_acks;',
                 '''            if (scene_result == SCENE_PRESENTED) {
                ++physical_present_acks;
                ++present_diagnostics[epoch][3];
            }''')
source = replace(source, '    for (uint32_t watchdog_at = 0;;) {',
                 '    for (uint32_t watchdog_at = 0;;) {\n        LOOP_EDGE(LOOP_TOP, 0);')
for stage, call in (
    ('WATCHDOG', '            physical_watchdog_poll();'),
    ('AMBIENT', '''        physical_ambient_live_poll(transport_report.handle && control_state.framebuffer_active
                                   && !app_suspended && transport_report.rendered);'''),
    ('LIVE_LOG', '''        physical_log_poll(lease_tick, log_connected,
                          transport_report.error, physical_links, physical_disconnects,
                          physical_present_acks);'''),
    ('HCI_READ', '        size_t length = read_packet(incoming);'),
):
    indent = ' ' * (len(call) - len(call.lstrip()))
    source = replace(source, call, f'{indent}LOOP_EDGE(LOOP_{stage}, 0);\n{call}\n'
                                   f'{indent}LOOP_EDGE(LOOP_{stage}, 1);')
source = replace(source, '        while (!(READY & RADIO_PIN) && !h4_used) {',
                 '        LOOP_EDGE(LOOP_IDLE, 0);\n        while (IDLE_CHECK()) {')
source = replace(source, '''#ifdef FACECLAW_LIVE_HCI
        transport_accepting_ingress = 0;
#endif

        uint8_t incoming[MAX_PACKET];''', '''        LOOP_EDGE(LOOP_IDLE, 1);
#ifdef FACECLAW_LIVE_HCI
        transport_accepting_ingress = 0;
#endif

        uint8_t incoming[MAX_PACKET];''')
source = replace(source, '        ++transport_report.interrupts;\n#ifdef PHYSICAL_UNDOCK_TRACE',
                 '        ++transport_report.interrupts;\n        LOOP_EDGE(LOOP_HCI_DISPATCH, 0);\n'
                 '#ifdef PHYSICAL_UNDOCK_TRACE')
idle_start = source.index('        while (IDLE_CHECK()) {')
idle_end = source.index('        LOOP_EDGE(LOOP_IDLE, 1);', idle_start)
idle = source[idle_start:idle_end]
for stage, call in (
    ('READY_TRACE', '            ready_trace_idle();'),
    ('TOUCH_PEER', '            awake_touch_poll((uint16_t)transport_report.handle);'),
    ('LEASE', '            session_expire(&control_state, lease_tick);'),
):
    idle = replace(idle, call, f'            IDLE_EDGE(IDLE_{stage}, 0);\n{call}\n'
                                   f'            IDLE_EDGE(IDLE_{stage}, 1);')
for stage, call in (
    ('WAKE_FALLBACK', 'poll_connected_touch_fallback(&frame_id, transport_report.handle != 0)'),
    ('PAIRING', 'cordio_pairing_poll(cordio_tick)'),
    ('CRYPTO', 'cordio_crypto_poll()'),
    ('SESSION', 'cordio_session_ok()'),
    ('BLANK', 'blank_released_frame(&frame_id)'),
    ('SCENE', 'scene_session_poll(scene_clock_ms, &frame_id, ble_touch_source() == 1u)'),
):
    idle = replace(idle, f'!{call}', f'!IDLE_CALL(IDLE_{stage}, {call})')
source = source[:idle_start] + idle + source[idle_end:]
save('transport.c', source)

source = (fw / 'scene-session.c').read_text()
source = replace(source, '#include "rev45-scene.h"', '#include "rev45-scene.h"\n\nvolatile uint32_t last_present_rows;')
source = replace(source, '    case 28:\n', '    case 28:\n        last_present_rows = STAGED_ROW;\n')
save('scene-session.c', source)

source = (fw / 'ble-session.c').read_text()
source = replace(source, 'static const uint8_t read_address[] = {1, 9, 0x10, 0};', '''#ifdef FACECLAW_BLE_RAM_RECOVERY
#define PHYSICAL_ADDRESS_HIGH 0xc3
#else
#define PHYSICAL_ADDRESS_HIGH 0xc2
#endif
static const uint8_t set_address[] = {1, 5, 0x20, 6, PHYSICAL_ADDRESS_LOW, 0x4b, 0x33, 0x43, 0x46, PHYSICAL_ADDRESS_HIGH};''')
source = replace(source, '15, 0xa0, 0, 0xa0, 0, 0, 0, 0,', '15, 0xa0, 0, 0xa0, 0, 0, 1, 0,')
source = replace(source, '{read_address, sizeof(read_address)}', '{set_address, sizeof(set_address)}')
source = replace(source, '''        if (length != 13 || packet[0] != 4 || packet[1] != 0x0e || packet[2] != 10
            || packet[3] == 0 || packet[4] != 9 || packet[5] != 0x10 || packet[6] != 0
            || !prepare_identity(packet + 7)) return false;''', '''        if (length != 7 || packet[0] != 4 || packet[1] != 0x0e || packet[2] != 4
            || packet[3] == 0 || packet[4] != 5 || packet[5] != 0x20 || packet[6] != 0
            || !prepare_identity(set_address + 4)) return false;''')
source = replace(source, '    uint8_t serial[14];\n} board_identity __attribute__((section(".board_identity"), used));',
                 '    uint8_t serial[15];\n} board_identity = {PHYSICAL_ROLE, "FCG2RAMLINK005"};')
source = source.replace("sizeof(board_identity.serial)", "14u")
source = replace(source, 'static bool restore_privacy;', 'static bool restore_privacy, resolving_configured;')
source = replace(source, '    ble_startup_step = COMMAND_COUNT;\n    return transport_send(adv_enable, sizeof(adv_enable));',
                 """    if (!ble_diagnostic_only && !resolving_configured && cordio_bond_load()
        && cordio_bond_privacy_commands(add_resolving_entry, enable_resolution)) {
        resolving_configured = restore_privacy = true;
        ble_startup_step = COMMAND_COUNT - 2;
        return transport_send(add_resolving_entry, sizeof(add_resolving_entry));
    }
    ble_startup_step = COMMAND_COUNT;
    return transport_send(adv_enable, sizeof(adv_enable));""")
source = replace(source, 'bool ble_is_prelude(', '''#ifdef PHYSICAL_LOG_TRIAL
#include "physical-live-log.inc"
#endif

bool ble_is_prelude(''')
save('ble-session.c', source)

source = (fw / 'startup.c').read_text()
stack_limit_guard = '#if defined(FACECLAW_REV45_RAM_TEST) || defined(FACECLAW_STIMER_WAKE_TEST)'
source = replace(source, stack_limit_guard + '\n        "ldr r0, =bss_end',
                 stack_limit_guard + ' || defined(FACECLAW_TRANSPORT_SMOKE)\n        "ldr r0, =bss_end')
save('startup.c', source)

source = (prior / 'itcm.ld').read_text()
source = replace(source, '0x2007c000, LENGTH = 3K', '0x2007a000, LENGTH = 11K')
source = replace(source, 'stack_top - 1024', 'stack_top - 3072')
save('itcm.ld', source)
