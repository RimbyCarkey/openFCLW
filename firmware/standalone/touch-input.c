#include "touch-input.h"
#include <stddef.h>

#define MMIO(address) (*(volatile uint32_t *)(address))
#define IOM5(offset) MMIO(0x40055000u + (offset))
#define TOUCH_PIN (1u << 27)
#define TOUCH_POWER (1u << 6)

static volatile bool pending;
volatile uint32_t touch_frames_read;
volatile uint32_t touch_invalid_frames;
volatile uint32_t touch_last_result;
static uint8_t proximity;

#ifdef PHYSICAL_AWAKE_TOUCH
#define TOUCH_TRACE_CAPACITY 16u

struct TouchReadTrace {
    uint32_t started_ms;
    uint32_t pointer_done_ms;
    uint32_t read_done_ms;
    uint32_t decoded_ms;
    uint32_t result;
    uint32_t frame_prefix;
    uint32_t subtype_mask;
};

volatile struct {
    uint32_t irq_count;
    uint32_t read_count;
    uint32_t first_present_ms;
    uint32_t irq_ms[TOUCH_TRACE_CAPACITY];
    struct TouchReadTrace reads[TOUCH_TRACE_CAPACITY];
} physical_touch_trace;

struct TouchGpioSample {
    uint32_t at_ms;
    uint32_t stage;
    uint32_t state;
};

volatile struct {
    uint32_t count;
    struct TouchGpioSample samples[32];
} physical_touch_gpio_trace;

static uint32_t last_gpio_state = UINT32_MAX;
static uint32_t last_gpio_poll_ms;

static void touch_trace_gpio(uint32_t stage, uint32_t now)
{
    const uint32_t state = ((MMIO(0x40010404) & TOUCH_PIN) ? 1u : 0u)
                           | ((MMIO(0x40010530) & TOUCH_PIN) ? 2u : 0u)
                           | ((MMIO(0x40010534) & TOUCH_PIN) ? 4u : 0u)
                           | ((MMIO(0xe000e204) & (1u << (56 - 32))) ? 8u : 0u);
    if (stage == 0 && state == last_gpio_state) return;
    last_gpio_state = state;
    uint32_t index = physical_touch_gpio_trace.count++;
    if (index < 32) {
        physical_touch_gpio_trace.samples[index].at_ms = now;
        physical_touch_gpio_trace.samples[index].stage = stage;
        physical_touch_gpio_trace.samples[index].state = state;
    }
}

void touch_trace_poll_gpio(void)
{
    const uint32_t now = touch_trace_clock_ms();
    if (now == last_gpio_poll_ms) return;
    last_gpio_poll_ms = now;
    touch_trace_gpio(0, now);
}

#endif

#ifdef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
bool touch_resume_bus(void)
#else
static inline bool touch_resume_bus(void)
#endif
{
    MMIO(0x40021004) |= TOUCH_POWER;
    if (!(MMIO(0x40021008) & TOUCH_POWER)) return false;

    // Apollo510 I2C 400 kHz profile: HFRC 24 MHz, total 0x1d, low 0x0e.
    IOM5(0x118) = 0x1d0e2301;
    IOM5(0x110) = 2;
    IOM5(0x2c0) = 0x3f270;
    IOM5(0x2c4) = 0x0c;
    return true;
}

bool touch_start(void)
{
    if (!touch_resume_bus()) return false;
    MMIO(0x40010400) = 0x73;
    MMIO(0x4001006c) = 0x53;
#ifdef PHYSICAL_TOUCH_BUS_INPUT
    // Leave the IOM5 mux, open-drain mode and pull-ups as found during RAM boot.
    MMIO(0x400100bc) |= 1u << 4;
    MMIO(0x400100c0) |= 1u << 4;
#endif
    MMIO(0x40010400) = 0;
    MMIO(0x40010538) = TOUCH_PIN;
    MMIO(0x40010530) |= TOUCH_PIN;
    MMIO(0xe000e104) = 1u << (56 - 32);
#ifdef PHYSICAL_AWAKE_TOUCH
    touch_trace_gpio(1, touch_trace_clock_ms());
#endif
    return true;
}

void touch_irq(void)
{
    if (MMIO(0x40010534) & TOUCH_PIN) {
        // Mask the input until the task owns the pending transaction.
        MMIO(0x40010530) &= ~TOUCH_PIN;
        MMIO(0x40010538) = TOUCH_PIN;
#ifdef PHYSICAL_AWAKE_TOUCH
        uint32_t index = physical_touch_trace.irq_count++;
        if (index < TOUCH_TRACE_CAPACITY) physical_touch_trace.irq_ms[index] = touch_trace_clock_ms();
#endif
        pending = true;
        __asm volatile("sev" ::: "memory");
    }
}

bool touch_decode(const uint8_t frame[16], struct TouchInput *input)
{
    input->count = 0;
    input->proximity = 0;
    if (frame[0] >= 3 || (frame[1] & 0x80)) return false;
    input->proximity = frame[0];

    // Normal-mode dispatch order and thresholds from Blackwall's stock
    // and Faceclaw38 IOM5 frame-consumption contract.
    uint8_t mask = frame[1];
    uint8_t distance = frame[2];
    if (mask & 0x01) input->subtype[input->count++] = TOUCH_PRESS;
    if ((mask & 0x04) && distance < 2) input->subtype[input->count++] = TOUCH_TAP;
    if (mask & 0x08) input->subtype[input->count++] = TOUCH_DOUBLE_TAP;
    if (mask & 0x10) input->subtype[input->count++] = distance == 2 ? TOUCH_TAP_HOLD : TOUCH_HOLD;
    if (mask & 0x20) input->subtype[input->count++] = TOUCH_SCROLL_BOTTOM;
    if (mask & 0x40) input->subtype[input->count++] = TOUCH_SCROLL_TOP;
    if (mask & 0x02) input->subtype[input->count++] = TOUCH_RELEASE;
    return true;
}

uint8_t touch_foreground_event(uint8_t subtype)
{
    switch (subtype) {
    case TOUCH_TAP: return 0;
    case TOUCH_DOUBLE_TAP: return 3;
    case TOUCH_SCROLL_TOP: return 1;
    case TOUCH_SCROLL_BOTTOM: return 2;
    case TOUCH_PRESS: case TOUCH_HOLD: return 9;
    case TOUCH_RELEASE: return 10;
    case TOUCH_TAP_HOLD: return 11;
    default: return UINT8_MAX;
    }
}

#ifdef PHYSICAL_TOUCH_IOM_TRACE
struct TouchIomSample {
    uint32_t at_ms, stage, command, command_status, fifo, interrupt_status, status;
};

volatile struct {
    uint32_t count;
    struct TouchIomSample samples[32];
} physical_touch_iom_trace;

static void touch_trace_iom(uint32_t stage)
{
    uint32_t index = physical_touch_iom_trace.count++;
    if (index >= 32) return;
    volatile struct TouchIomSample *sample = &physical_touch_iom_trace.samples[index];
    sample->at_ms = touch_trace_clock_ms();
    sample->stage = stage;
    sample->command = IOM5(0x120);
    sample->command_status = IOM5(0x12c);
    sample->fifo = IOM5(0x100);
    sample->interrupt_status = IOM5(0x204);
    sample->status = IOM5(0x248);
}
#define TRACE_IOM(stage) touch_trace_iom(stage)
#else
#define TRACE_IOM(stage) ((void)0)
#endif

#ifdef PHYSICAL_TOUCH_BUS_TRACE
#define TOUCH_IOM5_SCL (1u << (47 - 32))
#define TOUCH_IOM5_SDA (1u << (48 - 32))

struct TouchBusSample {
    uint32_t stage, poll, lines, command_status, interrupt_status, status;
};

volatile struct {
    uint32_t count, scl_pad, sda_pad;
    struct TouchBusSample samples[48];
} physical_touch_bus_trace;

static struct TouchBusSample last_bus_sample;

static void touch_trace_bus(uint32_t stage, uint32_t poll)
{
    const uint32_t lines = MMIO(0x40010408) & (TOUCH_IOM5_SCL | TOUCH_IOM5_SDA);
    const uint32_t command_status = IOM5(0x12c);
    const uint32_t interrupt_status = IOM5(0x204);
    const uint32_t status = IOM5(0x248);
    if (stage == 2 && lines == last_bus_sample.lines && command_status == last_bus_sample.command_status
        && interrupt_status == last_bus_sample.interrupt_status && status == last_bus_sample.status) return;
    if (stage == 0 && !physical_touch_bus_trace.count) {
        physical_touch_bus_trace.scl_pad = MMIO(0x400100bc);
        physical_touch_bus_trace.sda_pad = MMIO(0x400100c0);
    }
    last_bus_sample = (struct TouchBusSample){stage, poll, lines, command_status, interrupt_status, status};
    uint32_t index = physical_touch_bus_trace.count++;
    if (index < 48) physical_touch_bus_trace.samples[index] = last_bus_sample;
}
#define TRACE_BUS(stage, poll) touch_trace_bus(stage, poll)
#else
#define TRACE_BUS(stage, poll) ((void)0)
#endif

#ifdef PHYSICAL_TOUCH_BUS_BITS
#define TOUCH_BUS_BIT_CAPACITY 704u
volatile struct {
    uint32_t count, device_address, clock_config;
    uint16_t samples[TOUCH_BUS_BIT_CAPACITY];
} physical_touch_bus_bits;

static inline uint16_t touch_bus_bit_sample(void)
{
    const uint32_t lines = (MMIO(0x40010408) >> 15) & 3u;
    const uint32_t interrupts = IOM5(0x204) & 0x3ffu;
    return (uint16_t)(lines | (interrupts << 2));
}

static void touch_pointer_command(void)
{
    if (physical_touch_bus_bits.count) {
        IOM5(0x120) = 0x101;
        return;
    }
    physical_touch_bus_bits.device_address = IOM5(0x2c4);
    physical_touch_bus_bits.clock_config = IOM5(0x118);
    physical_touch_bus_bits.samples[0] = touch_bus_bit_sample();
    IOM5(0x120) = 0x101;
    // Keep pin and flag reads consecutive to preserve short line transitions.
    for (unsigned i = 1; i < TOUCH_BUS_BIT_CAPACITY; ++i) {
        physical_touch_bus_bits.samples[i] = touch_bus_bit_sample();
    }
    physical_touch_bus_bits.count = TOUCH_BUS_BIT_CAPACITY;
}
#else
static inline void touch_pointer_command(void)
{
    IOM5(0x120) = 0x101;
}
#endif

static bool wait_iom(bool pointer_write)
{
#ifndef PHYSICAL_TOUCH_BUS_TRACE
    (void)pointer_write;
#endif
    // A stalled peripheral must give control back to the radio loop.
    for (unsigned attempts = 0; attempts < 10000; ++attempts) {
#ifdef PHYSICAL_TOUCH_BUS_TRACE
        if (pointer_write) TRACE_BUS(2, attempts);
#endif
#ifdef PHYSICAL_TOUCH_WAIT_CMDACT
        // STATUS.CMDACT stays set until the command and FIFO synchronization finish.
        if (!(IOM5(0x248) & (1u << 1))) return true;
#else
        if (!(IOM5(0x12c) & 31u)) return true;
#endif
    }
    return false;
}

#ifdef PHYSICAL_TOUCH_WAIT_RX
static bool touch_wait_rx_word(void)
{
    // FIFOPTR.FIFO1SIZ is the number of bytes available to FIFOPOP.
    for (unsigned attempts = 0; attempts < 10000; ++attempts) {
        if (((IOM5(0x100) >> 16) & 0xffu) >= 4) return true;
    }
    return false;
}
#endif

static void touch_rearm(void)
{
#ifdef PHYSICAL_AWAKE_TOUCH
    touch_trace_gpio(2, touch_trace_clock_ms());
#endif
    MMIO(0x40010530) |= TOUCH_PIN;
#ifdef PHYSICAL_AWAKE_TOUCH
    touch_trace_gpio(3, touch_trace_clock_ms());
#endif
}

static bool touch_read_report(struct TouchInput *input)
{
#ifdef PHYSICAL_AWAKE_TOUCH
    uint32_t index = physical_touch_trace.read_count++;
    volatile struct TouchReadTrace *trace = index < TOUCH_TRACE_CAPACITY
        ? &physical_touch_trace.reads[index] : NULL;
    if (trace) trace->started_ms = touch_trace_clock_ms();
#endif
#ifdef PHYSICAL_TOUCH_WAIT_RX
    uint8_t frame[16] = {0};
    bool rx_timeout = false;
#else
    uint8_t frame[16];
#endif
    IOM5(0x11c) = 0x10;
    TRACE_IOM(0);
    IOM5(0x10c) = 3;
    TRACE_IOM(1);
    TRACE_BUS(0, 0);
    touch_pointer_command();
    TRACE_BUS(1, 0);
    TRACE_IOM(2);
    bool valid = wait_iom(true);
    TRACE_BUS(3, 0);
    TRACE_IOM(3);
#ifdef PHYSICAL_AWAKE_TOUCH
    if (trace) {
        trace->pointer_done_ms = touch_trace_clock_ms();
        trace->result = valid ? 2u : 1u;
    }
#endif
    if (valid) {
        IOM5(0x120) = 0x1002;
        TRACE_IOM(4);
        for (unsigned offset = 0; offset < sizeof(frame); offset += 4) {
#ifdef PHYSICAL_TOUCH_WAIT_RX
            if (!touch_wait_rx_word()) {
                rx_timeout = true;
                TRACE_IOM(6);
                break;
            }
#endif
            // The stock polling operation drains one word at a time.
            TRACE_IOM(5);
            uint32_t word = IOM5(0x108);
            for (unsigned byte = 0; byte < 4; ++byte) {
                frame[offset + byte] = (uint8_t)(word >> (8 * byte));
            }
        }
        valid = wait_iom(false);
        TRACE_IOM(7);
#ifdef PHYSICAL_AWAKE_TOUCH
        if (trace) {
            trace->read_done_ms = touch_trace_clock_ms();
            trace->result = valid ? 4u : 3u;
#ifdef PHYSICAL_TOUCH_WAIT_RX
            if (rx_timeout) trace->result = 7u;
#endif
            trace->frame_prefix = (uint32_t)frame[0] | (uint32_t)frame[1] << 8
                                  | (uint32_t)frame[2] << 16;
        }
#endif
    }
    if (valid) IOM5(0x11c) = 0;
    TRACE_IOM(8);
#ifdef PHYSICAL_TOUCH_WAIT_RX
    if (rx_timeout) valid = false;
#endif
#ifndef PHYSICAL_TOUCH_LOW_REREAD
    touch_rearm();
#endif
    ++touch_frames_read;
    bool decoded = valid && touch_decode(frame, input);
#ifdef PHYSICAL_AWAKE_TOUCH
    if (trace && valid) {
        trace->decoded_ms = touch_trace_clock_ms();
        trace->result = decoded ? 6u : 5u;
        if (decoded) {
            uint32_t subtypes = 0;
            for (unsigned item = 0; item < input->count; ++item) subtypes |= 1u << input->subtype[item];
            trace->subtype_mask = subtypes;
        }
    }
#endif
    if (!decoded) {
        ++touch_invalid_frames;
        touch_last_result = 0;
        return false;
    }
    if (input->proximity && input->proximity != proximity) {
        proximity = input->proximity;
    } else {
        input->proximity = 0;
    }
    touch_last_result = (uint32_t)input->proximity << 16 | (uint32_t)input->count << 8;
    if (input->count) touch_last_result |= input->subtype[0];
    return true;
}

bool touch_read_pending(struct TouchInput *input)
{
    if (!pending) return false;
    pending = false;
    bool decoded = touch_read_report(input);
#ifdef PHYSICAL_TOUCH_LOW_REREAD
    if (!(MMIO(0x40010404) & TOUCH_PIN)) {
        struct TouchInput retry;
        touch_trace_gpio(4, touch_trace_clock_ms());
        bool retry_decoded = touch_read_report(&retry);
        touch_trace_gpio(5, touch_trace_clock_ms());
        if (retry_decoded) {
            for (unsigned item = 0; item < retry.count; ++item) {
                if (retry.subtype[item] != TOUCH_TAP) continue;
                *input = retry;
                decoded = true;
                break;
            }
        }
    }
    touch_rearm();
#endif
    return decoded;
}

#ifdef PHYSICAL_AWAKE_TOUCH
void touch_trace_mark_present(void)
{
    if (!physical_touch_trace.first_present_ms) {
        physical_touch_trace.first_present_ms = touch_trace_clock_ms();
    }
}
#endif
