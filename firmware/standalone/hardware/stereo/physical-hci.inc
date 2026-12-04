/* EM9305 transactions on the physical IOM6 bus. */
static uint8_t h4_rx[512];
static size_t h4_used;

enum { ZERO_HANDLE_ALIAS = 0x0eff };
volatile uint32_t physical_connection_event[4];
volatile uint32_t physical_acl_event[3];
static bool alias_active;

#ifdef PHYSICAL_READY_TRACE
static uint32_t hci_read_tick(void);

enum { READY_IDLE, READY_GPIO_IRQ, READY_SPI_BEGIN, READY_SPI_HEADER, READY_SPI_PAYLOAD,
       READY_SPI_TIMEOUT, READY_H4_PACKET, READY_SPI_BAD_HEADER };
enum { READY_HIGH = 1, READY_GPIO_LATCH = 2, READY_GPIO_ENABLED = 4,
       READY_NVIC_PENDING = 8, READY_NVIC_ENABLED = 16 };
enum { READY_IRQ_CAPACITY = 24, READY_HOST_CAPACITY = 64 };
/* Four bytes per sample keep the traces inside the recovery-retained BSS.
 * The full last tick anchors the 3.90625 ms samples in each ring. */
struct ReadyTraceEntry {
    uint16_t crystal_tick_div128;
    uint8_t value, kind_and_state;
};
_Static_assert(sizeof(struct ReadyTraceEntry) == 4, "Unexpected READY trace entry layout");

/* Each ring has one writer, including when the GPIO handler preempts SPI. */
volatile struct {
    uint32_t count, crystal_tick, host_tick;
    struct ReadyTraceEntry entries[READY_IRQ_CAPACITY];
} physical_ready_irq_trace;
volatile struct {
    uint32_t count, crystal_tick, host_tick;
    struct ReadyTraceEntry entries[READY_HOST_CAPACITY];
} physical_ready_host_trace;

static uint8_t ready_trace_state(void)
{
    const uint32_t nvic = 1u << (59 - 32);
    return ((READY & RADIO_PIN) ? READY_HIGH : 0)
         | ((IRQ_STATUS & RADIO_PIN) ? READY_GPIO_LATCH : 0)
         | ((MMIO(0x40010560) & RADIO_PIN) ? READY_GPIO_ENABLED : 0)
         | ((MMIO(0xe000e204) & nvic) ? READY_NVIC_PENDING : 0)
         | ((MMIO(0xe000e104) & nvic) ? READY_NVIC_ENABLED : 0);
}

static void ready_trace_irq(void)
{
    const uint32_t count = physical_ready_irq_trace.count;
    const uint32_t tick = MMIO(0x40008804);
    physical_ready_irq_trace.entries[count % READY_IRQ_CAPACITY] = (struct ReadyTraceEntry){
        (uint16_t)(tick >> 7), (uint8_t)(transport_report.interrupts + 1),
        (READY_GPIO_IRQ << 5) | ready_trace_state() | READY_GPIO_LATCH,
    };
    physical_ready_irq_trace.crystal_tick = tick;
    physical_ready_irq_trace.host_tick = hci_read_tick();
    physical_ready_irq_trace.count = count + 1;
}

static void ready_trace_host(uint8_t kind, uint8_t value, uint8_t state)
{
    const uint32_t count = physical_ready_host_trace.count;
    const uint32_t tick = MMIO(0x40008804);
    physical_ready_host_trace.entries[count % READY_HOST_CAPACITY] = (struct ReadyTraceEntry){
        (uint16_t)(tick >> 7), value, (uint8_t)((kind << 5) | state),
    };
    physical_ready_host_trace.crystal_tick = tick;
    physical_ready_host_trace.host_tick = hci_read_tick();
    physical_ready_host_trace.count = count + 1;
}

static void ready_trace_idle(void)
{
    static uint8_t previous = UINT8_MAX;
    static uint32_t last_tick;
    const uint8_t state = ready_trace_state();
    const uint32_t tick = MMIO(0x40008804);
    if (state == previous && tick - last_tick < 65536u) return;
    ready_trace_host(READY_IDLE, (uint8_t)transport_report.interrupts, state);
    previous = state;
    last_tick = tick;
}
#endif

#ifdef PHYSICAL_AUDIO_TX_TRACE
enum { AUDIO_TX_TRACE_CAPACITY = 176 };
enum { AUDIO_TX_SENT = 1, AUDIO_TX_FAILED, ACL_TX_SENT, ACL_COMPLETED, ACL_DISCONNECTED,
       AUDIO_CREDIT_SKIP };
volatile struct {
    uint32_t count, omitted, outstanding, max_outstanding, unmatched_credits;
    uint32_t submitted, completed;
} physical_audio_tx_trace;
/* Keep timestamps in the recovery-retained RAM used by the aggregate counters. */
volatile struct {
    uint32_t tick;
    uint8_t outstanding, elapsed_ticks, value, kind_and_retries;
} physical_audio_tx_entries[AUDIO_TX_TRACE_CAPACITY];
_Static_assert(sizeof(physical_audio_tx_entries[0]) == 8, "Unexpected audio trace layout");
static bool audio_tx_recording;
static uint16_t audio_tx_handle;

static void audio_tx_event(uint8_t kind, uint16_t value, unsigned zero_writes, uint32_t elapsed)
{
    if (!audio_tx_recording) return;
    uint32_t index = physical_audio_tx_trace.count;
    if (index == AUDIO_TX_TRACE_CAPACITY) {
        ++physical_audio_tx_trace.omitted;
        return;
    }
    const uint32_t pending = physical_audio_tx_trace.outstanding;
    physical_audio_tx_entries[index].tick = MMIO(0x40008804);
    physical_audio_tx_entries[index].outstanding = pending > 255 ? 255 : pending;
    physical_audio_tx_entries[index].elapsed_ticks = elapsed > 255 ? 255 : elapsed;
    physical_audio_tx_entries[index].value = value > 255 ? 255 : value;
    physical_audio_tx_entries[index].kind_and_retries = (kind << 5) | (zero_writes > 31 ? 31 : zero_writes);
    physical_audio_tx_trace.count = index + 1;
}

#ifdef PHYSICAL_AUDIO_CREDIT_LIMIT
volatile uint32_t physical_audio_credit_skips;

bool physical_audio_credit_available(uint8_t counter)
{
    if (physical_audio_tx_trace.outstanding < PHYSICAL_AUDIO_CREDIT_LIMIT) return true;
    audio_tx_recording = true;
    ++physical_audio_credit_skips;
    audio_tx_event(AUDIO_CREDIT_SKIP, counter, 0, 0);
    return false;
}
#endif

static void audio_tx_ingress(const uint8_t *packet, size_t length)
{
    if (packet[0] != 4 || length < 4) return;
    if (packet[1] == 0x3e && length >= 8 && (packet[3] == 1 || packet[3] == 0x0a)
        && !packet[4] && packet[7] == 1) {
        audio_tx_handle = u16(packet + 5) & 0x0fffu;
        physical_audio_tx_trace.outstanding = 0;
    } else if (packet[1] == 5 && length == 7 && !packet[3]
               && (u16(packet + 4) & 0x0fffu) == audio_tx_handle) {
        audio_tx_event(ACL_DISCONNECTED, packet[6], 0, 0);
        physical_audio_tx_trace.outstanding = 0;
    } else if (packet[1] == 0x13 && length == 4u + 4u * packet[3]) {
        for (size_t offset = 4; offset < length; offset += 4) {
            if ((u16(packet + offset) & 0x0fffu) != audio_tx_handle) continue;
            uint32_t credits = u16(packet + offset + 2);
            physical_audio_tx_trace.completed += credits;
            uint32_t pending = physical_audio_tx_trace.outstanding;
            if (credits > pending) {
                physical_audio_tx_trace.unmatched_credits += credits - pending;
                pending = credits;
            }
            physical_audio_tx_trace.outstanding = pending - credits;
            audio_tx_event(ACL_COMPLETED, (uint16_t)credits, 0, 0);
        }
    }
}
#endif

#ifdef PHYSICAL_HCI_READ_TRACE
static uint32_t hci_read_tick(void);

enum { HCI_READ_TRACE_MAGIC = 0x48434931u };
volatile struct {
    uint32_t magic, header_reads, bad_status, empty_header, buffer_overflow;
    uint32_t ready_low_after_header, fifo_timeout, invalid_h4, packets;
    uint32_t last_header_tick, last_packet_tick, last_anomaly_tick;
    uint32_t last_event, disconnect_events, disconnect_tick, disconnect_fields;
    uint32_t advertising_update_completions, last_advertising_update_tick;
} physical_hci_read_trace;
_Static_assert(sizeof(physical_hci_read_trace) == 72, "Unexpected HCI readback layout");

static void hci_read_header(uint32_t header, size_t count)
{
    const uint32_t tick = hci_read_tick();
    physical_hci_read_trace.magic = HCI_READ_TRACE_MAGIC;
    ++physical_hci_read_trace.header_reads;
    physical_hci_read_trace.last_header_tick = tick;
    if ((header & 255u) != 0xc0) {
        ++physical_hci_read_trace.bad_status;
    } else if (!count) {
        ++physical_hci_read_trace.empty_header;
    } else if (count > sizeof(h4_rx) - h4_used) {
        ++physical_hci_read_trace.buffer_overflow;
    } else if (!(READY & RADIO_PIN)) {
        ++physical_hci_read_trace.ready_low_after_header;
    } else {
        return;
    }
    physical_hci_read_trace.last_anomaly_tick = tick;
}

static void hci_read_complete(const uint8_t *packet, size_t length)
{
    const uint32_t tick = hci_read_tick();
    ++physical_hci_read_trace.packets;
    physical_hci_read_trace.last_packet_tick = tick;
    if (packet[0] != 4 || length < 3) return;
    physical_hci_read_trace.last_event = packet[1];
    if (length == 7 && packet[1] == 5) {
        ++physical_hci_read_trace.disconnect_events;
        physical_hci_read_trace.disconnect_tick = tick;
        physical_hci_read_trace.disconnect_fields =
            (uint32_t)packet[3] << 24 | (uint32_t)packet[6] << 16 | u16(packet + 4);
    }
    if (length >= 7 && packet[1] == 0x0e && u16(packet + 4) == 0x2008) {
        ++physical_hci_read_trace.advertising_update_completions;
        physical_hci_read_trace.last_advertising_update_tick = tick;
    }
}
#endif

static void translate_ingress(uint8_t *packet, size_t length)
{
#ifdef PHYSICAL_AUDIO_TX_TRACE
    audio_tx_ingress(packet, length);
#endif
    size_t offset = 0;
    if (packet[0] == 2 && length >= 5) {
        ++physical_acl_event[0];
        physical_acl_event[1] = u16(packet + 1);
        if (length >= 9) physical_acl_event[2] = u16(packet + 7);
        offset = 1;
    } else if (packet[0] == 4 && length >= 8 && packet[1] == 0x3e
               && (packet[3] == 1 || packet[3] == 0x0a)) {
        ++physical_connection_event[0];
        physical_connection_event[1] = u16(packet + 5);
        physical_connection_event[2] = packet[3];
        physical_connection_event[3] = packet[4] | ((unsigned)packet[7] << 8);
        if (!packet[4] && packet[7] == 1 && u16(packet + 5) == 0) {
            alias_active = true;
            offset = 5;
        }
    } else if (packet[0] == 4 && length >= 7 && (packet[1] == 5 || packet[1] == 8
               || (packet[1] == 0x3e && packet[3] == 5))) {
        offset = 4;
    }
    if (!alias_active || !offset || (u16(packet + offset) & 0x0fffu)) return;
    set_u16(packet + offset, (u16(packet + offset) & 0xf000u) | ZERO_HANDLE_ALIAS);
    if (packet[0] == 4 && packet[1] == 5) alias_active = false;
}

static bool wait_fifo(size_t count)
{
    for (unsigned tries = 0; tries < 50000; ++tries)
        if (((IOM(0x100) >> 16) & 255u) >= count) return true;
    return false;
}

static uint32_t exchange_header(uint8_t opcode)
{
    IOM(0x280) = 4;
    IOM(0x120) = 0x201;
    IOM(0x10c) = opcode;
    return wait_fifo(2) ? IOM(0x108) & 65535u : 0;
}

#ifdef FACECLAW_HCI_READ_RETRY
#include "hci-read-header.inc"
#endif

static size_t packet_size(const uint8_t *bytes, size_t count)
{
    if (!count) return 0;
    if (bytes[0] == 4) return count >= 3 ? 3u + bytes[2] : 0;
    if (bytes[0] == 2) return count >= 5 ? 5u + u16(bytes + 3) : 0;
    return MAX_PACKET + 1u;
}

static size_t read_packet(uint8_t *bytes)
{
    size_t length = packet_size(h4_rx, h4_used);
    if ((!length || length > h4_used) && (READY & RADIO_PIN)) {
#ifdef PHYSICAL_READY_TRACE
        ready_trace_host(READY_SPI_BEGIN, h4_used > UINT8_MAX ? UINT8_MAX : (uint8_t)h4_used,
                         ready_trace_state());
#endif
#ifdef FACECLAW_HCI_READ_RETRY
        size_t count = read_radio_header(sizeof(h4_rx) - h4_used);
        if (!count) return 0;
#else
        MMIO(0x40010468) = RADIO_PIN;
        uint32_t header = exchange_header(0x81);
        size_t count = header >> 8;
#ifdef PHYSICAL_READY_TRACE
        const uint8_t status = (uint8_t)header;
        ready_trace_host(status == 0xc0 ? READY_SPI_HEADER : READY_SPI_BAD_HEADER,
                         status == 0xc0 ? (uint8_t)count : status, ready_trace_state());
#endif
#ifdef PHYSICAL_HCI_READ_TRACE
        hci_read_header(header, count);
#endif
        if ((header & 255u) != 0xc0 || !count || count > sizeof(h4_rx) - h4_used) {
            MMIO(0x4001044c) = RADIO_PIN;
            return 0;
        }
#endif
        IOM(0x280) = 0;
        IOM(0x120) = (uint32_t)(count << 8) | 2;
        for (size_t offset = 0; offset < count;) {
            size_t n = count - offset < 4 ? count - offset : 4;
            if (!wait_fifo(n)) {
                MMIO(0x4001044c) = RADIO_PIN;
                h4_used = 0;
#ifdef PHYSICAL_READY_TRACE
                ready_trace_host(READY_SPI_TIMEOUT, (uint8_t)offset, ready_trace_state());
#endif
#ifdef PHYSICAL_HCI_READ_TRACE
                ++physical_hci_read_trace.fifo_timeout;
                physical_hci_read_trace.last_anomaly_tick = hci_read_tick();
#endif
                return 0;
            }
            uint32_t word = IOM(0x108);
            for (unsigned i = 0; i < n; ++i)
                h4_rx[h4_used++] = (uint8_t)(word >> (8u * i));
            offset += n;
        }
        MMIO(0x4001044c) = RADIO_PIN;
#ifdef PHYSICAL_READY_TRACE
        ready_trace_host(READY_SPI_PAYLOAD, (uint8_t)count, ready_trace_state());
#endif
        length = packet_size(h4_rx, h4_used);
    }
    if (length > MAX_PACKET) {
#ifdef PHYSICAL_HCI_READ_TRACE
        ++physical_hci_read_trace.invalid_h4;
        physical_hci_read_trace.last_anomaly_tick = hci_read_tick();
#endif
        h4_used = 0;
        ++transport_report.rejected;
        return 0;
    }
    if (!length || length > h4_used) return 0;
    for (size_t i = 0; i < length; ++i) bytes[i] = h4_rx[i];
    h4_used -= length;
    for (size_t i = 0; i < h4_used; ++i) h4_rx[i] = h4_rx[length + i];
#ifdef PHYSICAL_HCI_READ_TRACE
    hci_read_complete(bytes, length);
#endif
#ifdef PHYSICAL_READY_TRACE
    ready_trace_host(READY_H4_PACKET, bytes[0] == 4 ? bytes[1] : 0xff, ready_trace_state());
#endif
    translate_ingress(bytes, length);
    return length;
}

static size_t write_packet(const uint8_t *bytes, size_t length)
{
    MMIO(0x40010468) = RADIO_PIN;
    uint32_t header = 0;
    for (unsigned tries = 0; tries < 50000 && !(READY & RADIO_PIN); ++tries) {}
    if (READY & RADIO_PIN) header = exchange_header(0x42);
    size_t space = (header & 255u) == 0xc0 ? header >> 8 : 0;
    if (length > space) length = space;
    if (length) {
        IOM(0x120) = (uint32_t)(length << 8) | 1;
        for (size_t offset = 0; offset < length;) {
            size_t n = length - offset < 4 ? length - offset : 4;
            uint32_t word = 0;
            for (unsigned i = 0; i < n; ++i) word |= (uint32_t)bytes[offset++] << (i * 8);
            IOM(0x10c) = word;
            if (!wait_fifo(n)) {
                MMIO(0x4001044c) = RADIO_PIN;
                return 0;
            }
            (void)IOM(0x108);
        }
    }
    MMIO(0x4001044c) = RADIO_PIN;
    return length;
}

bool transport_send(const uint8_t *packet, size_t length)
{
    uint8_t translated[MAX_PACKET];
    size_t offset = 0;
    if (length >= 5 && packet[0] == 2) {
        offset = 1;
    } else if (length >= 6 && packet[0] == 1
               && ((packet[2] == 0x20 && (packet[1] == 0x1a || packet[1] == 0x1b))
                   || (packet[2] == 4 && packet[1] == 6))) {
        offset = 4;
    }
    if (alias_active && offset && (u16(packet + offset) & 0x0fffu) == ZERO_HANDLE_ALIAS) {
        if (length > sizeof(translated)) return false;
        for (size_t i = 0; i < length; ++i) translated[i] = packet[i];
        set_u16(translated + offset, u16(packet + offset) & 0xf000u);
        packet = translated;
    }
#ifdef PHYSICAL_AUDIO_TX_TRACE
    const bool counted_acl = length >= 5 && packet[0] == 2
        && (u16(packet + 1) & 0x0fffu) == audio_tx_handle;
    const bool audio = counted_acl && length == 217 && packet[9] == 0x1b
        && u16(packet + 10) == 0x004a;
    const uint8_t counter = audio ? packet[length - 1] : 0;
    unsigned zero_writes = 0;
    if (audio) audio_tx_recording = true;
    const uint32_t started = audio_tx_recording ? MMIO(0x40008804) : 0;
#endif
    while (length) {
        size_t written = 0;
        for (unsigned retries = 0; retries < 64 && !written; ++retries) {
            written = write_packet(packet, length > TX_CHUNK ? TX_CHUNK : length);
#ifdef PHYSICAL_AUDIO_TX_TRACE
            if (!written) ++zero_writes;
#endif
            if (!written) for (volatile unsigned delay = 0; delay < 15000; ++delay) {}
        }
        if (!written) {
#ifdef PHYSICAL_AUDIO_TX_TRACE
            if (audio) audio_tx_event(AUDIO_TX_FAILED, counter, zero_writes, MMIO(0x40008804) - started);
#endif
            return false;
        }
        packet += written;
        length -= written;
    }
#ifdef PHYSICAL_AUDIO_TX_TRACE
    if (counted_acl) {
        ++physical_audio_tx_trace.submitted;
        uint32_t outstanding = ++physical_audio_tx_trace.outstanding;
        if (outstanding > physical_audio_tx_trace.max_outstanding)
            physical_audio_tx_trace.max_outstanding = outstanding;
        audio_tx_event(audio ? AUDIO_TX_SENT : ACL_TX_SENT, counter, zero_writes,
                       audio_tx_recording ? MMIO(0x40008804) - started : 0);
    }
#endif
    return true;
}

#ifdef PHYSICAL_CONTROLLER_PROBE
/* One local HCI Read Local Version command, scheduled on the crystal clock.
 * Keep a host-loop heartbeat even if command traffic has stopped. */
static volatile struct {
    uint32_t started_at, last_poll_at, last_poll_ready, attempt_at;
    uint32_t ready_before_send, send_return, sent_at, reply_at, reply_status;
} physical_controller_probe;

static void controller_probe_poll(void)
{
    const uint32_t now = MMIO(0x40008804);
    if (!physical_controller_probe.started_at)
        physical_controller_probe.started_at = now;
    if (now - physical_controller_probe.last_poll_at >= 32768u) {
        physical_controller_probe.last_poll_at = now;
        physical_controller_probe.last_poll_ready = ready_trace_state();
    }
    if (physical_controller_probe.attempt_at || !transport_report.handle
        || now - physical_controller_probe.started_at < PHYSICAL_CONTROLLER_PROBE * 32768u)
        return;
    static const uint8_t read_local_version[] = {1, 0x01, 0x10, 0};
    physical_controller_probe.ready_before_send = ready_trace_state();
    physical_controller_probe.attempt_at = now;
    const bool sent = transport_send(read_local_version, sizeof(read_local_version));
    physical_controller_probe.sent_at = MMIO(0x40008804);
    physical_controller_probe.send_return = sent ? 1u : 2u;
}

static bool controller_probe_receive(const uint8_t *packet, size_t length)
{
    if (physical_controller_probe.send_return != 1u || physical_controller_probe.reply_at
        || length < 7u || packet[0] != 4u || packet[1] != 0x0eu || u16(packet + 4) != 0x1001u)
        return false;
    physical_controller_probe.reply_status = packet[6];
    physical_controller_probe.reply_at = MMIO(0x40008804);
    return true;
}
#endif
