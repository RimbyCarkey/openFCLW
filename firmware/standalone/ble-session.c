#include "ble-session.h"
#ifdef FACECLAW_INPUT_FIXTURE
static struct MicStream mic_stream;
#endif
#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_PHYSICAL_AUDIO_REPLAY) || defined(FACECLAW_PHYSICAL_AUDIO_LIVE)
static bool mixed_mic_active;
static uint8_t mixed_mic_counter;
static bool render_subscribed;
#endif
#ifdef FACECLAW_PHYSICAL_AUDIO_REPLAY
#include "audio-replay-data.h"
_Static_assert(sizeof(audio_replay) == MIC_LC3_BYTES, "Expected five encoded frames");
volatile uint32_t physical_audio_replay_report[3]; /* starts, stops, notifications */
static uint32_t audio_replay_next_ms;
#endif
#ifdef FACECLAW_PHYSICAL_AUDIO_LIVE
#include "gx8002-live.h"
#ifdef PHYSICAL_WAKE_WORD
#include "wake-word.h"
#endif
volatile uint32_t physical_live_mic_sent;
#endif
#ifdef FACECLAW_CORDIO_SESSION
#include "cordio-session.h"
#endif
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
#include "cordio-bond-fixture.h"
#endif
#ifdef FACECLAW_LIVE_HCI
#include "session-controls.h"
#endif

/* Bounded session fixture. The controller and air link live in Blackwall. */
#define CCCD_HANDLE 0x0046u
#define SERVICE_HANDLE 0x0040u
#define ATT_DEFAULT_MTU 23u
#ifdef FACECLAW_LIVE_HCI
#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_PHYSICAL_AUDIO_MTU)
#define ATT_MTU 220u
#else
#define ATT_MTU 64u
#endif
#define EVENT_MASK_LOW 16u /* Disconnection Complete */
#else
#define ATT_MTU ATT_DEFAULT_MTU
#define EVENT_MASK_LOW 0u
#endif
#if defined(FACECLAW_BATTERY_FIXTURE) || defined(FACECLAW_PHYSICAL_BATTERY) || defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_AWAKE_TOUCH) || defined(FACECLAW_PHYSICAL_AUDIO_MTU) || defined(FACECLAW_FULL_PANEL)
#define RESPONSE_LIMIT ATT_MTU
static uint16_t peer_mtu = ATT_DEFAULT_MTU;
#ifdef FACECLAW_ACK_HISTORY
uint16_t ble_peer_att_mtu(void) { return peer_mtu; }
#endif
#ifdef FACECLAW_PHYSICAL_AUDIO_MTU
volatile uint32_t physical_audio_mtu_report[2]; /* central request, effective MTU */
#endif
#else
#define RESPONSE_LIMIT ATT_DEFAULT_MTU
#endif
#ifdef FACECLAW_BATTERY_FIXTURE
static volatile uint32_t battery_fixture;

static bool battery_sample(uint8_t *percentage, uint8_t *charging)
{
    uint32_t sample = battery_fixture;
    *percentage = (uint8_t)sample;
    *charging = (uint8_t)((sample >> 8) & 1u);
    return (sample & 0x10000u) && !(sample & ~0x101ffu) && *percentage <= 100;
}
#elif defined(FACECLAW_PHYSICAL_BATTERY)
bool physical_battery_sample(uint8_t *percentage, uint8_t *charging);
bool physical_battery_docked(void);
#define battery_sample physical_battery_sample
#endif
#ifdef FACECLAW_CASE_BATTERY_TELEMETRY
#include "case-battery-telemetry.h"
#endif
#define UUID(tail, group) 0x##tail, 0x##group, 0x2e, 0xc7, 0x8a, 0x0e, 0x73, 0x90, \
                  0xe1, 0x11, 0xc2, 0x08, 0x60, 0x27, 0x00, 0x00

static const uint8_t reset[] = {1, 0x03, 0x0c, 0};
#ifdef FACECLAW_ACCESSORY_LINK_FIXTURE
#define ADVERTISING_REPORT_MASK 2u
#else
#define ADVERTISING_REPORT_MASK 0u
#endif
/* Enable LE Meta at the controller and Connection Complete in its LE mask. */
#ifdef FACECLAW_CORDIO_SESSION
static const uint8_t event_mask[] = {1, 0x01, 0x0c, 8, EVENT_MASK_LOW | 128, 0, 0, 0, 0, 0, 0, 0x20};
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
/* Enhanced Connection Complete reports the identity of a resolved peer. */
static const uint8_t le_event_mask[] = {1, 0x01, 0x20, 8, 16 | ADVERTISING_REPORT_MASK, 2, 0, 0, 0, 0, 0, 0};
#else
static const uint8_t le_event_mask[] = {1, 0x01, 0x20, 8, 17 | ADVERTISING_REPORT_MASK, 0, 0, 0, 0, 0, 0, 0};
#endif
#else
static const uint8_t event_mask[] = {1, 0x01, 0x0c, 8, EVENT_MASK_LOW, 0, 0, 0, 0, 0, 0, 0x20};
static const uint8_t le_event_mask[] = {1, 0x01, 0x20, 8, 1 | ADVERTISING_REPORT_MASK, 0, 0, 0, 0, 0, 0, 0};
#endif
#ifdef FACECLAW_FRESH_BOARD_ADC
bool ble_diagnostic_only;
#endif
static const uint8_t adv_parameters[] = {
    1, 0x06, 0x20, 15, 0xa0, 0, 0xa0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 0,
};
#ifdef FACECLAW_PAIR_DISCOVERY
/* Provisioned by the board fixture outside volatile application state. */
static volatile const struct {
    uint8_t role;
    uint8_t serial[14];
} board_identity __attribute__((section(".board_identity"), used));
static const uint8_t read_address[] = {1, 9, 0x10, 0};
static uint8_t adv_data[36];
static uint8_t scan_response[36];

static bool prepare_identity(const uint8_t *address)
{
#ifdef FACECLAW_CORDIO_SESSION
    cordio_session_address(address);
#endif
    const uint8_t role = board_identity.role;
    if (role != 'L' && role != 'R') return false;
#ifdef FACECLAW_FRESH_BOARD_ADC
    if (ble_diagnostic_only) {
#ifdef FACECLAW_BLE_RAM_RECOVERY
        const uint8_t diagnostic[] = {
            19, 2, 1, 6, 15, 9, 'o', 'p', 'e', 'n', 'F', 'C', 'L', 'W', ' ', role, ' ', 'O', 'T', 'A',
        };
#else
        const uint8_t diagnostic[] = {
            20, 2, 1, 6, 16, 9, 'o', 'p', 'e', 'n', 'F', 'C', 'L', 'W',
            ' ', role, ' ', 'b', 'o', 'a', 'r', 'd',
        };
#endif
        for (size_t i = 0; i < sizeof(diagnostic); ++i) adv_data[4 + i] = diagnostic[i];
        adv_data[0] = 1;
        adv_data[1] = 8;
        adv_data[2] = 0x20;
        adv_data[3] = 32;
        scan_response[0] = 1;
        scan_response[1] = 9;
        scan_response[2] = 0x20;
        scan_response[3] = 32;
        return true;
    }
#endif
    const uint8_t prefix[] = {1, 8, 0x20, 32, 28, 2, 1, 6, 24, 0xff, 'E', 'R'};
    const uint8_t name[] = {1, 9, 0x20, 32, 20, 19, 9,
                            'E', 'v', 'e', 'n', ' ', 'G', '2', '_', '0', '_', role, '_'};
    const uint8_t hex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < sizeof(prefix); ++i) adv_data[i] = prefix[i];
    for (size_t i = 0; i < sizeof(name); ++i) scan_response[i] = name[i];
    for (size_t i = 0; i < sizeof(board_identity.serial); ++i) {
        uint8_t digit = board_identity.serial[i];
        if (!((digit >= '0' && digit <= '9') || (digit >= 'A' && digit <= 'Z'))) return false;
        adv_data[sizeof(prefix) + i] = digit;
    }
    for (size_t i = 0; i < 6; ++i) adv_data[26 + i] = address[i];
    adv_data[32] = 1;
    for (size_t i = 0; i < 3; ++i) {
        uint8_t octet = address[2 - i];
        scan_response[19 + 2 * i] = hex[octet >> 4];
        scan_response[20 + 2 * i] = hex[octet & 15];
    }
    return true;
}
#else
static const uint8_t adv_data[36] = {
    1, 0x08, 0x20, 32, 21, 2, 1, 6, 17, 7, UUID(50, 54),
};
#endif
static const uint8_t adv_enable[] = {1, 0x0a, 0x20, 1, 1};
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
static uint8_t add_resolving_entry[43];
static uint8_t enable_resolution[5];
static bool restore_privacy;
#endif
static const struct {
    const uint8_t *bytes;
    size_t length;
} commands[] = {
    {reset, sizeof(reset)},
    {event_mask, sizeof(event_mask)},
    {le_event_mask, sizeof(le_event_mask)},
#ifdef FACECLAW_PAIR_DISCOVERY
    {read_address, sizeof(read_address)},
#endif
    {adv_parameters, sizeof(adv_parameters)},
    {adv_data, sizeof(adv_data)},
#ifdef FACECLAW_PAIR_DISCOVERY
    {scan_response, sizeof(scan_response)},
#endif
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
    {add_resolving_entry, sizeof(add_resolving_entry)},
    {enable_resolution, sizeof(enable_resolution)},
#endif
    {adv_enable, sizeof(adv_enable)},
};

#define COMMAND_COUNT (sizeof(commands) / sizeof(commands[0]))

uint32_t ble_startup_step;
bool ble_notifications_enabled;

bool ble_startup_receive(const uint8_t *packet, size_t length)
{
    static const uint8_t active_event[] = {4, 0xff, 1, 1};
    size_t step = ble_startup_step;
    if (step == 0) {
        if (length != sizeof(active_event) || packet[0] != active_event[0]
            || packet[1] != active_event[1] || packet[2] != active_event[2]
            || packet[3] != active_event[3]) {
            return false;
        }
    }
#ifdef FACECLAW_PAIR_DISCOVERY
    else if (step == 4) {
        if (length != 13 || packet[0] != 4 || packet[1] != 0x0e || packet[2] != 10
            || packet[3] == 0 || packet[4] != 9 || packet[5] != 0x10 || packet[6] != 0
            || !prepare_identity(packet + 7)) return false;
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
        restore_privacy =
#ifdef FACECLAW_FRESH_BOARD_ADC
            !ble_diagnostic_only &&
#endif
            cordio_bond_load() && cordio_bond_privacy_commands(add_resolving_entry, enable_resolution);
#endif
    }
#endif
    else if (step > COMMAND_COUNT || length != 7 || packet[0] != 4
               || packet[1] != 0x0e || packet[2] != 4 || packet[3] == 0
               || packet[4] != commands[step - 1].bytes[1]
               || packet[5] != commands[step - 1].bytes[2] || packet[6] != 0) {
        return false;
    }
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
    if (!restore_privacy && step < COMMAND_COUNT && commands[step].bytes == add_resolving_entry) step += 2;
#endif
    ble_startup_step = (uint32_t)(step + 1);
#ifdef FACECLAW_FRESH_BOARD_ADC
    if (step < COMMAND_COUNT && ble_diagnostic_only && commands[step].bytes == adv_parameters) {
        /* ADV_SCAN_IND: scannable, nonconnectable, and no saved-pair identity. */
        uint8_t parameters[sizeof(adv_parameters)];
        for (size_t i = 0; i < sizeof(parameters); ++i) parameters[i] = adv_parameters[i];
#ifndef FACECLAW_BLE_RAM_RECOVERY
        parameters[8] = 2;
#endif
        return transport_send(parameters, sizeof(parameters));
    }
#endif
    return step == COMMAND_COUNT || transport_send(commands[step].bytes, commands[step].length);
}

bool ble_is_ready(void)
{
    return ble_startup_step == COMMAND_COUNT + 1;
}

static uint16_t u16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | (bytes[1] << 8));
}

static bool reply(uint16_t connection, const uint8_t *att, size_t length)
{
    uint8_t packet[9 + RESPONSE_LIMIT];
    packet[0] = 2;
    packet[1] = (uint8_t)connection;
    packet[2] = (uint8_t)(connection >> 8);
    packet[3] = (uint8_t)(length + 4);
    packet[4] = 0;
    packet[5] = (uint8_t)length;
    packet[6] = 0;
    packet[7] = 4;
    packet[8] = 0;
    for (size_t i = 0; i < length; ++i) {
        packet[9 + i] = att[i];
    }
    return transport_send(packet, length + 9);
}

bool ble_att_receive(uint16_t connection, const uint8_t *att, size_t length)
{
    uint8_t op = att[0];
    uint16_t first = length >= 3 ? u16(att + 1) : 0;
    uint16_t last = length >= 5 ? u16(att + 3) : 0;
    bool range = first != 0 && first <= last;

    switch (op) {
    case 0x02: /* Exchange MTU */
        if (length == 3 && first >= ATT_DEFAULT_MTU) {
            static const uint8_t mtu[] = {3, ATT_MTU, 0};
#if defined(FACECLAW_BATTERY_FIXTURE) || defined(FACECLAW_PHYSICAL_BATTERY) || defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_AWAKE_TOUCH) || defined(FACECLAW_PHYSICAL_AUDIO_MTU) || defined(FACECLAW_FULL_PANEL)
            peer_mtu = first < ATT_MTU ? first : ATT_MTU;
#ifdef FACECLAW_PHYSICAL_AUDIO_MTU
            physical_audio_mtu_report[0] = first;
            physical_audio_mtu_report[1] = peer_mtu;
#endif
#endif
            return reply(connection, mtu, sizeof(mtu));
        }
        break;
    case 0x10: /* Read By Group Type (primary service). */
        if (length == 7 && range && u16(att + 5) == 0x2800) {
            static const uint8_t services[][22] = {
                {0x11, 20, SERVICE_HANDLE, 0, CCCD_HANDLE, 0, UUID(50, 54)},
#ifdef FACECLAW_LIVE_HCI
                {0x11, 20, 0x48, 0, 0x4b, 0, UUID(50, 64)},
#endif
            };
            for (size_t i = 0; i < sizeof(services) / sizeof(services[0]); ++i) {
                uint16_t handle = services[i][2];
                if (first <= handle && handle <= last) {
                    return reply(connection, services[i], sizeof(services[i]));
                }
            }
        }
        break;
    case 0x08: /* Read By Type (one characteristic declaration fits at MTU 23). */
        if (length == 7 && range && u16(att + 5) == 0x2803) {
            static const uint8_t declarations[][23] = {
                {9, 21, 0x41, 0, 0x04, BLE_WRITE_HANDLE, 0, UUID(01, 54)},
                {9, 21, 0x44, 0, 0x10, BLE_NOTIFY_HANDLE, 0, UUID(02, 54)},
#ifdef FACECLAW_LIVE_HCI
                {9, 21, 0x49, 0, 0x10, 0x4a, 0, UUID(02, 64)},
#endif
            };
            for (size_t i = 0; i < sizeof(declarations) / sizeof(declarations[0]); ++i) {
                uint16_t handle = declarations[i][2];
                if (first <= handle && handle <= last) {
                    return reply(connection, declarations[i], sizeof(declarations[i]));
                }
            }
        }
        break;
    case 0x04: /* Find Information (the notification configuration descriptor). */
        if (length == 5 && range && first <= CCCD_HANDLE && CCCD_HANDLE <= last) {
            static const uint8_t descriptor[] = {5, 1, CCCD_HANDLE, 0, 2, 0x29};
            return reply(connection, descriptor, sizeof(descriptor));
        }
#ifdef FACECLAW_LIVE_HCI
        if (length == 5 && range && first <= 0x4b && 0x4b <= last) {
            static const uint8_t render_descriptor[] = {5, 1, 0x4b, 0, 2, 0x29};
            return reply(connection, render_descriptor, sizeof(render_descriptor));
        }
#endif
        break;
    case 0x12: /* Write Request (CCCD). */
        if (length == 5 && last <= 1 && (first == CCCD_HANDLE
#ifdef FACECLAW_LIVE_HCI
            || first == 0x4b
#endif
        )) {
            static const uint8_t written[] = {0x13};
            if (first == CCCD_HANDLE) ble_notifications_enabled = last == 1;
#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_PHYSICAL_AUDIO_REPLAY) || defined(FACECLAW_PHYSICAL_AUDIO_LIVE)
            else render_subscribed = last == 1;
#endif
            return reply(connection, written, sizeof(written));
        }
        break;
    default:
        /* Unhandled ATT commands have no response. */
        if (op & 0x40) {
            return true;
        }
        break;
    }
    bool discovery = op == 0x10 || op == 0x08 || op == 0x04;
    uint8_t error[] = {1, op, (uint8_t)first, (uint8_t)(first >> 8),
                       discovery ? 0x0a : op == 0x12 ? 0x13 : 0x06};
    return reply(connection, error, sizeof(error));
}

#ifdef FACECLAW_LIVE_HCI
uint8_t ble_touch_source(void)
{
#ifdef FACECLAW_PAIR_DISCOVERY
    return board_identity.role == 'L' ? 0 : 1;
#else
    return 1;
#endif
}

bool ble_restart_advertising(void)
{
#if defined(FACECLAW_BATTERY_FIXTURE) || defined(FACECLAW_PHYSICAL_BATTERY) || defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_AWAKE_TOUCH) || defined(FACECLAW_PHYSICAL_AUDIO_MTU) || defined(FACECLAW_FULL_PANEL)
    peer_mtu = ATT_DEFAULT_MTU;
#endif
    ble_notifications_enabled = false;
#ifdef FACECLAW_INPUT_FIXTURE
    mic_stream.active = false;
#endif
#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_PHYSICAL_AUDIO_REPLAY) || defined(FACECLAW_PHYSICAL_AUDIO_LIVE)
    render_subscribed = false;
    mixed_mic_active = false;
    mixed_mic_counter = 0;
#endif
    ble_startup_step = COMMAND_COUNT;
    return transport_send(adv_enable, sizeof(adv_enable));
}

bool ble_is_prelude(const uint8_t *tpl, size_t length)
{
    static const uint8_t body[] = {
        8, 2, 0x10, 0x9c, 1, 0x22, 0x0a, 0x1a, 8, 0x12, 6, 0x12, 4, 8, 0, 0x10, 0,
    };
    if (length != 8 + sizeof(body) + 2 || tpl[0] != 0xaa || tpl[1] != 0x21
        || tpl[3] != sizeof(body) + 2 || tpl[4] != 1 || tpl[5] != 1 || tpl[6] != 1 || tpl[7] != 0x20) {
        return false;
    }
    for (size_t i = 0; i < sizeof(body); ++i) {
        if (body[i] != tpl[8 + i]) return false;
    }
    return u16(tpl + 8 + sizeof(body)) == faceclaw_crc(body, sizeof(body));
}

static bool send_tpl(uint16_t connection, uint8_t sequence, uint8_t sid, uint8_t flag,
                     const uint8_t *body, size_t length)
{
    uint8_t value[RESPONSE_LIMIT];
    value[0] = 0x1b;
    value[1] = BLE_NOTIFY_HANDLE;
    value[2] = 0;
    value[3] = 0xaa;
    value[4] = 0x12;
    value[5] = sequence;
    value[6] = (uint8_t)(length + 2);
    value[7] = 1;
    value[8] = 1;
    value[9] = sid;
    value[10] = flag;
    for (size_t i = 0; i < length; ++i) value[11 + i] = body[i];
    uint16_t checksum = faceclaw_crc(body, length);
    value[11 + length] = (uint8_t)checksum;
    value[12 + length] = (uint8_t)(checksum >> 8);
    return reply(connection, value, 13 + length);
}

static bool reply_tpl(uint16_t connection, uint8_t sequence, uint8_t sid,
                      const uint8_t *body, size_t length)
{
    return send_tpl(connection, sequence, sid, 0, body, length);
}

#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_AWAKE_TOUCH)
static bool input_link_ready(uint16_t connection, size_t body_length)
{
    return connection && ble_notifications_enabled && board_identity.role == 'R'
        && peer_mtu >= 13 + body_length;
}

static bool notify_system_event(uint16_t connection, uint8_t event, uint8_t source)
{
    const uint8_t body[] = {8, 2, 0x6a, 6, 0x1a, 4, 8, event, 16, source};
    return !input_link_ready(connection, sizeof(body))
        || send_tpl(connection, 0, 0xe0, 1, body, sizeof(body));
}

bool ble_notify_foreground_touch(uint16_t connection, uint8_t source, uint8_t event)
{
    if (source > 1 || (event > 3 && event != 9 && event != 10 && event != 11)) return true;
    return notify_system_event(connection, event, source == 0 ? 3 : 1);
}
#endif

#ifdef FACECLAW_INPUT_FIXTURE
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
bool ble_notify_keyboard(uint16_t connection, const uint8_t *record, uint8_t size)
{
    uint8_t body[7 + 120];
    const uint8_t header[] = {8, 3, 16, 0, 0x9a, 8, size};
    for (unsigned i = 0; i < sizeof(header); ++i) body[i] = header[i];
    if (size > sizeof(body) - 7 || !input_link_ready(connection, size + 7u)) return true;
    for (unsigned i = 0; i < size; ++i) body[7 + i] = record[i];
    return send_tpl(connection, 0, 9, 1, body, size + 7u);
}
#endif
#endif

#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_PHYSICAL_AUDIO_REPLAY) || defined(FACECLAW_PHYSICAL_AUDIO_LIVE)
#ifdef PHYSICAL_AUDIO_LATENCY_ZERO
static bool request_audio_latency_zero(uint16_t connection)
{
    /* LE signaling CID 5. Keep the observed 15 ms interval and 5 s timeout. */
    static uint8_t identifier;
    if (++identifier == 0) ++identifier;
    const uint8_t packet[] = {
        2, (uint8_t)connection, (uint8_t)(connection >> 8), 16, 0,
        12, 0, 5, 0, 0x12, identifier, 8, 0, 12, 0, 12, 0, 0, 0, 0xf4, 1
    };
    return transport_send(packet, sizeof(packet));
}
#endif

bool ble_mic_command(uint16_t connection, const uint8_t *tpl, size_t length, uint32_t now_ms, bool *handled)
{
#ifdef FACECLAW_PHYSICAL_AUDIO_LIVE
    (void)now_ms;
#endif
    *handled = false;
    if (length >= 19 && length <= 20 && tpl[0] == 0xaa && tpl[1] == 0x21
        && tpl[3] == length - 8 && tpl[4] == 1 && tpl[5] == 1
        && tpl[6] == 0xe0 && tpl[7] == 0x20) {
        const uint8_t *body = tpl + 8;
        size_t size = length - 10;
        size_t magic_end = (body[3] & 0x80u) ? 5u : 4u;
        if (body[0] == 8 && body[1] == 15 && body[2] == 16
            && (magic_end == 4 || body[4] == 1) && size == magic_end + 5
            && body[magic_end] == 0x92 && body[magic_end + 1] == 1
            && body[magic_end + 2] == 2 && body[magic_end + 3] == 8
            && body[magic_end + 4] <= 1 && u16(body + size) == faceclaw_crc(body, size)) {
            *handled = true;
            if (board_identity.role == 'R') {
                bool enable = body[magic_end + 4] != 0;
                if (enable && !mixed_mic_active) mixed_mic_counter = 0;
                mixed_mic_active = enable;
#ifdef FACECLAW_PHYSICAL_AUDIO_REPLAY
                ++physical_audio_replay_report[enable ? 0 : 1];
                audio_replay_next_ms = now_ms;
#endif
                if (!reply_tpl(connection, tpl[2], tpl[6], body, magic_end)) return false;
#ifdef PHYSICAL_AUDIO_LATENCY_ZERO
                if (enable) return request_audio_latency_zero(connection);
#endif
                return true;
            }
        }
    }
#ifdef FACECLAW_INPUT_FIXTURE
    if (length < 21 || length > 30 || tpl[0] != 0xaa || tpl[1] != 0x21
        || tpl[3] != length - 8 || tpl[4] != 1 || tpl[5] != 1 || tpl[6] != 9 || tpl[7] != 0x20) return true;

    const uint8_t *body = tpl + 8;
    size_t size = length - 10;
    if (body[0] != 8 || body[1] != 1 || body[2] != 0x10 || body[3]
        || body[4] != 0xba || body[5] != 6 || body[6] != size - 7
        || u16(body + size) != faceclaw_crc(body, size)) return true;
    if (!mic_control(&mic_stream, body + 7, size - 7, now_ms)) return true;

    *handled = true;
    uint8_t status[7 + MIC_STATUS_BYTES];
    status[0] = 8;
    status[1] = 3;
    status[2] = 16;
    status[3] = 0;
    status[4] = 0xc2;
    status[5] = 6;
    status[6] = MIC_STATUS_BYTES;
    mic_status(&mic_stream, board_identity.role == 'R' ? 1 : 2, status + 7);
    return peer_mtu < 13 + sizeof(status) || send_tpl(connection, 0, 9, 1, status, sizeof(status));
#else
    return true;
#endif
}

#ifdef FACECLAW_INPUT_FIXTURE
bool ble_mic_sample(uint16_t connection, const uint8_t *pcm, size_t length, uint32_t now_ms)
{
    if (!connection || !render_subscribed || peer_mtu < 3 + MIC_HEADER_BYTES + length) return true;
    uint8_t att[3 + MIC_HEADER_BYTES + MIC_MAX_PCM_BYTES];
    att[0] = 0x1b;
    att[1] = 0x4a;
    att[2] = 0;
    size_t bytes = mic_frame(&mic_stream, now_ms, pcm, length, att + 3);
    return !bytes || reply(connection, att, 3 + bytes);
}
#endif

bool ble_mixed_mic_sample(uint16_t connection, const uint8_t lc3[MIC_LC3_BYTES])
{
    if (!connection || !render_subscribed || !mixed_mic_active
        || peer_mtu < 3 + MIC_LC3_PACKET_BYTES) return true;
    uint8_t att[3 + MIC_LC3_PACKET_BYTES];
    att[0] = 0x1b;
    att[1] = 0x4a;
    att[2] = 0;
    for (size_t i = 0; i < MIC_LC3_BYTES; ++i) att[3 + i] = lc3[i];
    for (size_t i = 3 + MIC_LC3_BYTES; i < sizeof(att) - 1; ++i) att[i] = 0;
    att[sizeof(att) - 1] = mixed_mic_counter++;
    return reply(connection, att, sizeof(att));
}

#ifdef FACECLAW_PHYSICAL_AUDIO_REPLAY
bool ble_audio_replay_poll(uint16_t connection, uint32_t now_ms)
{
    if (!connection || !render_subscribed || !mixed_mic_active || mixed_mic_counter >= 20
        || peer_mtu < 3 + MIC_LC3_PACKET_BYTES || (int32_t)(now_ms - audio_replay_next_ms) < 0) return true;
    audio_replay_next_ms = now_ms + 50;
    if (!ble_mixed_mic_sample(connection, audio_replay)) return false;
    ++physical_audio_replay_report[2];
    return true;
}
#endif

#ifdef FACECLAW_PHYSICAL_AUDIO_LIVE
#ifdef PHYSICAL_WAKE_WORD
bool ble_audio_live_poll(uint16_t connection, bool suspended, uint32_t now_ms)
#else
bool ble_audio_live_poll(uint16_t connection)
#endif
{
    uint8_t frames[MIC_LC3_BYTES];
    bool enabled = connection && render_subscribed && mixed_mic_active && peer_mtu >= 3 + MIC_LC3_PACKET_BYTES;
#ifdef PHYSICAL_WAKE_WORD
    static bool was_suspended, listening, pending;
    static uint32_t detected_at;
    const bool standby = suspended && !enabled && input_link_ready(connection, 6);
    if (standby && !was_suspended) listening = wake_word_arm();
    was_suspended = standby;
    if (!standby) listening = false;
    if (!connection || enabled || now_ms - detected_at >= 3000) pending = false;

    bool detected = false;
    const bool group = gx8002_poll(enabled || listening || pending, enabled ? frames : NULL,
                                   listening, &detected);
    if (detected) {
        listening = false;
        pending = true;
        detected_at = now_ms;
        if (!ble_notify_wake_word(connection)) return false;
    }
    if (!enabled || !group) return true;
#else
    if (!gx8002_poll(enabled, frames)) return true;
#endif
#ifdef PHYSICAL_AUDIO_CREDIT_LIMIT
    if (!physical_audio_credit_available(mixed_mic_counter)) {
        /* Preserve the capture sequence when a live group misses its send slot. */
        ++mixed_mic_counter;
        return true;
    }
#endif
    if (!ble_mixed_mic_sample(connection, frames)) return false;
    ++physical_live_mic_sent;
    return true;
}
#endif

#endif

#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_APP_DISPLAY)
bool ble_is_shutdown(const uint8_t *tpl, size_t length, uint8_t *magic)
{
    if (length < 18 || length > 19 || tpl[0] != 0xaa || tpl[1] != 0x21
        || tpl[3] != length - 8 || tpl[4] != 1 || tpl[5] != 1
        || tpl[6] != 0xe0 || tpl[7] != 0x20) return false;
    const uint8_t *body = tpl + 8;
    size_t size = length - 10;
    if (u16(body + size) != faceclaw_crc(body, size)
        || body[0] != 8 || body[1] != 9 || body[2] != 0x10) return false;
    size_t end_magic = (body[3] & 0x80) ? 5 : 4;
    if (size != end_magic + 4 || (end_magic == 5 && body[4] != 1)
        || body[end_magic] != 0x5a || body[end_magic + 1] != 2
        || body[end_magic + 2] != 8 || body[end_magic + 3] != 0) return false;
    *magic = body[3];
    return true;
}

#endif

#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_AWAKE_TOUCH)
static bool notify_field102(uint16_t connection, uint8_t code, uint16_t data)
{
    const uint8_t body[] = {8, 3, 16, 0, 0xb2, 6, 6, 'F', 'C', 1, code, (uint8_t)data, (uint8_t)(data >> 8)};
    return !input_link_ready(connection, sizeof(body))
        || send_tpl(connection, 0, 9, 1, body, sizeof(body));
}

bool ble_notify_wake(uint16_t connection, uint8_t event, uint16_t nonce)
{
    return !nonce || (event != 1 && event != 5) || notify_field102(connection, event, nonce);
}
#endif

#ifdef FACECLAW_DAILY_ALS_TELEMETRY
bool ble_notify_als(uint16_t connection, uint32_t centilux, uint8_t level,
                    uint8_t target, uint32_t tick)
{
    uint8_t body[31] = {8, 3, 16, 0, 0xca, 6, 24, 'A', 'L', 1, 2, 0x8b};
    uint8_t *report = body + 7;
    const uint32_t decilux = (centilux + 5u) / 10u;
    for (unsigned i = 0; i < 4; ++i) {
        report[6 + i] = decilux >> (8u * i);
        report[10 + i] = centilux >> (8u * i);
        report[20 + i] = tick >> (8u * i);
    }
    report[16] = level;
    report[17] = target;
    return !input_link_ready(connection, sizeof(body))
        || send_tpl(connection, 0, 9, 1, body, sizeof(body));
}
#endif

#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_WEAR_REPORT)
bool ble_notify_wear(uint16_t connection, uint8_t wearing)
{
    /* The reference emits an Onboarding GLS_WEAR_STATUS event on SID 0x10. */
    const uint8_t body[] = {8, 3, 16, 0, 0x2a, 4, 8, 1, 16, wearing};
    return wearing > 1 || !input_link_ready(connection, sizeof(body))
        || send_tpl(connection, 0, 0x10, 1, body, sizeof(body));
}

#endif

#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_IMU_HEAD_UP)
bool ble_notify_head_motion(uint16_t connection, uint8_t subtype)
{
    /* Lift (6) and return (7) from the pinned input dispatcher. */
    if (subtype != 6 && subtype != 7) return true;
    return notify_system_event(connection, subtype == 6 ? 12 : 15, 0);
}

#endif

#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_WAKE_WORD)
bool ble_notify_wake_word(uint16_t connection)
{
    /* Even AI control notification, status WAKE_UP. */
    const uint8_t body[] = {8, 1, 0x1a, 2, 8, 1};
    return !input_link_ready(connection, sizeof(body))
        || send_tpl(connection, 0, 7, 1, body, sizeof(body));
}

#endif

#ifdef FACECLAW_INPUT_FIXTURE
bool ble_notify_ring_report(uint16_t connection, const uint8_t report[11])
{
    /* Faceclaw/44's EvenHub SysEvent carries the raw report as field 100. */
    if (report[0] || report[1] != 9 || report[2] != 0x61 || report[3]) return true;
    uint8_t event;
    switch (report[4]) {
    case 0: event = 9; break;
    case 1: event = 0; break;
    case 2: event = 3; break;
    case 4: event = 1; break;
    case 5: event = 2; break;
    case 8: event = 10; break;
    case 9: event = 11; break;
    case 10: event = 14; break;
    default: event = 127; break;
    }
    const uint8_t body[] = {8, 2, 0x6a, 21, 0x1a, 19, 8, event, 0x10, 2,
                            0xa2, 6, 12, 'R', 'I', 1, 1, report[4], report[5], report[6], 0,
                            report[7], report[8], report[9], report[10]};
    return !input_link_ready(connection, sizeof(body))
        || send_tpl(connection, 0, 0xe0, 1, body, sizeof(body));
}

bool ble_notify_idle_input(uint16_t connection, uint8_t source, uint8_t subtype)
{
    /* Faceclaw/44 settings field 102 uses the original source on the right link. */
    uint8_t code;
    switch (subtype) {
    case 0: code = 2; break;
    case 3: code = 3; break;
    case 14: code = 4; break;
    default: return true;
    }
    if (source != 0 && source != 1 && source != 4) return true;
    return notify_field102(connection, code, source);
}
#endif

bool ble_reply_prelude(uint16_t connection, uint8_t sequence)
{
    static const uint8_t body[] = {8, 2, 0x10, 0x9c, 1};
    return reply_tpl(connection, sequence, 1, body, sizeof(body));
}

#ifdef FACECLAW_APP_DISPLAY
bool ble_reply_shutdown(uint16_t connection, uint8_t sequence, uint8_t magic)
{
    uint8_t ack[] = {8, 9, 16, magic, 0};
    size_t ack_length = 4;
    if (magic >= 128) ack[ack_length++] = 1;
    // EvenHub SYSTEM_EXIT completes the phone's shutdown wait.
    static const uint8_t exited[] = {8, 2, 0x6a, 6, 0x1a, 4, 8, 7, 16, 1};
    return reply_tpl(connection, sequence, 0xe0, ack, ack_length)
        && send_tpl(connection, 0, 0xe0, 1, exited, sizeof(exited));
}
#endif

#ifdef FACECLAW_CORDIO_SESSION
bool ble_reply_authentication(uint16_t connection, uint8_t sequence, uint8_t magic)
{
    uint8_t body[7] = {8, 4, 0x10, magic};
    size_t length = 4;
    if (magic >= 128) body[length++] = 1;
    body[length++] = 0x1a;
    body[length++] = 0;
    return reply_tpl(connection, sequence, 0x80, body, length);
}
#endif

bool ble_reply_settings(uint16_t connection, uint8_t sequence, uint8_t magic)
{
    /* An empty settings group acknowledges the query without inventing a
     * battery measurement or advertising an unsupported firmware revision. */
#if defined(FACECLAW_HACK_LAB)
    uint8_t body[23] = {8, 2, 0x10, magic};
#elif defined(FACECLAW_SCENE_CACHE) || defined(FACECLAW_FULL_PANEL)
    uint8_t body[17] = {8, 2, 0x10, magic};
#else
    uint8_t body[14] = {8, 2, 0x10, magic};
#endif
    size_t length = 4;
    if (magic >= 128) body[length++] = 1;
    body[length++] = 0x22;
#if defined(FACECLAW_BATTERY_FIXTURE) || defined(FACECLAW_PHYSICAL_BATTERY)
    uint8_t percentage, charging;
    if (peer_mtu >= 27 && battery_sample(&percentage, &charging)) {
        body[length++] = 4;
        body[length++] = 0x60;
        body[length++] = percentage;
        body[length++] = 0x68;
        body[length++] = charging;
    } else
#endif
    {
        body[length++] = 0;
    }
#ifdef FACECLAW_APP_DISPLAY
    /* Settings field 132, varint 1: bounded standalone flat-frame display. */
    body[length++] = 0xa0;
    body[length++] = 8;
    body[length++] = 1;
#endif
#ifdef FACECLAW_SCENE_CACHE
    /* Settings field 133 enables the standalone RAM scene cache experiment. */
    body[length++] = 0xa8;
    body[length++] = 8;
    body[length++] = 1;
#endif
#ifdef FACECLAW_HACK_LAB
    body[length++] = 0xb0;
    body[length++] = 8;
    body[length++] = 1;
    body[length++] = 0xb8;
    body[length++] = 8;
    body[length++] = 1;
#endif
#ifdef FACECLAW_FULL_PANEL
    /* Field 136 advertises full-width complete raster bands and a 480-row PRESENT. */
    if (peer_mtu >= 13u + length + 3u) {
        body[length++] = 0xc0;
        body[length++] = 8;
        body[length++] = 1;
    }
#endif
    return reply_tpl(connection, sequence, 9, body, length);
}

#if defined(FACECLAW_BATTERY_FIXTURE) || defined(FACECLAW_PHYSICAL_BATTERY)
bool ble_case_info(const uint8_t *tpl, size_t length, uint8_t *magic)
{
    if (length < 16 || length > 17 || tpl[0] != 0xaa || tpl[1] != 0x21
        || tpl[3] != length - 8 || tpl[4] != 1 || tpl[5] != 1
        || tpl[6] != 0x81 || tpl[7] != 0x20) return false;
    const uint8_t *body = tpl + 8;
    *magic = body[3];
    size_t group = *magic >= 128 ? 5 : 4;
    return length == 12 + group && body[0] == 8 && body[1] == 1 && body[2] == 0x10
        && *magic && (group == 4 || body[4] == 1) && body[group] == 0x1a && body[group + 1] == 0
        && u16(tpl + length - 2) == faceclaw_crc(body, length - 10);
}

bool ble_reply_case_info(uint16_t connection, uint8_t sequence, uint8_t magic)
{
#ifdef FACECLAW_CASE_BATTERY_TELEMETRY
    uint8_t body[14];
    const bool docked = physical_battery_docked();
    const struct case_battery_reading reading = physical_case_battery_reading();
    const size_t length = case_battery_body(body, magic, docked, &reading, peer_mtu - 13u);
#else
    uint8_t body[9] = {8, 1, 0x10, magic};
    size_t length = 4;
    if (magic >= 128) body[length++] = 1;
    body[length++] = 0x1a;
#ifdef FACECLAW_PHYSICAL_BATTERY
    if (physical_battery_docked()) {
#else
    uint8_t percentage, charging;
    if (battery_sample(&percentage, &charging) && charging) {
#endif
        body[length++] = 2;
        body[length++] = 0x20; /* inCaseStatus */
        body[length++] = 1;
    } else {
        body[length++] = 0;
    }
#endif
    return reply_tpl(connection, sequence, 0x81, body, length);
}
#endif
#endif
