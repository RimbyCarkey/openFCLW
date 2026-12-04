/* Right-temple GX8002 control and I2S0 receive for the RAM audio trial. */
#include <lc3.h>

#include "gx8002-live.h"

#ifdef PHYSICAL_WAKE_WORD
#include "wake-word.h"
#endif

#ifndef GX8002_REG
#define GX8002_REG(address) (*(volatile uint32_t *)(uintptr_t)(address))
#define GX8002_DSB() __asm volatile("dsb" ::: "memory")
#define GX8002_SYNC() __asm volatile("dsb\n\tisb" ::: "memory")
#endif
#define REG(address) GX8002_REG(address)
#define PAD(pin) REG(0x40010000u + 4u * (pin))
#define PAD_KEY REG(0x40010400u)
#define TIMER_CONFIG REG(0x40008800u)
#define TIMER_COUNTER REG(0x40008804u)
#define DEVICE_POWER REG(0x40021004u)
#define DEVICE_STATUS REG(0x40021008u)
#define AUDIO_POWER REG(0x4002100cu)
#define AUDIO_STATUS REG(0x40021010u)
#define FORCE_CLOCK REG(0x40004044u)
/* Apollo510 WT4, WTS4 and WTC4 cover GPIO128–159. */
#define GPIO_OUTPUT REG(0x40010430u)
#define GPIO_SET REG(0x4001044cu)
#define GPIO_CLEAR REG(0x40010468u)
#define UART(offset) REG(0x4003c000u + (offset))
#define I2S(offset) REG(0x40208000u + (offset))
#define UART_POWER (1u << 12)
#define I2S_POWER 0x40u
#define DMA_COMPLETE 0x10u
#define RX_DMA_ERROR 0x04u
#define DMA_AUTOCLEAR (1u << 24)
#define DMA_SENTINEL 0xa5a5f00du

enum { FRAME_WORDS = 160, DMA_WORDS = 800, FRAME_BYTES = 40 };
_Static_assert(DMA_WORDS / FRAME_WORDS * FRAME_BYTES == MIC_LC3_BYTES, "Mixed microphone block size");

enum Stage {
    IDLE, POWER_RAILS, I2S_POWERING, DMIC_OPEN, OUTPUT_DELAY, OUTPUT_START,
    CAPTURE, OUTPUT_STOP, FAILED, DMIC_CLOSE,
};

static const uint8_t supply_pins[] = {134, 143, 146};
static const uint32_t supply_delay[] = {164, 656, 49152};
static const uint8_t bus_pins[] = {69, 73, 100, 101, 102};
static const uint16_t uart_offsets[] = {0x24, 0x28, 0x2c, 0x30, 0x38};
static const uint16_t i2s_offsets[] = {0x10, 0x40, 0x44, 0x48, 0x4c, 0x54, 0x200, 0x204, 0x208,
                                       0x21c, 0x220, 0x224};

static volatile uint32_t dma[2][DMA_WORDS] __attribute__((section(".staging"), aligned(32)));
static lc3_encoder_mem_16k_t memory __attribute__((section(".staging")));
static int16_t pcm[FRAME_WORDS] __attribute__((section(".staging")));
static lc3_encoder_t encoder;

static struct {
    enum Stage stage;
    unsigned rails, received, expected, current;
    int requeue;
    uint8_t sequence, command, response[32];
    uint32_t deadline, last_block;
    uint32_t device, audio, clock, gpio;
    uint32_t supply_pad[3], bus_pad[5], uart[5], i2s[12];
    bool configured, dmic_open, controls_started;
} mic;

/* start requests, output starts/stops, blocks, short blocks, fault, DMA tick spans,
 * encoder max ticks, peaks, power-stage check, output off timeouts. */
volatile uint32_t physical_live_mic_report[13];
/* Acknowledged closes, close errors, last received length, response command and payload. */
volatile uint32_t physical_live_mic_close_report[5];

enum OpenTraceField {
    OPEN_GPIO_BEFORE, OPEN_GPIO_TX, OPEN_DEVICE_STATUS, OPEN_AUDIO_STATUS,
    OPEN_UART_FLAGS_TX, OPEN_RESULT, OPEN_RX_BYTES, OPEN_RX_MAGIC,
    OPEN_RX_HEADER, OPEN_RX_STATUS, OPEN_GPIO_RESTORED, OPEN_UART_RX_ERROR,
    OPEN_TRACE_FIELDS
};

enum CommandResult {
    COMMAND_PENDING, COMMAND_ACK,
    COMMAND_RX_TIMEOUT = -1, COMMAND_RX_ERROR = -2, COMMAND_HEADER_ERROR = -3,
    COMMAND_BODY_ERROR = -4, COMMAND_TX_FULL = -5,
};

#ifdef PHYSICAL_AUDIO_OPEN_TRACE
volatile uint32_t physical_live_mic_open_trace[2][OPEN_TRACE_FIELDS];
#endif

static volatile uint32_t *open_trace(void)
{
#ifdef PHYSICAL_AUDIO_OPEN_TRACE
    unsigned start = physical_live_mic_report[0];
    return start > 0 && start <= 2 ? physical_live_mic_open_trace[start - 1] : 0;
#else
    return 0;
#endif
}

static bool due(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

static uint32_t crc32(const uint8_t *data, unsigned size)
{
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static uint32_t little_word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool send_command(uint32_t now, uint8_t command, unsigned size, uint8_t value)
{
    uint8_t request[15] = {'B', 'U', 'X', 'X', command, 1, ++mic.sequence, 0, size, 0};
    const uint32_t crc = crc32(request, 10);
    for (unsigned i = 0; i < 4; ++i) request[10+i] = (uint8_t)(crc >> (8*i));
    request[14] = value;
    for (unsigned i = 0; i < 14 + size; ++i) {
        if (UART(0x18) & 0x20u) return false;
        UART(0) = request[i];
    }
    mic.command = command;
    mic.received = mic.expected = 0;
    mic.deadline = now + 16384;
    return true;
}

static int poll_command(uint32_t now)
{
    while (mic.received < sizeof(mic.response) && !(UART(0x18) & 0x10u)) {
        uint32_t word = UART(0);
        if (word & 0xf00u) {
            if (mic.command == 12) {
                volatile uint32_t *trace = open_trace();
                if (trace) trace[OPEN_UART_RX_ERROR] = word;
            }
            return COMMAND_RX_ERROR;
        }
        mic.response[mic.received++] = (uint8_t)word;
        if (mic.received == 14) {
            const uint8_t *p = mic.response;
            if (little_word(p) != 0x58585542u || p[4] != mic.command
                || p[5] != (mic.command == 15 ? 1u : 2u) || p[7] > 1 || p[9]
                || p[8] > 18 || p[8] < (p[7] ? 5u : 1u)
                || crc32(p, 10) != little_word(p + 10)) return COMMAND_HEADER_ERROR;
            mic.expected = 14u + p[8];
        }
        if (mic.expected && mic.received == mic.expected) {
            const uint8_t *p = mic.response;
            bool crc_ok = !p[7] || crc32(p + 14, p[8] - 4) == little_word(p + 14 + p[8] - 4);
            return crc_ok && p[14] == 1 ? COMMAND_ACK : COMMAND_BODY_ERROR;
        }
    }
    return due(now, mic.deadline) ? COMMAND_RX_TIMEOUT : COMMAND_PENDING;
}

static void set_rail(unsigned rail)
{
    unsigned pin = supply_pins[rail];
    mic.supply_pad[rail] = PAD(pin);
    PAD_KEY = 0x73;
    GPIO_SET = 1u << (pin - 128);
    PAD(pin) = 0x183;
    PAD_KEY = 0;
}

static void restore(void)
{
    if (mic.configured) {
        I2S(0x48) = 0;
        I2S(0x200) = 0;
        I2S(0x21c) = 0;
        I2S(0x308) = DMA_COMPLETE;
        for (unsigned i = 0; i < 12; ++i) I2S(i2s_offsets[i]) = mic.i2s[i];
        UART(0x30) = 0;
        for (unsigned i = 0; i < 5; ++i) UART(uart_offsets[i]) = mic.uart[i];
        PAD_KEY = 0x73;
        for (unsigned i = 0; i < 5; ++i) PAD(bus_pins[i]) = mic.bus_pad[i];
        PAD_KEY = 0;
    }
    PAD_KEY = 0x73;
    while (mic.rails) {
        unsigned rail = --mic.rails;
        unsigned pin = supply_pins[rail];
        uint32_t bit = 1u << (pin - 128);
        if (mic.gpio & bit) GPIO_SET = bit;
        else GPIO_CLEAR = bit;
        PAD(pin) = mic.supply_pad[rail];
    }
    PAD_KEY = 0;
    AUDIO_POWER = (AUDIO_POWER & ~I2S_POWER) | (mic.audio & I2S_POWER);
    FORCE_CLOCK = (FORCE_CLOCK & ~1u) | (mic.clock & 1u);
    DEVICE_POWER = (DEVICE_POWER & ~UART_POWER) | (mic.device & UART_POWER);
    mic.configured = mic.dmic_open = mic.controls_started = false;
}

static void configure_buses(void)
{
    for (unsigned i = 0; i < 5; ++i) {
        mic.bus_pad[i] = PAD(bus_pins[i]);
        mic.uart[i] = UART(uart_offsets[i]);
    }
    for (unsigned i = 0; i < 12; ++i) mic.i2s[i] = I2S(i2s_offsets[i]);
    PAD_KEY = 0x73;
    PAD(69) = 0x15;
    PAD(73) = 0x105;
    for (unsigned i = 2; i < 5; ++i) PAD(bus_pins[i]) = (mic.bus_pad[i] & ~0x31fu) | 0x19u;
    PAD_KEY = 0;
    UART(0x30) = UART(0x38) = 0;
    UART(0x24) = 13;
    UART(0x28) = 1;
    UART(0x2c) = 0x70;
    UART(0x30) = 0x319;
    I2S(0x48) = 0x22;
    I2S(0x44) = (31u << 20) | (63u << 4);
    I2S(0x40) = (1u << 31) | (5u << 21) | (1u << 19) | (2u << 16) | (5u << 5) | 2u;
    I2S(0x54) = mic.i2s[5] | 6u;
    I2S(0x48) = 0;
    mic.configured = true;
}

static void clean_bank(unsigned bank)
{
    for (unsigned i = 0; i < DMA_WORDS; ++i) dma[bank][i] = DMA_SENTINEL;
    for (unsigned i = 0; i < DMA_WORDS; i += 8) REG(0xe000ef70u) = (uintptr_t)&dma[bank][i];
    GX8002_DSB();
}

static void queue_bank(unsigned bank)
{
    I2S(0x224) = (uintptr_t)dma[bank];
    I2S(0x220) = DMA_WORDS;
    I2S(0x21c) = 1;
}

static bool start_dma(uint32_t now)
{
    REG(0xe000ed88u) |= 0xfu << 20;
    GX8002_SYNC();
    encoder = lc3_setup_encoder(10000, 16000, 16000, &memory);
    if (!encoder) return false;
    clean_bank(0);
    clean_bank(1);
    I2S(0x10) = 32;
    I2S(0x200) = DMA_AUTOCLEAR;
    I2S(0x20c) = 0;
    I2S(0x308) = DMA_COMPLETE;
    I2S(0x4c) = DMA_COMPLETE;
    queue_bank(0);
    I2S(0x200) = DMA_AUTOCLEAR | 3;
    I2S(0x48) = 0x10;
    mic.current = 0;
    mic.requeue = 1;
    mic.last_block = 0;
    mic.deadline = now + 8192;
    return true;
}

static bool finish_codec(bool enabled)
{
    restore();
    volatile uint32_t *trace = open_trace();
    if (trace) trace[OPEN_GPIO_RESTORED] = GPIO_OUTPUT;
    mic.stage = physical_live_mic_report[5] && enabled ? FAILED : IDLE;
    return false;
}

static bool stop_output(uint32_t now, bool enabled)
{
    if (mic.controls_started) {
        if (send_command(now, 15, 1, 0)) {
            mic.stage = OUTPUT_STOP;
            return false;
        }
        ++physical_live_mic_report[12];
    }
    return finish_codec(enabled);
}

static bool stop_codec(uint32_t now)
{
    /* Keep the codec output available until the DMIC close reply. */
    if (mic.dmic_open) {
        if (send_command(now, 0x0d, 0, 0)) {
            mic.stage = DMIC_CLOSE;
            return false;
        }
        ++physical_live_mic_close_report[1];
        physical_live_mic_close_report[2] = UINT32_MAX;
    }
    return stop_output(now, true);
}

static bool fail(uint32_t now, enum Stage stage)
{
    physical_live_mic_report[5] = stage;
    return stop_codec(now);
}

static bool capture(uint32_t now, uint8_t encoded[MIC_LC3_BYTES]
#ifdef PHYSICAL_WAKE_WORD
                     , bool detecting, bool *detected
#endif
                     )
{
    uint32_t pending = I2S(0x304);
    if ((I2S(0x20c) & RX_DMA_ERROR) || due(now, mic.deadline)) return fail(now, CAPTURE);
    if (mic.requeue >= 0 && !(I2S(0x21c) & 1u)) {
        queue_bank((unsigned)mic.requeue);
        mic.requeue = -1;
    }
    if (!(pending & DMA_COMPLETE)) return false;
    const uint32_t encode_start = TIMER_COUNTER;
    I2S(0x308) = DMA_COMPLETE;
    I2S(0x20c) &= ~2u;
    if (mic.requeue >= 0) return fail(now, CAPTURE);
    unsigned bank = mic.current;
    for (unsigned i = 0; i < DMA_WORDS; i += 8) REG(0xe000ef5cu) = (uintptr_t)&dma[bank][i];
    GX8002_DSB();
    for (unsigned frame = 0; frame < DMA_WORDS / FRAME_WORDS; ++frame) {
        for (unsigned sample = 0; sample < FRAME_WORDS; ++sample) {
            uint32_t word = dma[bank][frame * FRAME_WORDS + sample];
            if (word == DMA_SENTINEL) {
                ++physical_live_mic_report[4];
                return fail(now, CAPTURE);
            }
            int32_t high = (int16_t)(word >> 16), low = (int16_t)word;
            pcm[sample] = (int16_t)((high + low) / 2);
            uint32_t peak = pcm[sample] < 0 ? -pcm[sample] : pcm[sample];
            if (peak > physical_live_mic_report[10]) physical_live_mic_report[10] = peak;
        }
#ifdef PHYSICAL_WAKE_WORD
        if (detecting && !*detected) *detected = wake_word_feed(pcm, FRAME_WORDS);
#endif
        if (encoded && lc3_encode(encoder, LC3_PCM_FORMAT_S16, pcm, 1, FRAME_BYTES,
                                 encoded + frame * FRAME_BYTES))
            return fail(now, CAPTURE);
    }
    clean_bank(bank);
    if (I2S(0x21c) & 1u) mic.requeue = (int)bank;
    else queue_bank(bank);
    mic.current ^= 1;
    mic.deadline = now + 8192;
    uint32_t elapsed = TIMER_COUNTER - encode_start;
    if (elapsed > physical_live_mic_report[9]) physical_live_mic_report[9] = elapsed;
    if (mic.last_block) {
        uint32_t span = now - mic.last_block;
        if (!physical_live_mic_report[6] || span < physical_live_mic_report[6]) physical_live_mic_report[6] = span;
        if (span > physical_live_mic_report[7]) physical_live_mic_report[7] = span;
        physical_live_mic_report[8] += span;
    }
    mic.last_block = now;
    ++physical_live_mic_report[3];
    return true;
}

bool gx8002_poll(bool enabled, uint8_t encoded[MIC_LC3_BYTES]
#ifdef PHYSICAL_WAKE_WORD
                     , bool detecting, bool *detected
#endif
                     )
{
    uint32_t now = TIMER_COUNTER;
    if (mic.stage == OUTPUT_STOP) {
        int result = poll_command(now);
        if (result == 0) return false;
        ++physical_live_mic_report[result > 0 ? 2 : 12];
        return finish_codec(enabled);
    }
    if (mic.stage == DMIC_CLOSE) {
        int result = poll_command(now);
        if (result == 0) return false;
        ++physical_live_mic_close_report[result < 0];
        physical_live_mic_close_report[2] = mic.received;
        physical_live_mic_close_report[3] = mic.received >= 8 ? little_word(mic.response + 4) : 0;
        physical_live_mic_close_report[4] = mic.received >= 16 ? little_word(mic.response + 12) >> 16 : 0;
        return stop_output(now, enabled);
    }
    if (mic.stage == FAILED) {
        if (!enabled) mic.stage = IDLE;
        return false;
    }
    /* Drain the in-flight UART response before issuing an output stop or DMIC close. */
    if (!enabled && mic.stage != DMIC_OPEN && mic.stage != OUTPUT_START)
        return mic.stage == IDLE ? false : stop_codec(now);

    switch (mic.stage) {
    case IDLE: {
        ++physical_live_mic_report[0];
        physical_live_mic_report[5] = 0;
        physical_live_mic_report[11] = TIMER_CONFIG;
        if (TIMER_CONFIG != 0x103u) {
            physical_live_mic_report[5] = POWER_RAILS;
            mic.stage = FAILED;
            return false;
        }
        mic.device = DEVICE_POWER;
        mic.audio = AUDIO_POWER;
        mic.clock = FORCE_CLOCK;
        mic.gpio = GPIO_OUTPUT;
        volatile uint32_t *trace = open_trace();
        if (trace) trace[OPEN_GPIO_BEFORE] = mic.gpio;
        DEVICE_POWER |= UART_POWER;
        set_rail(0);
        mic.rails = 1;
        mic.deadline = now + supply_delay[0];
        mic.stage = POWER_RAILS;
        break;
    }
    case POWER_RAILS:
        if (!due(now, mic.deadline)) break;
        if (mic.rails < 3) {
            set_rail(mic.rails);
            mic.deadline = now + supply_delay[mic.rails++];
            break;
        }
        FORCE_CLOCK |= 1;
        AUDIO_POWER |= I2S_POWER;
        mic.deadline = now + 164;
        mic.stage = I2S_POWERING;
        break;
    case I2S_POWERING: {
        if (!due(now, mic.deadline)) break;
        if (!(AUDIO_STATUS & I2S_POWER) || (DEVICE_STATUS & 0x1e00u) != 0x1e00u)
            return fail(now, I2S_POWERING);
        configure_buses();
        volatile uint32_t *trace = open_trace();
        if (trace) {
            trace[OPEN_GPIO_TX] = GPIO_OUTPUT;
            trace[OPEN_DEVICE_STATUS] = DEVICE_STATUS;
            trace[OPEN_AUDIO_STATUS] = AUDIO_STATUS;
            trace[OPEN_UART_FLAGS_TX] = UART(0x18);
        }
        if (!send_command(now, 12, 0, 0)) {
            if (trace) trace[OPEN_RESULT] = COMMAND_TX_FULL;
            return fail(now, DMIC_OPEN);
        }
        mic.stage = DMIC_OPEN;
        break;
    }
    case DMIC_OPEN: {
        int result = poll_command(now);
        if (result == COMMAND_PENDING) break;
        volatile uint32_t *trace = open_trace();
        if (trace) {
            trace[OPEN_RESULT] = result;
            trace[OPEN_RX_BYTES] = mic.received;
            trace[OPEN_RX_MAGIC] = mic.received >= 4 ? little_word(mic.response) : 0;
            trace[OPEN_RX_HEADER] = mic.received >= 8 ? little_word(mic.response + 4) : 0;
            trace[OPEN_RX_STATUS] = mic.received >= 16 ? little_word(mic.response + 12) >> 16 : 0;
        }
        if (result < 0) return fail(now, DMIC_OPEN);
        if (result > 0) {
            mic.dmic_open = true;
            if (!enabled) return stop_codec(now);
            mic.deadline = now + 1639;
            mic.stage = OUTPUT_DELAY;
        }
        break;
    }
    case OUTPUT_DELAY:
        if (!due(now, mic.deadline)) break;
        if (!send_command(now, 15, 1, 1)) return fail(now, OUTPUT_START);
        mic.controls_started = true;
        mic.stage = OUTPUT_START;
        break;
    case OUTPUT_START: {
        int result = poll_command(now);
        if (result < 0) return fail(now, OUTPUT_START);
        if (result > 0) {
            ++physical_live_mic_report[1];
            if (!enabled) return stop_codec(now);
            if (!start_dma(now)) return fail(now, CAPTURE);
            mic.stage = CAPTURE;
        }
        break;
    }
    case CAPTURE:
        return capture(now, encoded
#ifdef PHYSICAL_WAKE_WORD
                       , detecting, detected
#endif
                       );
    default:
        break;
    }
    return false;
}
