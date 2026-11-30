/* Standalone RAM probe for the docked temple's TI ambient light sensor. */
#include <stdbool.h>
#include <stdint.h>

#define REG(address) (*(volatile uint32_t *)(address))
#define PAD(pin) REG(0x40010000u + 4u * (pin))
#define PAD_KEY REG(0x40010400u)
#define BUS_LEVEL REG(0x40010404u)
#define BUS_RELEASE REG(0x4001043cu)
#define BUS_PULL_LOW REG(0x40010458u)
#define SCL (1u << 25)
#define SDA (1u << 26)
#define SENSOR_RAIL (1u << 6)
#define ADDRESS 0x45u

#ifndef FACECLAW_AMBIENT_TAG
#define FACECLAW_AMBIENT_TAG 0x5333u
#endif
_Static_assert(FACECLAW_AMBIENT_TAG > 0 && FACECLAW_AMBIENT_TAG <= 0xffffu,
               "Ambient probe tag must fit in 16 bits");

enum { SAMPLE_COUNT = 8, MAX_WAIT = 400000 };

volatile struct {
    uint32_t marker, identity, samples, failed_stage, original_config, active_config, restored_config;
    uint16_t results[SAMPLE_COUNT];
} ambient_report;
_Static_assert(sizeof(ambient_report) == 44, "Unexpected ALS readback layout");

static void bit_delay(void)
{
    for (unsigned i = 500; i; --i) __asm volatile("nop");
}

static bool delay_ms(unsigned milliseconds)
{
    REG(0xe000e010) = 0;
    REG(0xe000e014) = 249999u;
    REG(0xe000e018) = 0;
    REG(0xe000e010) = 5;
    bool complete = true;
    while (milliseconds--) {
        unsigned wait = MAX_WAIT;
        while (!(REG(0xe000e010) & (1u << 16)) && --wait) {}
        if (!wait) {
            complete = false;
            break;
        }
    }
    REG(0xe000e010) = 0;
    return complete;
}

static bool clock_high(void)
{
    BUS_RELEASE = SCL;
    for (unsigned i = 0; i < 5000; ++i) {
        if (BUS_LEVEL & SCL) {
            bit_delay();
            return true;
        }
    }
    return false;
}

static bool start(void)
{
    BUS_RELEASE = SDA;
    if (!clock_high() || !(BUS_LEVEL & SDA)) return false;
    BUS_PULL_LOW = SDA;
    bit_delay();
    BUS_PULL_LOW = SCL;
    return true;
}

static void stop(void)
{
    BUS_PULL_LOW = SCL | SDA;
    bit_delay();
    (void)clock_high();
    BUS_RELEASE = SDA;
    bit_delay();
}

static bool write_byte(uint8_t value)
{
    for (unsigned mask = 128; mask; mask >>= 1) {
        if (value & mask) BUS_RELEASE = SDA;
        else BUS_PULL_LOW = SDA;
        bit_delay();
        if (!clock_high()) return false;
        BUS_PULL_LOW = SCL;
    }
    BUS_RELEASE = SDA;
    bit_delay();
    if (!clock_high()) return false;
    bool ack = !(BUS_LEVEL & SDA);
    BUS_PULL_LOW = SCL;
    return ack;
}

static bool read_byte(bool acknowledge, uint8_t *byte)
{
    BUS_RELEASE = SDA;
    uint8_t result = 0;
    for (unsigned bit = 0; bit < 8; ++bit) {
        bit_delay();
        if (!clock_high()) return false;
        result = (uint8_t)((result << 1) | !!(BUS_LEVEL & SDA));
        BUS_PULL_LOW = SCL;
    }
    if (acknowledge) BUS_PULL_LOW = SDA;
    bit_delay();
    bool ok = clock_high();
    BUS_PULL_LOW = SCL;
    BUS_RELEASE = SDA;
    *byte = result;
    return ok;
}

static bool read_register(uint8_t reg, uint16_t *value)
{
    uint8_t high = 0, low = 0;
    bool ok = start() && write_byte(ADDRESS << 1) && write_byte(reg)
        && start() && write_byte((ADDRESS << 1) | 1u)
        && read_byte(true, &high) && read_byte(false, &low);
    stop();
    if (ok) *value = ((uint16_t)high << 8) | low;
    return ok;
}

static bool write_config(uint16_t config)
{
    bool ok = start() && write_byte(ADDRESS << 1) && write_byte(1)
        && write_byte(config >> 8) && write_byte(config);
    stop();
    return ok;
}

void rev45_ram_test(void)
{
    __asm volatile("cpsid i" ::: "memory");
    ambient_report.marker = 0x414c5331u;
    ambient_report.failed_stage = 1;
    if ((REG(0x2007763c) & 0xffffu) != 0x0501u) return;

    BUS_RELEASE = SCL | SDA;
    PAD_KEY = 0x73;
    PAD(25) = PAD(26) = 0x4213u; /* GPIO input and open drain. */
    PAD(134) = 0x183u;
    PAD_KEY = 0;
    REG(0x4001044cu) = SENSOR_RAIL;
    ambient_report.failed_stage = 2;
    if (!delay_ms(8)) return;

    uint16_t maker = 0, device = 0, config = 0;
    ambient_report.failed_stage = 3;
    if (!read_register(0x7e, &maker)) return;
    ambient_report.identity = (uint32_t)maker << 16;
    if (!read_register(0x7f, &device)) return;
    ambient_report.identity |= device;
    if (maker != 0x5449 || device != 0x3001 || !read_register(1, &config)) return;
    ambient_report.original_config = config;

    /* Preserve writable fields, select automatic range and continuous 100 ms
     * conversions. Skip read-only status bits in the configuration write. */
    const unsigned writable = 0xfe1fu;
    ambient_report.failed_stage = 4;
    const uint16_t desired = (config & 0x001fu) | 0xc600u;
    uint16_t active = 0, restored = 0;
    bool configured = write_config(desired) && read_register(1, &active);
    ambient_report.active_config = active;
    if (configured && (active & writable) == desired) {
        ambient_report.failed_stage = 5;
        for (unsigned i = 0; i < SAMPLE_COUNT; ++i) {
            uint16_t value, status = 0;
            for (unsigned retry = 0; retry < 12; ++retry) {
                status = 0;
                if (!delay_ms(25) || !read_register(1, &status) || (status & 0x80u)) break;
            }
            if (!(status & 0x80u) || !read_register(0, &value)) break;
            ambient_report.results[i] = value;
            ++ambient_report.samples;
        }
    }

    if (!write_config(config & writable) || !read_register(1, &restored)
        || (restored & writable) != (config & writable)) {
        ambient_report.failed_stage = 6;
        return;
    }
    ambient_report.restored_config = restored;
    if (ambient_report.samples != SAMPLE_COUNT) return;
    ambient_report.failed_stage = 0;
    __asm volatile("dsb" ::: "memory");
    ambient_report.marker = 0x414c0000u | FACECLAW_AMBIENT_TAG;
}
