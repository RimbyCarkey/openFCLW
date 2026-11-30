#ifndef FACECLAW_AMBIENT_BUS_H
#define FACECLAW_AMBIENT_BUS_H

#include <stdbool.h>
#include <stdint.h>

#define ALS_REG(address) (*(volatile uint32_t *)(address))
#define ALS_PAD(pin) ALS_REG(0x40010000u + 4u * (pin))
#define ALS_PAD_KEY ALS_REG(0x40010400u)
#define ALS_BUS_LEVEL ALS_REG(0x40010404u)
#define ALS_BUS_RELEASE ALS_REG(0x4001043cu)
#define ALS_BUS_PULL_LOW ALS_REG(0x40010458u)
#define ALS_SCL (1u << 25)
#define ALS_SDA (1u << 26)
#define ALS_SENSOR_RAIL (1u << 6)
#define ALS_ADDRESS 0x45u

static void als_bit_delay(void)
{
    for (unsigned i = 500; i; --i) __asm volatile("nop");
}

static bool als_clock_high(void)
{
    ALS_BUS_RELEASE = ALS_SCL;
    for (unsigned i = 0; i < 5000; ++i) {
        if (ALS_BUS_LEVEL & ALS_SCL) {
            als_bit_delay();
            return true;
        }
    }
    return false;
}

static bool als_start(void)
{
    ALS_BUS_RELEASE = ALS_SDA;
    if (!als_clock_high() || !(ALS_BUS_LEVEL & ALS_SDA)) return false;
    ALS_BUS_PULL_LOW = ALS_SDA;
    als_bit_delay();
    ALS_BUS_PULL_LOW = ALS_SCL;
    return true;
}

static void als_stop(void)
{
    ALS_BUS_PULL_LOW = ALS_SCL | ALS_SDA;
    als_bit_delay();
    (void)als_clock_high();
    ALS_BUS_RELEASE = ALS_SDA;
    als_bit_delay();
}

static bool als_write_byte(uint8_t value)
{
    for (unsigned mask = 128; mask; mask >>= 1) {
        if (value & mask) ALS_BUS_RELEASE = ALS_SDA;
        else ALS_BUS_PULL_LOW = ALS_SDA;
        als_bit_delay();
        if (!als_clock_high()) return false;
        ALS_BUS_PULL_LOW = ALS_SCL;
    }
    ALS_BUS_RELEASE = ALS_SDA;
    als_bit_delay();
    if (!als_clock_high()) return false;
    bool ack = !(ALS_BUS_LEVEL & ALS_SDA);
    ALS_BUS_PULL_LOW = ALS_SCL;
    return ack;
}

static bool als_read_byte(bool acknowledge, uint8_t *byte)
{
    ALS_BUS_RELEASE = ALS_SDA;
    uint8_t result = 0;
    for (unsigned bit = 0; bit < 8; ++bit) {
        als_bit_delay();
        if (!als_clock_high()) return false;
        result = (uint8_t)((result << 1) | !!(ALS_BUS_LEVEL & ALS_SDA));
        ALS_BUS_PULL_LOW = ALS_SCL;
    }
    if (acknowledge) ALS_BUS_PULL_LOW = ALS_SDA;
    als_bit_delay();
    bool ok = als_clock_high();
    ALS_BUS_PULL_LOW = ALS_SCL;
    ALS_BUS_RELEASE = ALS_SDA;
    *byte = result;
    return ok;
}

static bool als_read_register(uint8_t reg, uint16_t *value)
{
    uint8_t high = 0, low = 0;
    bool ok = als_start() && als_write_byte(ALS_ADDRESS << 1) && als_write_byte(reg)
        && als_start() && als_write_byte((ALS_ADDRESS << 1) | 1u)
        && als_read_byte(true, &high) && als_read_byte(false, &low);
    als_stop();
    if (ok) *value = ((uint16_t)high << 8) | low;
    return ok;
}

static bool als_write_config(uint16_t config)
{
    bool ok = als_start() && als_write_byte(ALS_ADDRESS << 1) && als_write_byte(1)
        && als_write_byte(config >> 8) && als_write_byte(config);
    als_stop();
    return ok;
}

static void ambient_bus_start(void)
{
    ALS_BUS_RELEASE = ALS_SCL | ALS_SDA;
    ALS_PAD_KEY = 0x73;
    ALS_PAD(25) = ALS_PAD(26) = 0x4213u; /* GPIO input and open drain. */
    ALS_PAD(134) = 0x183u;
    ALS_PAD_KEY = 0;
    ALS_REG(0x4001044cu) = ALS_SENSOR_RAIL;
}

#undef ALS_REG
#undef ALS_PAD
#undef ALS_PAD_KEY
#undef ALS_BUS_LEVEL
#undef ALS_BUS_RELEASE
#undef ALS_BUS_PULL_LOW
#undef ALS_SCL
#undef ALS_SDA
#undef ALS_SENSOR_RAIL
#undef ALS_ADDRESS

#endif
