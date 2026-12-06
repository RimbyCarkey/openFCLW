#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ble-session.h"
#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_AWAKE_TOUCH)
#include "input-peer.h"
#endif
#ifdef FACECLAW_INPUT_FIXTURE
#include "mic-stream.h"
#ifdef FACECLAW_ACCESSORY_LINK_FIXTURE
#include "accessory-link.h"
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
#include "accessory-r1.h"
#include "accessory-keyboard.h"
#endif
#endif
#endif
#ifdef FACECLAW_TOUCH_GPIO
#include "touch-input.h"
#endif
#ifdef FACECLAW_PAIRING_PROBE
#include "ble-pairing-probe.h"
#endif
#ifdef FACECLAW_CORDIO_PAIRING
#include "cordio-pairing.h"
#endif
#ifdef FACECLAW_CORDIO_CRYPTO_PROBE
#include "cordio-crypto.h"
#endif
#ifdef FACECLAW_MANAGED_OTA_APP
#include "slots.h"
#endif
#ifdef FACECLAW_CORDIO_SESSION
#include "cordio-session.h"
#endif
#if defined(FACECLAW_LIVE_HCI) || defined(FACECLAW_COMPRESSED)
#include "session-controls.h"
#endif

#ifdef FACECLAW_COMPRESSED
#include "cfw-record.h"
#endif

#ifdef FACECLAW_ACK_HISTORY
enum { ACK_HISTORY_LIMIT = 3, ACK_HISTORY_ENTRY = 7, ACK_BASE_ATT_MTU = 22 };
static uint8_t ack_history[ACK_HISTORY_LIMIT][ACK_HISTORY_ENTRY];
static unsigned ack_history_count;
static uint8_t ack_history_lens;
#endif
#ifdef FACECLAW_FAST_LINK_REQUEST
static bool fast_link_requested;
enum { FAST_LINK_IDENTIFIER = 0x45 };
#endif

/* Standalone host for the bounded Blackwall transport fixtures. */
#define MMIO(address) (*(volatile uint32_t *)(address))
#define IOM(offset) MMIO(0x40056000u + (offset))
#define POWER_ENABLE MMIO(0x40021004)
#define POWER_STATUS MMIO(0x40021008)
#define IOM6_POWER (1u << 7)
#define RADIO_PIN (1u << 21)
#define READY MMIO(0x40010410)
#define IRQ_STATUS MMIO(0x40010564)
#define IRQ_CLEAR MMIO(0x40010568)
#define TX_CHUNK 32u
#ifdef FACECLAW_PHYSICAL_TRANSPORT
#define MAX_PACKET 260u
#elif defined(FACECLAW_LIVE_HCI)
#define MAX_PACKET 255u
#else
#define MAX_PACKET TX_CHUNK
#endif
#define ATT_CID 4u
#define PRESENT 28u
#define SID 0xf0u
#define LENS 1u

bool display_start(void);
bool display_submit(bool visible, uint32_t id);

struct TransportReport {
    uint32_t ready;
    uint32_t interrupts;
    uint32_t handle;
    uint32_t rejected;
    uint32_t rendered;
    uint32_t acknowledged;
    uint32_t error;
};
volatile struct TransportReport transport_report;
#ifdef FACECLAW_PHYSICAL_TRANSPORT
volatile uint32_t physical_links, physical_disconnects, physical_acks, physical_present_acks;
#endif
#ifdef PHYSICAL_LOG_TRIAL
bool physical_log_restart(void);
#endif

static uint16_t u16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | (bytes[1] << 8));
}

static void set_u16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

#if !defined(FACECLAW_LIVE_HCI) && !defined(FACECLAW_COMPRESSED)
static uint16_t faceclaw_crc(const uint8_t *bytes, size_t length)
{
    uint16_t value = 0xffff;
    while (length--) {
        value ^= (uint16_t)(*bytes++ << 8);
        for (unsigned bit = 0; bit < 8; ++bit) {
            value = (uint16_t)((value << 1) ^ ((value & 0x8000) ? 0x1021 : 0));
        }
    }
    return value;
}

#endif

#ifdef FACECLAW_PHYSICAL_TRANSPORT
#include "physical-hci.inc"
#else
static uint32_t exchange_header(uint8_t opcode)
{
    IOM(0x280) = 4; /* Full duplex. */
    IOM(0x120) = 0x201;
    IOM(0x10c) = opcode;
    return IOM(0x108);
}

#ifdef FACECLAW_HCI_READ_RETRY
#include "hci-read-header.inc"
#endif

static size_t read_packet(uint8_t *bytes)
{
#ifdef FACECLAW_HCI_READ_RETRY
    size_t length = read_radio_header(MAX_PACKET);
    if (!length) return 0;
#else
    MMIO(0x40010468) = RADIO_PIN; /* GPIO149 asserts logical CS. */
    uint32_t header = exchange_header(0x81);
    size_t length = header >> 8;
    if ((header & 0xff) != 0xc0 || length == 0 || length > MAX_PACKET || !(READY & RADIO_PIN)) {
        MMIO(0x4001044c) = RADIO_PIN;
        return 0;
    }
#endif
    IOM(0x280) = 0; /* RX only. */
    IOM(0x120) = (uint32_t)(length << 8) | 2;
    for (size_t offset = 0; offset < length;) {
        uint32_t word = IOM(0x108);
        for (unsigned byte = 0; byte < 4 && offset < length; ++byte, ++offset) {
            bytes[offset] = (uint8_t)(word >> (byte * 8));
        }
    }
    MMIO(0x4001044c) = RADIO_PIN;
    return length;
}

static bool write_packet(const uint8_t *bytes, size_t length)
{
    MMIO(0x40010468) = RADIO_PIN;
    uint32_t header = exchange_header(0x42);
    bool ready = (header & 0xff) == 0xc0 && (header >> 8) >= length && (READY & RADIO_PIN);
    if (ready) {
        IOM(0x120) = (uint32_t)(length << 8) | 1;
        for (size_t offset = 0; offset < length;) {
            uint32_t word = 0;
            for (unsigned byte = 0; byte < 4 && offset < length; ++byte, ++offset) {
                word |= (uint32_t)bytes[offset] << (byte * 8);
            }
            IOM(0x10c) = word;
            (void)IOM(0x108);
        }
    }
    MMIO(0x4001044c) = RADIO_PIN;
    return ready;
}

#ifdef FACECLAW_COLD_START
bool transport_send(const uint8_t *packet, size_t length)
{
    while (length) {
        size_t chunk = length > TX_CHUNK ? TX_CHUNK : length;
        if (!write_packet(packet, chunk)) {
            return false;
        }
        packet += chunk;
        length -= chunk;
    }
    return true;
}
#endif

#endif

static bool accept_connection(const uint8_t *packet, size_t length)
{
    bool connection = length == 22 && packet[2] == 19 && packet[3] == 1;
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
    connection |= length == 34 && packet[2] == 31 && packet[3] == 0x0a;
#endif
    if (!connection || packet[0] != 4 || packet[1] != 0x3e
        || packet[4] != 0 || packet[7] != 1 || transport_report.handle) {
        return false;
    }
    uint16_t handle = u16(packet + 5);
    if (!handle || handle > 0x0eff) {
        return false;
    }
    transport_report.handle = handle;
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    ++physical_links;
#endif
#if defined(FACECLAW_CORDIO_SESSION) && !defined(FACECLAW_ACCESSORY_PAIRING_FIXTURE)
#ifndef FACECLAW_BLE_RAM_RECOVERY
    const bool enhanced = packet[3] == 0x0a;
    cordio_session_connected(handle, packet[8], packet + 9,
                             enhanced ? packet + 15 : NULL, enhanced ? packet + 21 : NULL);
#endif
#endif
    return true;
}

#ifdef FACECLAW_LIVE_HCI
/* RootCanal can split one L2CAP PDU across HCI ACL packets. */
struct AclAssembly {
    uint8_t bytes[MAX_PACKET];
    size_t size;
    size_t target;
};
static struct AclAssembly phone_acl;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
static struct AclAssembly accessory_acl;
#endif
#ifdef FACECLAW_APP_DISPLAY
#include "rev45-scene.h"
static volatile uint32_t scene_clock_ms;
#endif
struct SessionControls control_state;
static volatile uint32_t lease_tick;
#ifdef FACECLAW_CORDIO_PAIRING
static volatile uint32_t cordio_tick;
#ifdef PHYSICAL_HCI_READ_TRACE
static uint32_t hci_read_tick(void)
{
    return cordio_tick;
}
#endif
#endif
#if defined(FACECLAW_CORDIO_PAIRING) || defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_APP_DISPLAY)
static uint8_t lease_subticks;
#endif
#ifdef FACECLAW_INPUT_FIXTURE
static volatile uint32_t wake_clock_ms;
#endif
#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_APP_DISPLAY)
static bool app_suspended;
#endif
static volatile bool clock_running;
volatile uint32_t transport_accepting_ingress;
#ifdef FACECLAW_INPUT_FIXTURE
/* The lab writes one modeled idle record and waits for the guest to consume it. */
static volatile uint32_t input_sample;
static volatile uint32_t ring_input_fixture[3];
static volatile uint32_t mic_input_fixture[1 + MIC_LC3_BYTES / 4];
#endif

int transport_tick_irq(void)
{
    if (!clock_running) return 0;
#ifdef FACECLAW_CORDIO_PAIRING
    ++cordio_tick;
#endif
#ifdef FACECLAW_INPUT_FIXTURE
    wake_clock_ms += 10;
#endif
#ifdef FACECLAW_APP_DISPLAY
    scene_clock_ms += 10;
#endif
#if defined(FACECLAW_CORDIO_PAIRING) || defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_APP_DISPLAY)
    if (++lease_subticks == 100) {
        lease_subticks = 0;
        ++lease_tick;
    }
#else
    ++lease_tick;
#endif
    __asm volatile("sev" ::: "memory");
    return 1;
}

static bool blank_released_frame(uint32_t *frame_id)
{
    if (control_state.framebuffer_active) return true;
#ifdef FACECLAW_ACK_HISTORY
    ack_history_count = 0;
#endif
#ifdef FACECLAW_APP_DISPLAY
    scene_session_reset();
#endif
    if (transport_report.rendered) {
        if (!display_submit(false, ++*frame_id)) {
            transport_report.error = 9;
            return false;
        }
        transport_report.rendered = 0;
        transport_report.acknowledged = 0;
    }
    return true;
}

static bool close_phone_link(uint8_t reason, uint32_t *frame_id)
{
#if !defined(FACECLAW_CORDIO_SESSION)
    (void)reason;
#endif
#ifdef FACECLAW_CORDIO_SESSION
    cordio_session_disconnected((uint16_t)transport_report.handle, reason);
#elif defined(FACECLAW_CORDIO_PAIRING)
    cordio_pairing_finish((uint16_t)transport_report.handle);
#endif
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
    keyboard_phone_disconnected();
#endif
    transport_report.handle = 0;
#ifdef FACECLAW_FAST_LINK_REQUEST
    fast_link_requested = false;
#endif
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    ++physical_disconnects;
#endif
    phone_acl.size = phone_acl.target = 0;
    session_disconnect(&control_state);
#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_APP_DISPLAY)
    app_suspended = false;
#endif
#ifdef FACECLAW_INPUT_FIXTURE
    input_peer_clear();
#endif
#ifdef FACECLAW_APP_DISPLAY
    scene_session_reset();
    cfw_record_reset();
#endif
#ifdef FACECLAW_ACK_HISTORY
    ack_history_count = 0;
#endif
    if (!blank_released_frame(frame_id)) return false;
    transport_report.ready = 0;
#ifdef PHYSICAL_LOG_TRIAL
    const bool advertising = physical_log_restart();
#else
    const bool advertising = ble_restart_advertising();
#endif
    if (!advertising) {
        transport_report.error = 7;
        return false;
    }
    return true;
}

#ifdef PHYSICAL_CONNECTED_WAKE_FALLBACK
enum { CONNECTED_TOUCH_FALLBACK = 2, CONNECTED_FALLBACK_VISIBLE_MS = 3000 };
static bool connected_touch_offer, connected_peer_fallback;
/* Offers, expired offers, relays sent/received, visible and dark commits, signature. */
volatile uint32_t physical_connected_wake_fallback_report[6];
#endif

#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_AWAKE_TOUCH)
static uint32_t wake_now_ms(void)
{
#ifdef FACECLAW_INPUT_FIXTURE
    return wake_clock_ms;
#else
    return scene_clock_ms;
#endif
}

static bool offer_wake(uint16_t connection, bool double_tap)
{
    uint16_t nonce = session_offer_wake(&control_state, wake_now_ms(), double_tap);
#ifdef PHYSICAL_CONNECTED_WAKE_FALLBACK
    if (nonce) {
        connected_touch_offer = connection != 0 && double_tap;
        if (connected_touch_offer) ++physical_connected_wake_fallback_report[0];
    }
#endif
    return ble_notify_wake(connection, double_tap ? 1 : 5, nonce);
}
#endif

#ifdef FACECLAW_INPUT_FIXTURE
static bool show_wake_fallback(uint32_t *frame_id)
{
    if (!session_take_fallback(&control_state, wake_clock_ms)) return true;
    if (!display_submit(true, ++*frame_id)) {
        transport_report.error = 9;
        return false;
    }
    return true;
}

#ifdef FACECLAW_TOUCH_GPIO
static bool notify_touch(uint16_t connection, const struct TouchInput *input, uint8_t source)
{
    if (input->proximity && !ble_notify_wear(connection, input->proximity == 2)) return false;
    for (unsigned index = 0; index < input->count; ++index) {
        uint8_t subtype = input->subtype[index];
        if (!control_state.framebuffer_active || app_suspended) {
            if (subtype == TOUCH_DOUBLE_TAP) {
                if (!offer_wake(connection, true)) return false;
            } else if (control_state.wake_active && !ble_notify_idle_input(connection, source, subtype)) {
                return false;
            }
            continue;
        }
        uint8_t event = touch_foreground_event(subtype);
        if (event != UINT8_MAX && !ble_notify_foreground_touch(connection, source, event)) return false;
    }
    return true;
}
static bool local_touch(uint16_t connection, const struct TouchInput *input)
{
    uint8_t source = ble_touch_source();
    if (source == 1) return notify_touch(connection, input, source);
    uint8_t data[9] = {input->proximity, input->count};
    for (unsigned index = 0; index < input->count; ++index) {
        data[2 + index] = input->subtype[index];
        if (input->subtype[index] == TOUCH_DOUBLE_TAP && app_suspended) {
            (void)offer_wake(connection, true);
        }
    }
    return input_peer_send(INPUT_PEER_TOUCH, data);
}
#endif

static bool service_input_peer(uint16_t connection)
{
    struct InputPeerRecord record;
    for (unsigned index = 0; index < 4 && input_peer_poll(&record); ++index) {
        if (record.kind == INPUT_PEER_RING && ble_touch_source() == 1 && control_state.framebuffer_active) {
            if (!ble_notify_ring_report(connection, record.data)) return false;
        }
#ifdef FACECLAW_TOUCH_GPIO
        if (record.kind == INPUT_PEER_TOUCH && ble_touch_source() == 1
            && record.data[0] <= 2 && record.data[1] <= 7) {
            struct TouchInput touch = {.proximity = record.data[0], .count = record.data[1]};
            for (unsigned item = 0; item < touch.count; ++item) touch.subtype[item] = record.data[item + 2];
            if (!notify_touch(connection, &touch, 0)) return false;
        }
#endif
        if (record.kind == INPUT_PEER_WAKE && ble_touch_source() == 0 && app_suspended) {
            (void)offer_wake(connection, record.data[0] == 1);
        }
    }
    return true;
}

static bool route_ring(uint16_t connection, const uint8_t report[11])
{
    if (report[0] || report[1] != 9 || report[2] != 0x61 || report[3]) return true;
    return ble_touch_source() == 0 ? input_peer_send(INPUT_PEER_RING, report)
                                   : ble_notify_ring_report(connection, report);
}
#endif

static size_t reassemble_acl(struct AclAssembly *acl, uint16_t handle,
                             const uint8_t *packet, size_t length)
{
    if (length < 5) return 0;
    uint16_t wire_handle = u16(packet + 1);
    if ((wire_handle & 0xcfffu) != handle
        || !handle || u16(packet + 3) != length - 5) {
        return 0;
    }

    size_t offset;
    if ((wire_handle & 0x3000u) == 0x2000u) {
        acl->size = acl->target = 0;
        if (length < 9) return 0;
        acl->target = (size_t)u16(packet + 5) + 9;
        if (acl->target > sizeof(acl->bytes)) {
            acl->target = 0;
            return 0;
        }
        offset = 0;
    } else if ((wire_handle & 0x3000u) == 0x1000u && acl->size && acl->size < acl->target) {
        offset = 5;
    } else {
        return 0;
    }
    if (length - offset > acl->target - acl->size) {
        acl->size = acl->target = 0;
        return 0;
    }
    for (size_t i = offset; i < length; ++i) {
        acl->bytes[acl->size++] = packet[i];
    }
    if (acl->size != acl->target) return 0;
    size_t assembled = acl->size;
    acl->size = acl->target = 0;
    set_u16(acl->bytes + 3, (uint16_t)(assembled - 5));
    return assembled;
}
#endif

static bool valid_att(const uint8_t *packet, size_t length)
{
    return length >= 10 && packet[0] == 2 && transport_report.handle
        && u16(packet + 1) == (transport_report.handle | 0x2000u)
        && u16(packet + 3) == length - 5 && u16(packet + 5) == length - 9
        && u16(packet + 7) == ATT_CID;
}

/* Accept the single-packet, uncompressed, reset-context PRESENT record. */
static bool parse_present(const uint8_t *packet, size_t length)
{
    if (length != 29 || !valid_att(packet, length)
        || packet[9] != 0x52 || u16(packet + 10) != BLE_WRITE_HANDLE) {
        return false;
    }
    const uint8_t *tpl = packet + 12;
    return tpl[0] == 0xaa && tpl[1] == 0x21 && tpl[3] == 9 && tpl[4] == 1 && tpl[5] == 1
        && tpl[6] == SID && tpl[7] == 0 && tpl[8] == (0xc0 | LENS)
        && tpl[9] == (8 | LENS) && u16(tpl + 10) == 1 && tpl[14] == PRESENT
        && u16(tpl + 12) == faceclaw_crc(tpl + 14, 1) && u16(tpl + 15) == faceclaw_crc(tpl + 8, 7);
}

#ifdef FACECLAW_FAST_LINK_REQUEST
static void request_fast_link(void)
{
    if (fast_link_requested) return;
    fast_link_requested = true;
    uint8_t packet[] = {2, 0, 0, 16, 0, 12, 0, 5, 0, 0x12, FAST_LINK_IDENTIFIER, 8, 0,
                        6, 0, 6, 0, 0, 0, 0x58, 2};
    set_u16(packet + 1, (uint16_t)transport_report.handle);
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    (void)transport_send(packet, sizeof(packet));
#else
    (void)write_packet(packet, sizeof(packet));
#endif
}
#endif

static bool acknowledge(uint8_t stream, uint16_t checksum, uint16_t size, uint8_t lens, bool remember)
{
    uint8_t packet[
#ifdef FACECLAW_ACK_HISTORY
        31 + ACK_HISTORY_LIMIT * ACK_HISTORY_ENTRY
#else
        31
#endif
    ] = {
        2, 0, 0, 26, 0, 22, 0, ATT_CID, 0, 0x1b, BLE_NOTIFY_HANDLE, 0,
        0xaa, 0x12, 0, 11, 1, 1, SID, 0, 1, stream, 0, 0, LENS, 1, 0, 0, 0, 0, 0,
    };
    set_u16(packet + 1, (uint16_t)transport_report.handle);
    packet[24] = lens;
    set_u16(packet + 25, size);
    set_u16(packet + 27, checksum);
    size_t history_size = 0;
#ifdef FACECLAW_ACK_HISTORY
    if (remember) {
#ifdef FACECLAW_COLD_START
        unsigned mtu = ble_peer_att_mtu();
#else
        unsigned mtu = FACECLAW_ACK_HISTORY_TEST_MTU;
#endif
        if (ack_history_lens != lens) ack_history_count = 0;
        ack_history_lens = lens;
        unsigned included = mtu >= ACK_BASE_ATT_MTU ? (mtu - ACK_BASE_ATT_MTU) / ACK_HISTORY_ENTRY : 0;
        if (included > ack_history_count) included = ack_history_count;
        history_size = included * ACK_HISTORY_ENTRY;
        for (unsigned i = 0; i < included; ++i)
            for (unsigned j = 0; j < ACK_HISTORY_ENTRY; ++j)
                packet[29 + i * ACK_HISTORY_ENTRY + j] = ack_history[i][j];
        if (ack_history_count < ACK_HISTORY_LIMIT) ++ack_history_count;
        for (unsigned i = ack_history_count - 1; i; --i)
            for (unsigned j = 0; j < ACK_HISTORY_ENTRY; ++j)
                ack_history[i][j] = ack_history[i - 1][j];
        for (unsigned j = 0; j < ACK_HISTORY_ENTRY; ++j)
            ack_history[0][j] = packet[21 + j + (j >= 3)];
        packet[3] += history_size;
        packet[5] += history_size;
        packet[15] += history_size;
    }
#else
    (void)remember;
#endif
    set_u16(packet + 29 + history_size, faceclaw_crc(packet + 20, 9 + history_size));
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    return transport_send(packet, 31 + history_size);
#elif defined(FACECLAW_ACK_HISTORY)
    size_t length = 31 + history_size;
    for (size_t offset = 0; offset < length; offset += TX_CHUNK) {
        size_t chunk = length - offset;
        if (!write_packet(packet + offset, chunk > TX_CHUNK ? TX_CHUNK : chunk)) return false;
    }
    return true;
#else
    return write_packet(packet, 31 + history_size);
#endif
}

void transport_ready_irq(void)
{
    if (IRQ_STATUS & RADIO_PIN) {
#ifdef PHYSICAL_READY_TRACE
        ready_trace_irq();
#endif
        IRQ_CLEAR = RADIO_PIN;
        ++transport_report.interrupts;
        __asm volatile("sev" ::: "memory");
    }
}

#ifdef PHYSICAL_AWAKE_TOUCH
/* Local gestures queued for delivery, failed peer writes, and accepted peer gestures. */
volatile uint32_t physical_touch_report[3];

#ifdef PHYSICAL_TOUCH_LOCAL_WAKE
// Local taps, peer requests, visible commits, black commits, and the last visible signature.
volatile uint32_t physical_local_wake_report[5];
#ifdef PHYSICAL_TOUCH_LOCAL_DEEP_SLEEP
#include "physical-touch-sleep.inc"
#endif
#endif

uint32_t touch_trace_clock_ms(void)
{
    return scene_clock_ms;
}

static void send_awake_peer_gesture(uint8_t subtype)
{
    const uint8_t data[9] = {0, 1, subtype};
    if (!input_peer_send(INPUT_PEER_TOUCH, data)) ++physical_touch_report[1];
}

static bool is_awake_gesture(uint8_t subtype)
{
    if (subtype == TOUCH_SCROLL_TOP || subtype == TOUCH_SCROLL_BOTTOM) return true;
    return subtype == TOUCH_TAP || subtype == TOUCH_DOUBLE_TAP || subtype == TOUCH_HOLD || subtype == TOUCH_RELEASE;
}

static uint8_t awake_gesture_event(uint8_t subtype)
{
    // Match patched-stock Faceclaw direction after decoding the physical swipe.
    if (subtype == TOUCH_SCROLL_TOP) return touch_foreground_event(TOUCH_SCROLL_BOTTOM);
    if (subtype == TOUCH_SCROLL_BOTTOM) return touch_foreground_event(TOUCH_SCROLL_TOP);
    return touch_foreground_event(subtype);
}

static bool physical_idle_double_tap(uint8_t subtype)
{
    return control_state.wake_active && subtype == TOUCH_DOUBLE_TAP;
}

static bool physical_notify_touch(uint16_t connection, uint8_t source, uint8_t subtype)
{
    if (control_state.framebuffer_active) {
        return ble_notify_foreground_touch(connection, source, awake_gesture_event(subtype));
    }
    // Keep the outstanding offer intact while Faceclaw claims and presents it.
    if (control_state.wake_nonce) return true;
    return offer_wake(connection, true);
}

#ifdef PHYSICAL_PEER_UART_PROBE
static void awake_peer_probe(void)
{
    static const uint32_t send_at_ms[] = {1500, 6500};
    static unsigned sent;
    if (ble_touch_source() == 0 && sent < sizeof(send_at_ms) / sizeof(send_at_ms[0])
        && scene_clock_ms >= send_at_ms[sent]) {
        ++sent;
        send_awake_peer_gesture(TOUCH_TAP);
    }
}
#endif

#ifdef PHYSICAL_CONNECTED_SLEEP
#include "physical-connected-sleep.inc"
#endif

#if defined(PHYSICAL_IMU_PROBE) && PHYSICAL_ROLE == 82
#include "panel.h"
#include "physical-imu.inc"
#endif

#ifdef PHYSICAL_AMBIENT_LIVE
void physical_ambient_live_receive(const struct InputPeerRecord *request);
#endif

static void awake_touch_poll(uint16_t connection)
{
    static bool hold_active;
    if (!control_state.framebuffer_active) hold_active = false;
    touch_trace_poll_gpio();
#if defined(PHYSICAL_IMU_PROBE) && PHYSICAL_ROLE == 82
    imu_poll(connection);
#endif
#if !defined(PHYSICAL_TOUCH_LOCAL_WAKE) && !defined(PHYSICAL_CONNECTED_WAKE_FALLBACK)
    // Clear expired offers so the next connected double-tap can start a new one.
    (void)session_take_fallback(&control_state, wake_now_ms());
#endif
    struct TouchInput touch;
    const uint8_t source = ble_touch_source();
    if (touch_read_pending(&touch)) {
#ifdef PHYSICAL_WEAR_REPORT
        if (source == 1 && touch.proximity) {
#if defined(PHYSICAL_IMU_HEAD_UP) && PHYSICAL_ROLE == 82
            imu_worn = touch.proximity == 2;
#endif
            (void)ble_notify_wear(connection, touch.proximity == 2);
        }
#endif
        for (unsigned index = 0; index < touch.count; ++index) {
            const uint8_t subtype = touch.subtype[index];
#ifdef PHYSICAL_TOUCH_LOCAL_WAKE
            if (!connection && subtype == TOUCH_DOUBLE_TAP) {
#ifdef PHYSICAL_TOUCH_LOCAL_DEEP_SLEEP
                note_sleep_double_tap();
#endif
                ++physical_local_wake_report[0];
#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
                sleep_peer_begin(wake_now_ms());
#else
                static const uint8_t request = 1;
                (void)offer_wake(0, true);
                if (!input_peer_send(INPUT_PEER_WAKE, &request)) ++physical_touch_report[1];
#endif
                continue;
            }
#endif
            if (control_state.framebuffer_active ? !is_awake_gesture(subtype)
                                                 : !physical_idle_double_tap(subtype)) continue;
            if (subtype == TOUCH_HOLD) {
                if (hold_active) continue;
                hold_active = true;
            } else if (subtype == TOUCH_RELEASE) {
                if (!hold_active) continue;
                hold_active = false;
            }
            ++physical_touch_report[0];
            if (source == 0) {
                send_awake_peer_gesture(subtype);
            } else {
                (void)physical_notify_touch(connection, source, subtype);
            }
        }
    }
    struct InputPeerRecord record;
    for (unsigned index = 0; index < 4 && input_peer_poll(&record); ++index) {
#ifdef PHYSICAL_AMBIENT_LIVE
        if (source == 0 && record.kind == INPUT_PEER_AMBIENT_PREPARE) {
            if (connection && control_state.framebuffer_active && transport_report.rendered)
                physical_ambient_live_receive(&record);
            continue;
        }
#endif
#ifdef PHYSICAL_TOUCH_LOCAL_WAKE
#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
        if (!connection && sleep_peer_receive(&record, wake_now_ms())) continue;
#endif
        if (!connection && record.kind == INPUT_PEER_WAKE && record.data[0] == 1) {
            ++physical_local_wake_report[1];
            (void)offer_wake(0, true);
            continue;
        }
#endif
#ifdef PHYSICAL_CONNECTED_WAKE_FALLBACK
        if (source == 0 && record.kind == INPUT_PEER_WAKE
            && record.data[0] == CONNECTED_TOUCH_FALLBACK) {
            if (connection && control_state.wake_active && !control_state.framebuffer_active) {
                connected_peer_fallback = true;
                ++physical_connected_wake_fallback_report[2];
            }
            continue;
        }
#endif
        const bool accepted = source == 1 && record.kind == INPUT_PEER_TOUCH && record.data[1] == 1
            && (control_state.framebuffer_active ? is_awake_gesture(record.data[2])
                                                 : physical_idle_double_tap(record.data[2]));
#ifdef PHYSICAL_PEER_UART_TRACE
        input_peer_trace_route(&record, source == 1, control_state.framebuffer_active, accepted);
#endif
        if (accepted) {
            ++physical_touch_report[2];
            const bool result = physical_notify_touch(connection, 0, record.data[2]);
#ifdef PHYSICAL_PEER_UART_TRACE
            input_peer_trace_notify(result);
#endif
            (void)result;
        }
    }
}
#endif

#if defined(PHYSICAL_TOUCH_LOCAL_DISPLAY) || defined(PHYSICAL_TOUCH_LOCAL_WAKE) || defined(PHYSICAL_CONNECTED_WAKE_FALLBACK)
extern struct SceneSurface display_scene_surface(bool right);
extern void display_scene_seed(bool from_front);
extern bool display_present_scene_gain(uint32_t id, uint16_t gain);

static bool present_touch_pattern(bool visible, uint32_t id)
{
    display_scene_seed(false);
    struct SceneSurface surface = display_scene_surface(ble_touch_source() == 1);
    if (visible) {
        for (unsigned y = 64; y < 160; ++y) {
            for (unsigned x = 100; x < 300; ++x) {
                surface.pixels[y * surface.stride + x] = 160;
            }
        }
    }
    return display_present_scene_gain(id, 1024);
}
#endif

#ifdef PHYSICAL_TOUCH_LOCAL_DISPLAY
volatile uint32_t physical_touch_local_picture;

static bool show_touch_local_pattern(void)
{
    if (!present_touch_pattern(true, 1)) return false;
    physical_touch_local_picture = 1;
    touch_trace_mark_present();
    return true;
}
#endif

#ifdef PHYSICAL_TOUCH_LOCAL_WAKE
extern volatile uint32_t physical_visible_checksum;
#ifdef PHYSICAL_TOUCH_LOCAL_PANEL_OFF
extern bool physical_display_confirm_power(bool enabled);
extern bool physical_display_cycle_off(void);
#endif

static bool poll_touch_local_wake(uint32_t *frame_id, bool connected)
{
    static bool visible;
    static uint32_t shown_ms;
    const uint32_t now = wake_now_ms();
#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
    if (!connected) sleep_peer_send(now);
#endif
    const bool fallback = session_take_fallback(&control_state, now);
    if (!connected && fallback) {
#ifdef PHYSICAL_TOUCH_LOCAL_PANEL_OFF
        if (visible) return true;
        if (!physical_display_confirm_power(false)) return false;
#endif
        if (!present_touch_pattern(true, ++*frame_id)) return false;
#ifdef PHYSICAL_TOUCH_LOCAL_PANEL_OFF
        if (!physical_display_confirm_power(true)) return false;
#endif
        ++physical_local_wake_report[2];
        physical_local_wake_report[4] = physical_visible_checksum;
        visible = true;
        shown_ms = wake_now_ms();
    } else if (visible && (connected || now - shown_ms >= 3000u)) {
        visible = false;
        if (control_state.framebuffer_active) return true;
#ifdef PHYSICAL_TOUCH_LOCAL_PANEL_OFF
        if (!physical_display_cycle_off()) return false;
#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
        sleep_peer_trace(PEER_SLEEP_DARK, 0);
#endif
#else
        if (!present_touch_pattern(false, ++*frame_id)) return false;
        ++physical_local_wake_report[3];
#endif
    }
#ifdef PHYSICAL_TOUCH_LOCAL_DEEP_SLEEP
    poll_touch_deep_sleep(visible, connected, now);
#endif
    return true;
}
#endif

#ifdef PHYSICAL_CONNECTED_WAKE_FALLBACK
extern volatile uint32_t physical_visible_checksum;

static bool poll_connected_touch_fallback(uint32_t *frame_id, bool connected)
{
    static bool visible;
    static uint32_t shown_ms;
    const uint32_t now = wake_now_ms();
    const bool expired = session_take_fallback(&control_state, now);
    const bool right_fallback = expired && connected_touch_offer;
    if (!control_state.wake_nonce) connected_touch_offer = false;
    if (control_state.framebuffer_active) {
        // The phone owns the output now. Track the local frame until a phone
        // presentation actually replaces it, in case the lease expires first.
        if (transport_report.rendered) visible = false;
        connected_peer_fallback = false;
        return true;
    }
    const bool local_request = connected_peer_fallback || right_fallback;
    connected_peer_fallback = false;
    if (connected && local_request && !visible) {
        if (right_fallback) {
            ++physical_connected_wake_fallback_report[1];
            const uint8_t request = CONNECTED_TOUCH_FALLBACK;
            if (!input_peer_send(INPUT_PEER_WAKE, &request)) {
                ++physical_touch_report[1];
                return true;
            }
            ++physical_connected_wake_fallback_report[2];
        }
        if (!present_touch_pattern(true, ++*frame_id)) return false;
        visible = true;
        shown_ms = wake_now_ms();
        ++physical_connected_wake_fallback_report[3];
        physical_connected_wake_fallback_report[5] = physical_visible_checksum;
    } else if (visible && (!connected || now - shown_ms >= CONNECTED_FALLBACK_VISIBLE_MS)) {
        visible = false;
        if (!display_submit(false, ++*frame_id)) return false;
        ++physical_connected_wake_fallback_report[4];
    }
    return true;
}
#endif

#ifdef FACECLAW_CASE_UART_CONNECTED
void physical_case_uart_start(void);
void physical_case_uart_poll(void);
#endif

#ifdef FACECLAW_BLE_RAM_RECOVERY
#include "recovery-ble.h"
static void recovery_run(void)
{
    for (;;) {
        recovery_ble_poll(lease_tick);
        if (lease_tick >= 180u) {
            recovery_ble_disconnect();
            /* Disable advertisements or terminate the active connection on expiry. */
            static const uint8_t stop[] = {1, 0x0a, 0x20, 1, 0};
            const uint16_t handle = (uint16_t)transport_report.handle;
            const uint8_t disconnect[] = {1, 6, 4, 3, handle, handle >> 8, 0x13};
            (void)(handle ? transport_send(disconnect, sizeof(disconnect)) : transport_send(stop, sizeof(stop)));
            return;
        }
        if (!(READY & RADIO_PIN) && !h4_used) continue;
        uint8_t packet[MAX_PACKET];
        size_t length = read_packet(packet);
        if (!length) continue;
        if (!transport_report.ready) {
            if (length < 2 || packet[0] != 4 || (packet[1] != 0x0e && packet[1] != 0xff)) continue;
            if (!ble_startup_receive(packet, length)) {
                transport_report.error = 5;
                return;
            }
            transport_report.ready = ble_is_ready();
            continue;
        }
        if (length >= 8 && accept_connection(packet, length)) continue;
        const uint16_t handle = (uint16_t)transport_report.handle;
        if (!handle) continue;
        if (length == 7 && packet[0] == 4 && packet[1] == 5 && packet[2] == 4 &&
            packet[3] == 0 && u16(packet + 4) == handle) {
            recovery_ble_disconnect();
            transport_report.handle = 0;
            phone_acl.size = phone_acl.target = 0;
            transport_report.ready = 0;
            if (!ble_restart_advertising()) {
                transport_report.error = 7;
                return;
            }
        } else if (packet[0] == 2) {
            const size_t assembled = reassemble_acl(&phone_acl, handle, packet, length);
            if (valid_att(phone_acl.bytes, assembled) &&
                !recovery_ble_att(handle, phone_acl.bytes + 9, assembled - 9)) {
                /* A lost send can accompany a central disconnect; clear pending bytes. */
                recovery_ble_disconnect();
            }
        }
    }
}
#endif

void transport_run(void)
{
#ifdef FACECLAW_BLE_RAM_RECOVERY
    ble_diagnostic_only = true;
    goto start_radio;
#endif
    if (!display_start()) {
        transport_report.error = 1;
#ifdef FACECLAW_FRESH_BOARD_ADC
        ble_diagnostic_only = true;
        goto start_radio;
#else
        return;
#endif
    }
#ifdef FACECLAW_CASE_UART_CONNECTED
    physical_case_uart_start();
#endif
#ifdef FACECLAW_TOUCH_GPIO
    if (!touch_start()) {
        transport_report.error = 16;
        return;
    }
#endif
#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_AWAKE_TOUCH)
    if (!input_peer_start(ble_touch_source() == 1)) {
        transport_report.error = 17;
        return;
    }
#endif
#ifdef FACECLAW_FRESH_BOARD_ADC
start_radio:
#endif
    POWER_ENABLE |= IOM6_POWER;
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    for (unsigned wait = 0; wait < 1800000 && !(POWER_STATUS & IOM6_POWER); ++wait) {}
#endif
    if (!(POWER_STATUS & IOM6_POWER)) {
        transport_report.error = 2;
        return;
    }
    IOM(0x118) = 0x1201;
    IOM(0x11c) = 1;
    MMIO(0x40010400) = 0x73;
    MMIO(0x400101d4) = 0x93; /* Pin117 input, rising IRQ. */
    MMIO(0x40010254) = 0x103; /* Pin149 output, logical CS. */
#ifdef FACECLAW_COLD_START
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    MMIO(0x40010174) = 0x183;
    MMIO(0x40010254) = 0x183;
    MMIO(0x4001003c) = 0x93;
    MMIO(0x400100f4) = 1;
    MMIO(0x400100f8) = 1;
    MMIO(0x400100fc) = 0x10;
    MMIO(0x40010220) = 0x183;
    MMIO(0x40010228) = 1;
#else
    MMIO(0x40010174) = 0x103; /* Pin93 output, controller reset. */
#endif
#endif
    MMIO(0x40010400) = 0;
    MMIO(0x4001044c) = RADIO_PIN;
    MMIO(0x40010560) = RADIO_PIN;
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    MMIO(0x40010468) = 1u << 8;
#else
    MMIO(0xe000e104) = 1u << (59 - 32);
#endif
#ifdef FACECLAW_COLD_START
    MMIO(0x40010460) = 1u << 29;
    /* Give reset its own one-shot interval. The SysTick ISR stops the timer. */
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    MMIO(0xe000e014) = 383999;
#else
    MMIO(0xe000e014) = 999;
#endif
    MMIO(0xe000e018) = 0;
    MMIO(0xe000e010) = 7;
    while (MMIO(0xe000e010) & 1) {
    }
    MMIO(0x40010444) = 1u << 29;
#ifdef FACECLAW_LIVE_HCI
#ifdef FACECLAW_CORDIO_PAIRING
    if (
#ifdef FACECLAW_FRESH_BOARD_ADC
        !ble_diagnostic_only &&
#endif
        !cordio_pairing_init()) {
        transport_report.error = 12;
        return;
    }
#ifdef FACECLAW_CORDIO_CRYPTO_PROBE
#ifdef FACECLAW_FRESH_BOARD_ADC
    if (!ble_diagnostic_only)
#endif
        cordio_crypto_init();
#endif
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    MMIO(0xe000e014) = 2499999;
#else
    MMIO(0xe000e014) = 9999;
#endif
#elif defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_APP_DISPLAY)
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    MMIO(0xe000e014) = 2499999;
#else
    MMIO(0xe000e014) = 9999;
#endif
#else
    MMIO(0xe000e014) = 999999;
#endif
    clock_running = true;
    MMIO(0xe000e018) = 0;
    MMIO(0xe000e010) = 7;
#endif
#else
    transport_report.ready = 1;
#endif

#ifdef FACECLAW_FRESH_BOARD_ADC
    if (ble_diagnostic_only) {
#ifdef FACECLAW_BLE_RAM_RECOVERY
        recovery_run();
        return;
#endif
        /* Only advance controller startup. Never accept an app session or panel work. */
        while (!transport_report.ready) {
            if (!(READY & RADIO_PIN) && !h4_used) continue;
            uint8_t packet[MAX_PACKET];
            const size_t length = read_packet(packet);
            if (length < 2 || packet[0] != 4 || (packet[1] != 0x0e && packet[1] != 0xff)) continue;
            if (!ble_startup_receive(packet, length)) {
                transport_report.error = 5;
                return;
            }
            transport_report.ready = ble_is_ready();
        }
        for (;;) __asm volatile("wfe" ::: "memory");
    }
#endif
#ifdef PHYSICAL_TOUCH_LOCAL_DISPLAY
    if (!show_touch_local_pattern()) {
        transport_report.error = 9;
        return;
    }
#endif
    uint32_t frame_id = 0;
#if defined(PHYSICAL_TOUCH_LOCAL_PANEL_OFF)
    if (!physical_display_confirm_power(false)) {
        transport_report.error = 9;
        return;
    }
#elif defined(PHYSICAL_TOUCH_LOCAL_WAKE)
    if (!present_touch_pattern(false, ++frame_id)) {
        transport_report.error = 9;
        return;
    }
    ++physical_local_wake_report[3];
#endif
    for (uint32_t received = 0;;) {
#ifdef FACECLAW_CASE_UART_CONNECTED
        physical_case_uart_poll();
#endif
#if defined(FACECLAW_PHYSICAL_AUDIO_LIVE) && !defined(PHYSICAL_WAKE_WORD)
        if (!ble_audio_live_poll((uint16_t)transport_report.handle)) {
            transport_report.error = 18;
            return;
        }
#endif
#ifdef FACECLAW_LIVE_HCI
        transport_accepting_ingress = 1;
#endif
        while (received == transport_report.interrupts) {
#ifdef PHYSICAL_READY_TRACE
            ready_trace_idle();
#endif
#ifdef PHYSICAL_WAKE_WORD
            if (!ble_audio_live_poll((uint16_t)transport_report.handle, app_suspended, wake_now_ms())) {
                transport_report.error = 18;
                return;
            }
#endif
#ifdef FACECLAW_INPUT_FIXTURE
            // One input may send multiple HCI packets. Do not advertise an
            // ingress window between writes of the same input transaction.
            transport_accepting_ingress = 0;
            if (received != transport_report.interrupts) break;
#endif
#ifdef PHYSICAL_AWAKE_TOUCH
#ifdef PHYSICAL_PEER_UART_PROBE
            awake_peer_probe();
#endif
            awake_touch_poll((uint16_t)transport_report.handle);
#ifdef PHYSICAL_CONNECTED_WAKE_FALLBACK
            if (!poll_connected_touch_fallback(&frame_id, transport_report.handle != 0)) {
                transport_report.error = 9;
                return;
            }
#endif
#ifdef PHYSICAL_TOUCH_LOCAL_WAKE
            if (!poll_touch_local_wake(&frame_id, transport_report.handle != 0)) {
                transport_report.error = 9;
                return;
            }
#endif
#elif defined(FACECLAW_TOUCH_GPIO)
            struct TouchInput touch;
            bool touch_ready = touch_read_pending(&touch);
#ifndef FACECLAW_INPUT_FIXTURE
            (void)touch_ready;
#endif
#endif
#ifdef FACECLAW_CORDIO_PAIRING
            if (!cordio_pairing_poll(cordio_tick)) {
                transport_report.error = 12;
                return;
            }
#endif
#ifdef FACECLAW_CORDIO_CRYPTO_PROBE
            if (transport_report.ready && !cordio_crypto_poll()) {
                transport_report.error = 13;
                return;
            }
#endif
#ifdef FACECLAW_CORDIO_SESSION
            if (!cordio_session_ok()) {
                transport_report.error = 14;
                return;
            }
#endif
#ifdef FACECLAW_LIVE_HCI
            session_expire(&control_state, lease_tick);
            if (!blank_released_frame(&frame_id)) return;
#ifdef FACECLAW_APP_DISPLAY
            if (!app_suspended && !scene_session_poll(scene_clock_ms, &frame_id, ble_touch_source() == 1u)) {
                transport_report.error = 9;
                return;
            }
#endif
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
            if (!keyboard_poll((uint16_t)transport_report.handle, wake_clock_ms)) {
                transport_report.error = 19;
                return;
            }
#endif
#ifdef FACECLAW_ACCESSORY_LINK_FIXTURE
            if (transport_report.ready && !accessory_poll((uint16_t)transport_report.handle)) {
                transport_report.error = 19;
                return;
            }
#endif
#ifdef FACECLAW_PHYSICAL_AUDIO_REPLAY
            if (!ble_audio_replay_poll((uint16_t)transport_report.handle, wake_now_ms())) {
                transport_report.error = 18;
                return;
            }
#endif
#ifdef FACECLAW_INPUT_FIXTURE
            if (!show_wake_fallback(&frame_id)) return;
#ifdef FACECLAW_TOUCH_GPIO
            if (touch_ready && !local_touch((uint16_t)transport_report.handle, &touch)) {
                transport_report.error = 15;
                return;
            }
#endif
            if (!service_input_peer((uint16_t)transport_report.handle)) {
                transport_report.error = 15;
                return;
            }
            uint32_t mic_bytes = mic_input_fixture[0];
            if (mic_bytes) {
                uint8_t audio[MIC_LC3_BYTES];
                bool mixed = mic_bytes == MIC_LC3_BYTES;
                if (mixed || mic_bytes <= MIC_MAX_PCM_BYTES) {
                    for (unsigned byte = 0; byte < mic_bytes; ++byte) {
                        audio[byte] = (uint8_t)(mic_input_fixture[1 + byte / 4] >> (8 * (byte % 4)));
                    }
                    uint16_t handle = (uint16_t)transport_report.handle;
                    bool sent = mixed ? ble_mixed_mic_sample(handle, audio)
                                      : ble_mic_sample(handle, audio, mic_bytes, wake_clock_ms);
                    if (!sent) {
                        transport_report.error = 18;
                        return;
                    }
                }
                mic_input_fixture[0] = 0;
            }
            uint32_t header = ring_input_fixture[0];
            if (header) {
                const uint32_t tail = ring_input_fixture[1], tick = ring_input_fixture[2];
                ring_input_fixture[0] = 0;
                const uint8_t report[] = {
                    (uint8_t)header, (uint8_t)(header >> 8), (uint8_t)(header >> 16), (uint8_t)(header >> 24),
                    (uint8_t)tail, (uint8_t)(tail >> 8), (uint8_t)(tail >> 16),
                    (uint8_t)tick, (uint8_t)(tick >> 8), (uint8_t)(tick >> 16), (uint8_t)(tick >> 24),
                };
                if (control_state.framebuffer_active
                    && !route_ring((uint16_t)transport_report.handle, report)) {
                    transport_report.error = 15;
                    return;
                }
            }
            uint32_t input = input_sample;
            if (input) {
                input_sample = 0;
                const uint16_t connection = (uint16_t)transport_report.handle;
                bool sent = true;
                switch (input >> 16) {
                case 1:
                    if (control_state.wake_active) {
                        sent = ble_notify_idle_input(connection, (uint8_t)(input >> 8), (uint8_t)input);
                    }
                    break;
                case 2:
                    sent = ble_notify_wear(connection, (uint8_t)input);
                    break;
                case 3:
                    if (control_state.framebuffer_active) {
                        sent = ble_notify_head_motion(connection, (uint8_t)input);
                    }
                    break;
                case 4:
                    if (control_state.framebuffer_active) {
                        sent = ble_notify_foreground_touch(connection, (uint8_t)(input >> 8), (uint8_t)input);
                    }
                    break;
                case 5:
                    if (app_suspended && ((uint8_t)input == 1 || (uint8_t)input == 6)) {
                        uint8_t event = (uint8_t)input;
                        sent = offer_wake(connection, event == 1);
                        if (sent && ble_touch_source() == 1) sent = input_peer_send(INPUT_PEER_WAKE, &event);
                    }
                    break;
                case 6:
                    if ((uint8_t)input == 1) sent = ble_notify_wake_word(connection);
                    break;
                }
                if (!sent) {
                    transport_report.error = 15;
                    return;
                }
            }
#endif
#endif
#ifdef FACECLAW_INPUT_FIXTURE
            transport_accepting_ingress = 1;
#endif
            __asm volatile("wfe" ::: "memory");
        }
#ifdef FACECLAW_LIVE_HCI
        transport_accepting_ingress = 0;
#endif
        ++received;
        uint8_t incoming[MAX_PACKET];
        const uint8_t *packet = incoming;
        size_t length = read_packet(incoming);
#if defined(FACECLAW_HCI_READ_RETRY) && !defined(FACECLAW_PHYSICAL_TRANSPORT)
        if (!length) continue;
#endif
        if (!length) {
            transport_report.error = 3;
            return;
        }
#ifdef FACECLAW_COLD_START
#ifdef FACECLAW_CORDIO_CRYPTO_PROBE
        if (cordio_crypto_event(packet, length)) continue;
#endif
#ifdef FACECLAW_CORDIO_SESSION
        if (cordio_session_event(packet, length)) continue;
#endif
        if (!transport_report.ready) {
#ifdef FACECLAW_LIVE_HCI
            if (length < 2 || packet[0] != 4 || (packet[1] != 0x0e && packet[1] != 0xff)) {
                continue;
            }
#endif
            if (!ble_startup_receive(packet, length)) {
                transport_report.error = 5;
                return;
            }
            transport_report.ready = ble_is_ready();
            continue;
        }
#ifdef FACECLAW_LIVE_HCI
#ifdef FACECLAW_ACCESSORY_LINK_FIXTURE
        if (accessory_event(packet, length)) {
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
            if (!accessory_handle) accessory_acl.size = accessory_acl.target = 0;
#endif
            continue;
        }
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
        if (length >= 5 && packet[0] == 2 && accessory_handle
            && (u16(packet + 1) & 0x0fffu) == accessory_handle) {
            size_t assembled = reassemble_acl(&accessory_acl, (uint16_t)accessory_handle, packet, length);
            uint8_t *received = accessory_acl.bytes;
            if (assembled > 9 && u16(received + 7) == 6) {
                cordio_session_smp((uint16_t)accessory_handle, received + 1, assembled - 9);
            } else if (assembled > 9 && u16(received + 7) == ATT_CID && cordio_accessory_secure()) {
                if (accessory_keyboard_connected()) {
                    keyboard_receive_att(received + 9, assembled - 9);
                    continue;
                }
                const uint8_t *report = NULL;
                if (!accessory_r1_att((uint16_t)accessory_handle, received + 9, assembled - 9, &report)
                    || (report && !route_ring((uint16_t)transport_report.handle, report))) {
                    transport_report.error = 19;
                    return;
                }
            }
            continue;
        }
#endif
#endif
        if (length == 7 && packet[0] == 4 && packet[1] == 5 && packet[2] == 4
            && packet[3] == 0 && transport_report.handle && u16(packet + 4) == transport_report.handle) {
            if (!close_phone_link(packet[6], &frame_id)) return;
            continue;
        }
        if (packet[0] == 2) {
            length = reassemble_acl(&phone_acl, (uint16_t)transport_report.handle, packet, length);
            if (!length) continue;
            packet = phone_acl.bytes;
        }
#ifdef FACECLAW_FAST_LINK_REQUEST
        /* A central may decline; either response leaves the established link usable. */
        if (fast_link_requested && length == 15 && packet[0] == 2 && u16(packet + 7) == 5
            && packet[9] == 0x13 && packet[10] == FAST_LINK_IDENTIFIER && u16(packet + 11) == 2) continue;
#endif
#ifdef FACECLAW_PAIRING_PROBE
        if (length > 9 && packet[0] == 2 && u16(packet + 7) == BLE_SMP_CID) {
#ifdef FACECLAW_CORDIO_SESSION
            cordio_session_smp((uint16_t)transport_report.handle, phone_acl.bytes + 1, length - 9);
#else
            if (!ble_pairing_probe_smp((uint16_t)transport_report.handle, packet + 9, length - 9)) {
                transport_report.error = 11;
                return;
            }
#endif
            continue;
        }
#endif
        if (valid_att(packet, length) && packet[9] == 0x52 && length >= 12
            && u16(packet + 10) == BLE_WRITE_HANDLE && ble_notifications_enabled) {
            const uint8_t *tpl = packet + 12;
            size_t tpl_length = length - 12;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
            if (ble_touch_source() != 0 && keyboard_control_frame(tpl, tpl_length)) continue;
#endif
            uint8_t magic;
#ifdef FACECLAW_PAIRING_PROBE
            if (ble_pairing_probe_auth(tpl, tpl_length)) {
#ifdef FACECLAW_CORDIO_SESSION
                if (!cordio_session_auth(tpl)) {
#else
                if (!ble_pairing_probe_request((uint16_t)transport_report.handle)) {
#endif
                    transport_report.error = 11;
                    return;
                }
                continue;
            }
#endif
#if defined(FACECLAW_INPUT_FIXTURE) || defined(PHYSICAL_AWAKE_TOUCH)
            uint32_t now_ms = wake_now_ms();
#else
            uint32_t now_ms = lease_tick * 1000u;
#endif
            enum SettingsResult settings = session_settings(&control_state, tpl, tpl_length, lease_tick, now_ms, &magic);
            if (settings == SETTINGS_LEASE) {
                if (!blank_released_frame(&frame_id)) return;
                continue;
            }
#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_PHYSICAL_AUDIO_REPLAY) || defined(FACECLAW_PHYSICAL_AUDIO_LIVE)
            bool mic_handled;
            if (!ble_mic_command((uint16_t)transport_report.handle, tpl, tpl_length, now_ms, &mic_handled)) {
                transport_report.error = 18;
                return;
            }
            if (mic_handled) continue;
#endif
            bool prelude = settings == SETTINGS_IGNORED && ble_is_prelude(tpl, tpl_length);
#if defined(FACECLAW_INPUT_FIXTURE) || defined(FACECLAW_APP_DISPLAY)
            if (prelude) app_suspended = false;
            if (settings == SETTINGS_IGNORED && !prelude && ble_is_shutdown(tpl, tpl_length, &magic)) {
                app_suspended = true;
#if defined(FACECLAW_APP_DISPLAY) && !defined(FACECLAW_INPUT_FIXTURE)
                // The phone retains this link's compression stream across suspend.
                if (!ble_reply_shutdown((uint16_t)transport_report.handle, tpl[2], magic)) {
                    transport_report.error = 8;
                    return;
                }
#endif
                continue;
            }
#endif
#if defined(FACECLAW_BATTERY_FIXTURE) || defined(FACECLAW_PHYSICAL_BATTERY)
            if (settings == SETTINGS_IGNORED && !prelude && ble_case_info(tpl, tpl_length, &magic)) {
                if (!ble_reply_case_info((uint16_t)transport_report.handle, tpl[2], magic)) {
                    transport_report.error = 10;
                    return;
                }
                continue;
            }
#endif
            if (settings == SETTINGS_READ || prelude) {
                uint16_t handle = (uint16_t)transport_report.handle;
                bool replied = prelude ? ble_reply_prelude(handle, tpl[2])
                                      : ble_reply_settings(handle, tpl[2], magic);
                if (!replied) {
                    transport_report.error = 8;
                    return;
                }
                continue;
            }
        }
        session_expire(&control_state, lease_tick);
        if (!blank_released_frame(&frame_id)) return;
#endif
        if (valid_att(packet, length) && packet[9] != 0x52) {
            if (!ble_att_receive((uint16_t)transport_report.handle, packet + 9, length - 9)) {
                transport_report.error = 6;
                return;
            }
            continue;
        }
        if (length > 9 && packet[9] == 0x52 && !ble_notifications_enabled) {
            ++transport_report.rejected;
            continue;
        }
#endif
        if (accept_connection(packet, length)) {
            continue;
        }
#ifdef FACECLAW_COMPRESSED
        if (valid_att(packet, length) && length >= 19 && packet[9] == 0x52
            && u16(packet + 10) == BLE_WRITE_HANDLE && packet[18] == SID) {
#ifdef FACECLAW_APP_DISPLAY
            if (app_suspended) {
                ++transport_report.rejected;
                continue;
            }
#endif
            struct CfwRecord message;
            enum RecordResult result = cfw_record_receive(packet + 12, length - 12, &message);
            if (result == RECORD_PARTIAL) continue;
#ifdef FACECLAW_ACK_HISTORY
            if (result != RECORD_COMPLETE || message.reset_context) ack_history_count = 0;
#endif
            if (result == RECORD_REJECTED) {
                ++transport_report.rejected;
                continue;
            }
#ifdef FACECLAW_APP_DISPLAY
            if (!control_state.framebuffer_active) {
                ++transport_report.rejected;
                continue;
            }
            enum SceneResult scene_result = scene_session_record(message.body, message.length,
                scene_clock_ms, &frame_id, ble_touch_source() == 1u);
            if (scene_result == SCENE_OUTPUT_ERROR) {
                transport_report.error = 9;
                return;
            }
            if (scene_result == SCENE_REJECTED) {
                ++transport_report.rejected;
                continue;
            }
#ifdef FACECLAW_SCENE_CACHE
            if (scene_result == SCENE_CACHE_MISS) {
                /* A zero-size reply to SELECT is an expected miss, never a render ACK. */
                if (!acknowledge(message.stream, message.checksum, 0, message.lens, false)) {
                    transport_report.error = 4;
                    return;
                }
                continue;
            }
#endif
            if (scene_result == SCENE_PRESENTED) {
                transport_report.rendered = 1;
#ifdef PHYSICAL_AWAKE_TOUCH
                touch_trace_mark_present();
#endif
#ifdef PHYSICAL_CONNECTED_SLEEP
                physical_connected_sleep_report.at_present = physical_connected_sleep_report.core_returns;
#endif
            }
#else
            if (message.length == 1 && message.body[0] == PRESENT && !transport_report.rendered) {
                if (!display_submit(true, ++frame_id)) {
                    transport_report.error = 9;
                    return;
                }
                transport_report.rendered = 1;
            } else if (message.length < 2 || message.body[0] != 7 || message.body[1] != 0x7f) {
                ++transport_report.rejected;
                continue;
            }
#endif
#ifdef FACECLAW_FAST_LINK_REQUEST
            request_fast_link();
#endif
            if (!acknowledge(message.stream, message.checksum, message.length, message.lens, true)) {
                transport_report.error = 4;
                return;
            }
            ++transport_report.acknowledged;
#ifdef FACECLAW_MANAGED_OTA_APP
            if (scene_result == SCENE_PRESENTED) (void)ota_confirm_running();
#endif
            continue;
        }
#endif
        if (transport_report.rendered || !parse_present(packet, length)
#ifdef FACECLAW_LIVE_HCI
            || !control_state.framebuffer_active
#endif
        ) {
            ++transport_report.rejected;
            continue;
        }
        if (!display_submit(true, ++frame_id)) {
            transport_report.error = 9;
            return;
        }
        transport_report.rendered = 1;
        if (!acknowledge(packet[14], u16(packet + 24), 1, LENS, false)) {
            transport_report.error = 4;
            return;
        }
        transport_report.acknowledged = 1;
    }
}
