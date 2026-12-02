/* Read the GX8002 version through the G2 UART3 route. */
#include <stdbool.h>
#include <stdint.h>

#define REG(address) (*(volatile uint32_t *)(address))
#define PAD(pin) REG(0x40010000u + 4u * (pin))
#define PAD_KEY REG(0x40010400u)
#define TIMER_CONFIG REG(0x40008800u)
#define TIMER_COUNTER REG(0x40008804u)
#define DEVICE_POWER REG(0x40021004u)
#define DEVICE_STATUS REG(0x40021008u)
#define GPIO_OUTPUT REG(0x40010434u)
#define GPIO_SET REG(0x4001044cu)
#define GPIO_CLEAR REG(0x40010464u)
#define UART(offset) REG(0x4003c000u + (offset))

enum {
    UART_POWER = 1u << 12, UART_GROUP = 0x1e00, UART_TX_FULL = 0x20,
    UART_RX_EMPTY = 0x10, UART_DATA_ERRORS = 0xf00,
    UART_RX_PIN = 69, UART_TX_PIN = 73, WINDOW = 16384,
    STARTED = 0x47584331, COMPLETE = 0x47584332,
};
static const uint8_t supplies[] = {134, 143, 146};
static const uint32_t startup_ticks[] = {164, 656, 49152};

volatile struct {
    uint32_t marker, timer_config, received, error, device_status, uart_status;
    uint8_t reply[32];
#ifdef FACECLAW_CODEC_I2S
    uint32_t opened, started, stopped, closed, i2s_status, windows;
    int32_t tone_windows[32][2][7];
    uint8_t command_replies[4][24];
    uint32_t stopped_samples, ws_rising_edges;
    int32_t tone_coefficients[2];
    int32_t low_half_minimum, low_half_maximum;
#endif
} codec_report;
#ifdef FACECLAW_CODEC_I2S
_Static_assert(sizeof(codec_report) == 1992, "Unexpected codec I2S report size");
#else
_Static_assert(sizeof(codec_report) == 56, "Unexpected codec report size");
#endif

static bool wait_ticks(uint32_t ticks)
{
    uint32_t start = TIMER_COUNTER, previous = start;
    unsigned stalled = 50000;
    for (;;) {
        uint32_t now = TIMER_COUNTER;
        if (now - start >= ticks) return true;
        if (now != previous) stalled = 50000;
        else if (!--stalled) return false;
        previous = now;
    }
}

static uint32_t wire_crc(const uint8_t *bytes, unsigned size)
{
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static uint32_t load_word(const uint8_t *data)
{
    return data[0] | (uint32_t)data[1] << 8 | (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
}

static unsigned exchange(uint8_t command, uint8_t sequence, unsigned body_size, uint8_t value,
                         uint8_t response[32])
{
    uint8_t request[15] = {'B', 'U', 'X', 'X', command, 1, sequence, 0, body_size, 0};
    const uint32_t crc = wire_crc(request, 10);
    for (unsigned i = 0; i < 4; ++i) request[10 + i] = (uint8_t)(crc >> (8 * i));
    request[14] = value;
    for (unsigned i = 0; i < 14 + body_size; ++i) {
        unsigned remaining = 50000;
        while ((UART(0x18) & UART_TX_FULL) && --remaining) {}
        if (!remaining) return 0;
        UART(0) = request[i];
    }
    unsigned received = 0, expected = 0;
    uint32_t start = TIMER_COUNTER, previous = start;
    unsigned stalled = 50000;
    while (received < 32) {
        uint32_t now = TIMER_COUNTER;
        if (now - start >= WINDOW) break;
        if (now != previous) stalled = 50000;
        else if (!--stalled) break;
        previous = now;
        if (UART(0x18) & UART_RX_EMPTY) continue;
        uint32_t data = UART(0);
        if (data & UART_DATA_ERRORS) {
            codec_report.uart_status = data & UART_DATA_ERRORS;
            break;
        }
        response[received++] = (uint8_t)data;
        if (received == 14 && response[9] == 0 && response[8] <= 18) expected = 14 + response[8];
        if (received == expected) break;
    }
    return received;
}

static bool reply_valid(const uint8_t *reply, unsigned received, uint8_t command, unsigned min_body)
{
    if (received < 14 || load_word(reply) != 0x58585542u || reply[4] != command
        || reply[5] != (command == 15 ? 1 : 2) || reply[7] > 1 || reply[9] || received != 14u + reply[8]
        || wire_crc(reply, 10) != load_word(reply + 10)) return false;
    unsigned body = reply[8];
    if (reply[7]) {
        if (body < 4) return false;
        body -= 4;
        if (wire_crc(reply + 14, body) != load_word(reply + 14 + body)) return false;
    }
    return body >= min_body;
}

#ifdef FACECLAW_CODEC_I2S
#define I2S(offset) REG(0x40208000u + (offset))
#define AUDIO_POWER REG(0x4002100cu)
#define AUDIO_STATUS REG(0x40021010u)
#define FORCE_CLOCK REG(0x40004044u)

static bool command_accepted(uint8_t command, uint8_t sequence, unsigned size, uint8_t value)
{
    uint8_t response[32];
    unsigned received = exchange(command, sequence, size, value, response);
    for (unsigned i = 0; i < received && i < 24; ++i)
        codec_report.command_replies[sequence - 2][i] = response[i];
    return reply_valid(response, received, command, 1) && response[14] == 1;
}

static void collect_i2s(void)
{
#ifdef FACECLAW_CODEC_I2S_SHORT_SLOT
    static const int32_t coefficients[] = {30238, 25225};
#else
    /* The 32-bit slot probe delivered approximately 7,945 Hz per lane. */
    static const int32_t coefficients[] = {23044, 6087};
#endif
    for (unsigned i = 0; i < 2; ++i) codec_report.tone_coefficients[i] = coefficients[i];
    uint32_t previous_ws = REG(0x40010410u) & (1u << 6); /* GPIO102. */
    uint32_t start = TIMER_COUNTER;
    for (unsigned index = 0; index < 32; ++index) {
        int32_t window[2][7] = {{0}};
        uint32_t previous = start;
        unsigned stalled = 50000;
        for (;;) {
            uint32_t now = TIMER_COUNTER;
            if (now - start >= 8192) break;
            if (now != previous) stalled = 50000;
            else if (!--stalled) return;
            previous = now;
            uint32_t ws = REG(0x40010410u) & (1u << 6);
            if (ws && !previous_ws) ++codec_report.ws_rising_edges;
            previous_ws = ws;
            if (!(I2S(0x08) & 0x0fffffffu)) continue;
            uint32_t word = I2S(0);
            int32_t sample = (int16_t)(word >> 16);
            int32_t low_half = (int16_t)word;
            if (low_half < codec_report.low_half_minimum) codec_report.low_half_minimum = low_half;
            if (low_half > codec_report.low_half_maximum) codec_report.low_half_maximum = low_half;
            unsigned channel = I2S(4) & 1u;
            int32_t *state = window[channel];
            ++state[0];
            if (sample < state[1]) state[1] = sample;
            if (sample > state[2]) state[2] = sample;
            for (unsigned tone = 0; tone < 2; ++tone) {
                int32_t *history = state + 3 + 2 * tone;
                int32_t next = sample + (int32_t)(((int64_t)coefficients[tone] * history[0]) >> 14)
                    - history[1];
                history[1] = history[0];
                history[0] = next;
            }
        }
        for (unsigned channel = 0; channel < 2; ++channel)
            for (unsigned field = 0; field < 7; ++field)
                codec_report.tone_windows[index][channel][field] = window[channel][field];
        ++codec_report.windows;
        start += 8192;
    }
}

static void capture_i2s(void)
{
    const uint32_t previous_power = AUDIO_POWER, previous_clock = FORCE_CLOCK;
    FORCE_CLOCK = previous_clock | 1;
    AUDIO_POWER = previous_power | 0x40;
    if (!wait_ticks(164) || !(AUDIO_STATUS & 0x40)) {
        codec_report.error = 5;
        AUDIO_POWER = previous_power;
        FORCE_CLOCK = previous_clock;
        return;
    }

    const unsigned pins[] = {100, 101, 102};
    uint32_t previous_pads[3];
    PAD_KEY = 0x73;
    for (unsigned i = 0; i < 3; ++i) {
        previous_pads[i] = PAD(pins[i]);
        PAD(pins[i]) = (previous_pads[i] & ~0x31fu) | 0x19u; /* I2S0 input. */
    }
    PAD_KEY = 0;
    const uint32_t old_io = I2S(0x44), old_data = I2S(0x40), old_ctl = I2S(0x48);
    const uint32_t old_amq = I2S(0x54);
    I2S(0x48) = 0x22; /* RX and TX reset. */
    (void)wait_ticks(8);
#ifdef FACECLAW_CODEC_I2S_SHORT_SLOT
    const unsigned slot_bits = 16, slot_code = 2;
#else
    const unsigned slot_bits = 32, slot_code = 5;
#endif
    /* Slave, rising RX, two slots per frame and one bit of data delay. */
    I2S(0x44) = ((slot_bits - 1) << 20) | ((2 * slot_bits - 1) << 4);
    I2S(0x40) = (1u << 31) | (slot_code << 21) | (1u << 19) | (2u << 16) | (slot_code << 5) | 2u;
    I2S(0x54) = old_amq | 6u; /* Bypass ASRC and apply 16-bit fix. */
    I2S(0x48) = 0;

    codec_report.opened = command_accepted(12, 2, 0, 0);
    (void)wait_ticks(1639);
    codec_report.started = codec_report.opened && command_accepted(15, 3, 1, 1);
    if (codec_report.started) {
        I2S(0x48) = 0x10;
        collect_i2s();
        codec_report.i2s_status = I2S(0x4c);
    }
    I2S(0x48) = 0;
    codec_report.stopped = command_accepted(15, 4, 1, 0);
    if (codec_report.stopped) {
        I2S(0x48) = 0x22;
        (void)wait_ticks(8);
        I2S(0x48) = 0x10;
        (void)wait_ticks(8192);
        codec_report.stopped_samples = I2S(0x08) & 0x0fffffffu;
        I2S(0x48) = 0;
    }
    codec_report.closed = command_accepted(13, 5, 0, 0);
    I2S(0x40) = old_data;
    I2S(0x44) = old_io;
    I2S(0x54) = old_amq;
    I2S(0x48) = old_ctl;
    PAD_KEY = 0x73;
    for (unsigned i = 0; i < 3; ++i) PAD(pins[i]) = previous_pads[i];
    PAD_KEY = 0;
    AUDIO_POWER = previous_power;
    FORCE_CLOCK = previous_clock;
}
#endif

void rev45_ram_test(void)
{
    __asm volatile("cpsid i" ::: "memory");
    codec_report.marker = STARTED;
    codec_report.timer_config = TIMER_CONFIG;
    codec_report.error = 1;
    TIMER_CONFIG = 3;

    const uint32_t original_power = DEVICE_POWER;
    DEVICE_POWER = original_power | UART_POWER;
    unsigned remaining = 50000;
    while ((DEVICE_STATUS & UART_GROUP) != UART_GROUP && --remaining) {}
    codec_report.device_status = DEVICE_STATUS;
    if (!remaining) {
        DEVICE_POWER = original_power;
        TIMER_CONFIG = codec_report.timer_config;
        return;
    }

    const uint32_t uart_offsets[] = {0x24, 0x28, 0x2c, 0x30, 0x38};
    uint32_t original_uart[5];
    for (unsigned i = 0; i < 5; ++i) original_uart[i] = UART(uart_offsets[i]);
    const uint32_t original_rx = PAD(UART_RX_PIN), original_tx = PAD(UART_TX_PIN);
    const uint32_t original_gpio = GPIO_OUTPUT;
    uint32_t original_pads[sizeof(supplies)];
    unsigned enabled = 0;
    codec_report.error = 2;
    for (unsigned i = 0; i < sizeof(supplies); ++i) {
        const unsigned pin = supplies[i];
        original_pads[i] = PAD(pin);
        PAD_KEY = 0x73;
        GPIO_SET = 1u << (pin - 128);
        PAD(pin) = 0x183u;
        PAD_KEY = 0;
        ++enabled;
        if (!wait_ticks(startup_ticks[i])) break;
        if (enabled == sizeof(supplies)) {
            UART(0x30) = 0;
            UART(0x38) = 0;
            UART(0x24) = 13;
            UART(0x28) = 1;
            UART(0x2c) = 0x70; /* FIFO, 8N1. */
            UART(0x30) = 0x319; /* 24 MHz clock, TX, RX, UART. */
            PAD_KEY = 0x73;
            PAD(UART_RX_PIN) = 0x15;
            PAD(UART_TX_PIN) = 0x105;
            PAD_KEY = 0;
            codec_report.error = 3;
            uint8_t reply[32];
            const unsigned received = exchange(2, 1, 0, 0, reply);
            codec_report.received = received;
            for (unsigned i = 0; i < received; ++i) codec_report.reply[i] = reply[i];
            codec_report.error = reply_valid(reply, received, 2, 4) ? 0 : 4;
#ifdef FACECLAW_CODEC_I2S
            if (!codec_report.error) capture_i2s();
#endif
        }
    }

    UART(0x30) = 0;
    for (unsigned i = 0; i < 5; ++i) UART(uart_offsets[i]) = original_uart[i];
    PAD_KEY = 0x73;
    PAD(UART_RX_PIN) = original_rx;
    PAD(UART_TX_PIN) = original_tx;
    while (enabled) {
        const unsigned pin = supplies[--enabled];
        const uint32_t bit = 1u << (pin - 128);
        PAD(pin) = original_pads[enabled];
        if (!(original_gpio & bit)) GPIO_CLEAR = bit;
    }
    PAD_KEY = 0;
    DEVICE_POWER = original_power;
    TIMER_CONFIG = codec_report.timer_config;
    __asm volatile("dsb" ::: "memory");
    codec_report.marker = COMPLETE;
}
