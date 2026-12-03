#include "input-peer.h"
#include "session-controls.h"

#define MMIO(address) (*(volatile uint32_t *)(address))
#define UART0(offset) MMIO(0x40039000u + (offset))
#define UART0_POWER (1u << 9)
#define FRAME_START 0xa7u

static uint8_t frame[15], used, expected;

#ifdef PHYSICAL_PEER_UART_TRACE
#define PEER_TRACE_CAPACITY 64u
enum PeerTraceStage {
    PEER_TX_BYTE, PEER_TX_TIMEOUT, PEER_RX_BYTE, PEER_RX_ERROR,
    PEER_RX_SYNC_REJECT, PEER_RX_KIND_REJECT, PEER_RX_CRC_REJECT,
    PEER_RX_FRAME, PEER_RX_DISCARD, PEER_ROUTE, PEER_BLE_NOTIFY,
};

volatile struct {
    uint32_t count, initial_uart[6], total[11];
    struct {
        uint32_t at_ms, detail;
    } events[PEER_TRACE_CAPACITY];
} physical_peer_uart_trace;

extern uint32_t touch_trace_clock_ms(void);

static void peer_trace(enum PeerTraceStage stage, uint32_t value)
{
    const uint32_t index = physical_peer_uart_trace.count++;
    ++physical_peer_uart_trace.total[stage];
    physical_peer_uart_trace.events[index % PEER_TRACE_CAPACITY].at_ms = touch_trace_clock_ms();
    physical_peer_uart_trace.events[index % PEER_TRACE_CAPACITY].detail = (uint32_t)stage << 24 | value;
}

void input_peer_trace_route(const struct InputPeerRecord *record, bool right, bool awake, bool accepted)
{
    const uint32_t flags = (uint32_t)right | (uint32_t)awake << 1 | (uint32_t)accepted << 2;
    peer_trace(PEER_ROUTE, (uint32_t)record->kind << 16 | flags);
}

void input_peer_trace_notify(bool result)
{
    peer_trace(PEER_BLE_NOTIFY, result);
}
#define TRACE_PEER(stage, value) peer_trace(stage, value)
#else
#define TRACE_PEER(stage, value) ((void)0)
#endif

#ifdef PHYSICAL_PEER_UART_TRACE
/* Apollo510 production pins offering UART0TX or UART0RX as function 4. */
static const uint8_t uart0_pads[] = {0, 2, 12, 20, 21, 30, 32, 34, 36, 41, 43,
                                   45, 47, 53, 55, 60, 62, 66, 68, 72, 74, 78};
volatile struct {
    uint32_t count;
    struct {
        uint32_t pin, config;
    } pads[sizeof(uart0_pads)];
} physical_peer_uart_pads;

static void input_peer_read_pads(void)
{
    for (unsigned index = 0; index < sizeof(uart0_pads); ++index) {
        const uint32_t pin = uart0_pads[index];
        physical_peer_uart_pads.pads[index].pin = pin;
        physical_peer_uart_pads.pads[index].config = MMIO(0x40010000u + pin * 4);
    }
    physical_peer_uart_pads.count = sizeof(uart0_pads);
}
#endif

#ifdef FACECLAW_PHYSICAL_TRANSPORT
static void input_peer_mux_forward(bool right)
{
#if defined(PHYSICAL_TOUCH_LOCAL_WAKE) || defined(PHYSICAL_AMBIENT_DISPLAY) || defined(PHYSICAL_CONNECTED_WAKE_FALLBACK)
    // Both temples can send peer records.
    (void)right;
    MMIO(0x40010400) = 0x73;
    MMIO(0x40010000) = (MMIO(0x40010000) & ~0x31fu) | 0x104u;
    MMIO(0x40010008) = (MMIO(0x40010008) & ~0x31fu) | 0x14u;
    MMIO(0x40010400) = 0;
#else
    const uint32_t pin = right ? 2u : 0u;
    const uint32_t pad = 0x40010000u + pin * 4;
    // Function 4, with the receiver input or transmitter push-pull output enabled.
    const uint32_t mode = right ? 0x14u : 0x104u;
    MMIO(0x40010400) = 0x73;
    MMIO(pad) = (MMIO(pad) & ~0x31fu) | mode;
    MMIO(0x40010400) = 0;
#endif
}

#endif

static uint8_t length_for(uint8_t kind)
{
    switch (kind) {
    case INPUT_PEER_RING: return 11;
    case INPUT_PEER_TOUCH: return 9;
    case INPUT_PEER_WAKE: return 1;
#ifdef PHYSICAL_AMBIENT_DISPLAY
    case INPUT_PEER_AMBIENT:
    case INPUT_PEER_AMBIENT_ACK: return 1;
#ifdef PHYSICAL_AMBIENT_SYNC
    case INPUT_PEER_AMBIENT_PREPARE: return 2;
    case INPUT_PEER_AMBIENT_READY:
    case INPUT_PEER_AMBIENT_ARMED:
    case INPUT_PEER_AMBIENT_CANCEL: return 1;
    case INPUT_PEER_AMBIENT_ARM: return 5;
    case INPUT_PEER_AMBIENT_CLOCK:
    case INPUT_PEER_AMBIENT_CLOCK_REPLY: return 9;
#endif
#endif
#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
    case INPUT_PEER_SLEEP_WAKE: return 1;
    case INPUT_PEER_SLEEP_ACK: return 2;
#endif
    default: return 0;
    }
}

#ifdef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
void input_peer_resume(void)
#else
static inline void input_peer_resume(void)
#endif
{
    UART0(0x24) = 13;
    UART0(0x28) = 1;
    UART0(0x2c) = 0x70;
    UART0(0x38) = 0;
    UART0(0x30) = 0x319;
}

bool input_peer_start(bool right)
{
    MMIO(0x40021004) |= UART0_POWER;
    for (unsigned tries = 0; tries < 1000; ++tries) {
        if (!(MMIO(0x40021008) & UART0_POWER)) continue;
        input_peer_resume();
#ifdef FACECLAW_PHYSICAL_TRANSPORT
        input_peer_mux_forward(right);
#else
        /* The virtual UART peer routes bytes in the Renode bridge. */
        (void)right;
#endif
#ifdef PHYSICAL_PEER_UART_TRACE
        input_peer_read_pads();
        physical_peer_uart_trace.initial_uart[0] = UART0(0x18);
        physical_peer_uart_trace.initial_uart[1] = UART0(0x24);
        physical_peer_uart_trace.initial_uart[2] = UART0(0x28);
        physical_peer_uart_trace.initial_uart[3] = UART0(0x2c);
        physical_peer_uart_trace.initial_uart[4] = UART0(0x30);
        physical_peer_uart_trace.initial_uart[5] = UART0(0x48);
#endif
        return true;
    }
    return false;
}

static bool send_byte(uint8_t value)
{
    for (unsigned tries = 0; tries < 1000; ++tries) {
        if (!(UART0(0x18) & (1u << 5))) {
            UART0(0) = value;
            TRACE_PEER(PEER_TX_BYTE, value);
            return true;
        }
    }
    TRACE_PEER(PEER_TX_TIMEOUT, value);
    return false;
}

bool input_peer_send(uint8_t kind, const uint8_t *data)
{
    uint8_t length = length_for(kind);
    if (!length) return false;
    uint8_t packet[15] = {FRAME_START, kind};
    for (unsigned index = 0; index < length; ++index) packet[2 + index] = data[index];
    uint16_t crc = faceclaw_crc(packet, length + 2);
    packet[length + 2] = (uint8_t)crc;
    packet[length + 3] = (uint8_t)(crc >> 8);
    for (unsigned index = 0; index < length + 4u; ++index) {
        if (!send_byte(packet[index])) return false;
    }
    return true;
}

#if defined(PHYSICAL_AMBIENT_LIVE) && defined(PHYSICAL_AWAKE_TOUCH)
static bool input_peer_poll_wire(struct InputPeerRecord *record)
#else
bool input_peer_poll(struct InputPeerRecord *record)
#endif
{
    for (unsigned budget = 0; budget < 32 && !(UART0(0x18) & (1u << 4)); ++budget) {
        uint32_t value = UART0(0);
        TRACE_PEER(PEER_RX_BYTE, value & 0xfffu);
        if (value > UINT8_MAX) {
            TRACE_PEER(PEER_RX_ERROR, value & 0xfffu);
            used = 0;
            UART0(4) = 0;
            continue;
        }
        if (!used && value != FRAME_START) {
            TRACE_PEER(PEER_RX_SYNC_REJECT, value);
            continue;
        }
        if (used == 1) {
            uint8_t length = length_for((uint8_t)value);
            if (!length) {
                TRACE_PEER(PEER_RX_KIND_REJECT, value);
                used = value == FRAME_START ? 1 : 0;
                continue;
            }
            expected = length + 4;
        }
        frame[used++] = (uint8_t)value;
        if (used < 2 || used != expected) continue;
        used = 0;
        uint16_t crc = (uint16_t)(frame[expected - 2] | frame[expected - 1] << 8);
        if (faceclaw_crc(frame, expected - 2) != crc) {
            TRACE_PEER(PEER_RX_CRC_REJECT, (uint32_t)frame[1] << 16 | crc);
            continue;
        }
        record->kind = frame[1];
        for (unsigned index = 0; index < expected - 4u; ++index) record->data[index] = frame[index + 2];
        TRACE_PEER(PEER_RX_FRAME, record->kind);
        return true;
    }
    return false;
}

#if defined(PHYSICAL_AMBIENT_LIVE) && defined(PHYSICAL_AWAKE_TOUCH)
/* Preserve touch events that arrive during the brightness handshake. */
enum { DEFERRED_TOUCH_CAPACITY = 8 };
static struct InputPeerRecord deferred_touch[DEFERRED_TOUCH_CAPACITY];
static unsigned touch_read, touch_write;
volatile uint32_t physical_peer_touch_overflows;

bool input_peer_poll_ambient(struct InputPeerRecord *record)
{
    if (!input_peer_poll_wire(record)) return false;
    if (record->kind != INPUT_PEER_TOUCH) return true;
    if (touch_write - touch_read < DEFERRED_TOUCH_CAPACITY) {
        deferred_touch[touch_write++ % DEFERRED_TOUCH_CAPACITY] = *record;
    } else {
        ++physical_peer_touch_overflows;
    }
    return false;
}

bool input_peer_poll(struct InputPeerRecord *record)
{
    if (touch_read != touch_write) {
        *record = deferred_touch[touch_read++ % DEFERRED_TOUCH_CAPACITY];
        return true;
    }
    return input_peer_poll_wire(record);
}
#endif

void input_peer_clear(void)
{
#if defined(PHYSICAL_AMBIENT_LIVE) && defined(PHYSICAL_AWAKE_TOUCH)
    touch_read = touch_write = 0;
#endif
    used = 0;
    for (unsigned budget = 0; budget < 32 && !(UART0(0x18) & (1u << 4)); ++budget) {
        const uint32_t value = UART0(0);
        TRACE_PEER(PEER_RX_DISCARD, value & 0xfffu);
        (void)value;
    }
}
