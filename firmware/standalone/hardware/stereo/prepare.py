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
first = source.index('static uint32_t exchange_header')
last = source.index('static bool accept_connection')
source = source[:first] + '#include "physical-hci.inc"\n\n' + source[last:]
source = source.replace('#define MAX_PACKET 255u', '#define MAX_PACKET 260u')
source = replace(source, 'static volatile uint32_t cordio_tick;', '''static volatile uint32_t cordio_tick;
#ifdef PHYSICAL_HCI_READ_TRACE
static uint32_t hci_read_tick(void)
{
    return cordio_tick;
}
#endif''')
source = replace(source, 'return write_packet(packet, sizeof(packet));',
                 'return transport_send(packet, sizeof(packet));')
source = replace(source, '    if (!(POWER_STATUS & IOM6_POWER)) {',
                 '    for (unsigned wait = 0; wait < 1800000 && !(POWER_STATUS & IOM6_POWER); ++wait) {}\n'
                 '    if (!(POWER_STATUS & IOM6_POWER)) {')
source = replace(source, '    MMIO(0x40010174) = 0x103; /* Pin93 output, controller reset. */',
                 '''    MMIO(0x40010174) = 0x183;
    MMIO(0x40010254) = 0x183;
    MMIO(0x4001003c) = 0x93;
    MMIO(0x400100f4) = 1;
    MMIO(0x400100f8) = 1;
    MMIO(0x400100fc) = 0x10;
    MMIO(0x40010220) = 0x183;
    MMIO(0x40010228) = 1;''')
source = replace(source, '    MMIO(0xe000e104) = 1u << (59 - 32);',
                 '    MMIO(0x40010468) = 1u << 8;')
source = replace(source, '    MMIO(0xe000e014) = 999;', '    MMIO(0xe000e014) = 383999;')
source = source.replace('MMIO(0xe000e014) = 9999;', 'MMIO(0xe000e014) = 2499999;')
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
source = replace(source, '        ++received;', '')
source = replace(source, '''        if (!length) {
            transport_report.error = 3;
            return;
        }''', '''        if (!length) continue;
        ++transport_report.interrupts;''')
source = replace(source, '    transport_report.handle = handle;', '    transport_report.handle = handle;\n    ++physical_links;')
source = replace(source, 'volatile struct TransportReport transport_report;',
                 'volatile struct TransportReport transport_report;\nvolatile uint32_t physical_links, physical_disconnects;')
source = replace(source, '            transport_report.handle = 0;', '            transport_report.handle = 0;\n            ++physical_disconnects;')
source = replace(source, 'volatile uint32_t physical_links, physical_disconnects;',
                 'volatile uint32_t physical_links, physical_disconnects, physical_acks, physical_present_acks;')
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
#ifdef PHYSICAL_UNDOCK_TRACE
#include "physical-undock.inc"
#endif
#ifdef PHYSICAL_LOG_TRIAL
void physical_log_poll(uint32_t tick, bool connected, uint32_t error,
                       uint32_t links, uint32_t disconnects, uint32_t presents);
bool physical_log_receive(const uint8_t *packet, size_t length);
bool physical_log_restart(void);
#endif''')
source = replace(source, '        ++transport_report.interrupts;\n#ifdef FACECLAW_COLD_START',
                 '''        ++transport_report.interrupts;
#ifdef PHYSICAL_UNDOCK_TRACE
        undock_record_hci_event(packet, length);
#endif
#ifdef PHYSICAL_LOG_TRIAL
        if (physical_log_receive(packet, length)) continue;
#endif
#ifdef FACECLAW_COLD_START''')
source = replace(source, '            watchdog_at = cordio_tick;\n        }', '''            watchdog_at = cordio_tick;
        }
#ifdef PHYSICAL_UNDOCK_TRACE
        undock_poll();
#endif''')
source = replace(source, '            if (!ble_restart_advertising()) {', '''#ifdef PHYSICAL_LOG_TRIAL
            if (!physical_log_restart()) {
#else
            if (!ble_restart_advertising()) {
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
save('transport.c', source)

source = (fw / 'scene-session.c').read_text()
source = replace(source, '#include "rev45-scene.h"', '#include "rev45-scene.h"\n\nvolatile uint32_t last_present_rows;')
source = replace(source, '    case 28:\n', '    case 28:\n        last_present_rows = STAGED_ROW;\n')
save('scene-session.c', source)

source = (fw / 'ble-session.c').read_text()
source = replace(source, 'static const uint8_t read_address[] = {1, 9, 0x10, 0};', '''static const uint8_t set_address[] = {1, 5, 0x20, 6, PHYSICAL_ADDRESS_LOW, 0x4b, 0x33, 0x43, 0x46, 0xc2};''')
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
                 """    if (!resolving_configured && cordio_bond_load()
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

source = (fw / 'cordio-session.c').read_text()
source = replace(source, 'link.localAddrType = DM_ADDR_PUBLIC;', 'link.localAddrType = DM_ADDR_RANDOM;')
source = replace(source, 'static bool restoring, captured_ltk, captured_irk;',
                 'static bool restoring, captured_ltk, captured_irk;\n'
                 'volatile uint32_t physical_reencrypted, physical_bonds;')
source = replace(source, '        if (restoring) {\n            if (encrypted',
                 '        if (restoring) {\n            if (encrypted) ++physical_reencrypted;\n            if (encrypted')
source = replace(source, '            cordio_bond_write(candidate_ltk, candidate_identity.key, candidate_identity.addrType,',
                 '            ++physical_bonds;\n            cordio_bond_write(candidate_ltk, candidate_identity.key, candidate_identity.addrType,')
save('cordio-session.c', source)

source = (fw / 'cordio-bond-fixture.c').read_text()
start = source.index('/* This address')
stop = source.index('bool cordio_bond_load')
source = source[:start] + """/* The physical trial preserves the bond only while the RAM image runs. */
#define VALID_TAG UINT32_C(0x31444e42)
enum { LTK = 0, IRK = 16, PEER_TYPE = 32, PEER = 33, RECORD_SIZE = 39 };
static uint8_t bond[RECORD_SIZE];
static bool valid;
static volatile struct {
    uint32_t tag, crc;
    uint8_t record[RECORD_SIZE];
} retained;
static volatile uint32_t *const tag = &retained.tag;
static volatile uint32_t *const crc = &retained.crc;
static volatile uint8_t *const record = retained.record;

""" + source[stop:]
save('cordio-bond-fixture.c', source)

source = (fw / 'startup.c').read_text()
stack_limit_guard = '#if defined(FACECLAW_REV45_RAM_TEST) || defined(FACECLAW_STIMER_WAKE_TEST)'
source = replace(source, stack_limit_guard + '\n        "ldr r0, =bss_end',
                 stack_limit_guard + ' || defined(FACECLAW_TRANSPORT_SMOKE)\n        "ldr r0, =bss_end')
save('startup.c', source)

source = (prior / 'itcm.ld').read_text()
source = replace(source, '0x2007c000, LENGTH = 3K', '0x2007a000, LENGTH = 11K')
source = replace(source, 'stack_top - 1024', 'stack_top - 3072')
save('itcm.ld', source)

source = (prior / 'panel-probe.c').read_text()
source = source[:source.index('#if !defined(FACECLAW_PANEL_FULL_BORDER)\nstatic void pattern')]
source = source.replace('static uint8_t canvas[WIDTH * HEIGHT]', 'static uint8_t frames[WIDTH * HEIGHT]')
start = source.index('void panel_delay')
stop = source.index('static bool command', start)
source = source[:start] + '''#if defined(PHYSICAL_PANEL_TIMING) || defined(PHYSICAL_PANEL_XTAL_DELAYS)
#include "panel-clock.inc"
#endif
#ifndef PHYSICAL_PANEL_XTAL_DELAYS
void panel_delay(unsigned ms)
{
    volatile uint32_t *counter = (volatile uint32_t *)0xe0001004u;
    REG(0xe000edfc) |= 1u << 24;
    REG(0xe0001000) |= 1u;
    uint32_t started = *counter;
    uint32_t cycles = ms * 250000u;
    for (uint32_t wait = 0; wait < cycles && *counter - started < cycles; ++wait) {}
}
#endif

''' + source[stop:]
for delay in (3, 4):
    source = replace(source, f'    panel_delay({delay});', f'    if (!panel_wait({delay})) return false;')
pins = source[source.index('static void pins'):]
pins = pins.replace('static void pins(void)', 'static void panel_pins(void)')
pins = pins.replace('    GPIO_PIN(22) = 0x4200;\n    GPIO_PIN(23) = 0x4200;\n', '')
source = source[:source.index('static void pins')] + pins
source += '''
static uint8_t staging[WIDTH * HEIGHT] __attribute__((section(".staging"), aligned(16)));
static uint8_t *front = frames, *back = staging;
static bool active;
static bool pmic_ready;
#ifdef PHYSICAL_AMBIENT_LIVE
static uint16_t ambient_scene_gain;
static uint16_t physical_ambient_pixel_gain(uint16_t gain);
#endif
volatile uint32_t physical_visible_checksum;

#ifdef FACECLAW_PHYSICAL_BATTERY
#include "physical-battery.inc"
#endif

bool display_start(void)
{
    panel_report.board = REG(0x2007763c);
    if ((panel_report.board & 0xffffu) != 0x0501u) return false;
    PADKEY = 0x73;
    GPIO_PIN(22) = GPIO_PIN(23) = 0x4200;
    PADKEY = 0;
    POWER |= 1u << 8;
    unsigned wait = MAX_WAIT;
    while (!(PWR_STATUS & (1u << 8)) && --wait) {}
    if (!wait) return false;
    IOM(0x118) = 0x773b2201u;
    IOM(0x11c) = (IOM(0x11c) & ~1u) | 0x10;
    IOM(0x200) = 0;
    IOM(0x2c0) = 0x3f270;
    IOM(0x2c4) = 0x6b;
    uint8_t status;
    pmic_ready = iom_read(0x0434, &status);
    if (pmic_ready) feed_existing_watchdog();
#ifdef FACECLAW_PHYSICAL_BATTERY
    uint8_t percentage, charging;
    (void)physical_battery_sample(&percentage, &charging);
#endif
    return pmic_ready;
}

void physical_watchdog_poll(void)
{
    if (pmic_ready) feed_existing_watchdog();
}

#ifdef PHYSICAL_POWER_STATUS
bool physical_read_power_status(uint8_t status[4])
{
    /* Read pointers only: VBUS, charging state, charger error reason and sensor. */
    return pmic_ready && iom_read(0x0207u, status) && iom_read(0x0334u, status + 1)
        && iom_read(0x0336u, status + 2) && iom_read(0x0337u, status + 3);
}
#endif

#ifdef PHYSICAL_UNDOCK_TRACE
bool physical_read_vbus_event(uint8_t *events, uint8_t *vbus)
{
    /* EVENTSVBUSIN0SET is readable. Leave event latches untouched. */
    return pmic_ready && iom_read(0x0016u, events) && iom_read(0x0207u, vbus);
}
#endif

#ifdef PHYSICAL_PANEL_TIMING
#include "panel-timing.inc"
#endif

static bool enable_panel(void)
{
    if (active) return true;
#ifdef PHYSICAL_PANEL_TIMING
    panel_timing_begin();
#endif
    panel_pins();
    changed = 0;
    buck_on = switch_on = false;
    if (power_on() && panel_wait(3)) {
        RESET_SET = 1u << 14;
        if (!panel_wait(15)) {
            power_off();
            return false;
        }
        REG(0x40010444) = 1u << 4;
#ifdef PHYSICAL_PANEL_TIMING
        panel_timing_record(PANEL_POWER, panel_timing_started);
#endif
        panel_configure(0);
        if (panel_start()) {
            active = true;
            return true;
        }
    }
    power_off();
    return false;
}

void physical_display_stop(void)
{
#ifdef PHYSICAL_AMBIENT_LIVE
    ambient_scene_gain = 0;
    panel_discard_staged();
#endif
    if (!active) return;
    (void)panel_present_gain(front, 0);
    power_off();
    active = false;
}

#ifdef PHYSICAL_TOUCH_LOCAL_PANEL_OFF
volatile struct {
    uint32_t off_checks, on_checks, off_status, on_status;
} physical_local_panel_power_report;

bool physical_display_confirm_power(bool enabled)
{
    uint8_t buck, load_switch;
    if (!pmic_read(0x0434, &buck) || !pmic_read(0x0804, &load_switch)) return false;
    uint32_t status = (uint32_t)buck << 8 | load_switch;
    if (enabled) {
        physical_local_panel_power_report.on_status = status;
        if (!active || (status & 0x040cu) != 0x0404u) return false;
        ++physical_local_panel_power_report.on_checks;
    } else {
        physical_local_panel_power_report.off_status = status;
        if (active || (status & 0x040cu) != 0) return false;
        ++physical_local_panel_power_report.off_checks;
    }
    return true;
}

bool physical_display_cycle_off(void)
{
    physical_display_stop();
    return panel_report.cleanup == 1 && panel_wait(30) && physical_display_confirm_power(false);
}
#endif

static bool show(const uint8_t *pixels, uint16_t gain)
{
    if (!gain && !active) return true;
    if (!enable_panel()) return false;
#ifdef PHYSICAL_PANEL_TIMING
    uint32_t frame_started = panel_timing_now();
#endif
#ifdef PHYSICAL_AMBIENT_LIVE
    panel_discard_staged();
    if (!panel_present_gain(pixels, physical_ambient_pixel_gain(gain))) return false;
    ambient_scene_gain = gain;
#else
    if (!panel_present_gain(pixels, (gain * 272u + 512u) / 1024u)) return false;
#endif
#ifdef PHYSICAL_PANEL_TIMING
    panel_timing_finish(frame_started);
#endif
    ++panel_report.frames;
    if (gain) physical_visible_checksum = panel_payload_signature;
    return true;
}

bool display_submit(bool visible, uint32_t id)
{
    (void)id;
    if (visible) return show(front, 1024);
    physical_display_stop();
    return true;
}

struct SceneSurface display_scene_surface(bool right)
{
    return (struct SceneSurface){back, WIDTH, HEIGHT, WIDTH, right};
}

void display_scene_seed(bool from_front)
{
    for (size_t i = 0; i < WIDTH * HEIGHT; ++i) back[i] = from_front ? front[i] : 0;
}

bool display_scene_gain(uint16_t gain)
{
    return show(front, gain);
}

bool display_present_scene_gain(uint32_t id, uint16_t gain)
{
    (void)id;
    if (!show(back, gain)) return false;
    uint8_t *previous = front;
    front = back;
    back = previous;
    return true;
}
'''
display = (fw / 'display.c').read_text()
first = display.index('static bool expand_band')
last = display.index('struct SceneSurface display_scene_surface', first)
source += display[first:last]
source += '\n#ifdef PHYSICAL_AMBIENT_DISPLAY\n#include "physical-ambient-display.inc"\n#endif\n'
save('display-physical.c', source)
