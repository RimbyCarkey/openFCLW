/* G2 MX25U25643G read-only NOR identification and display calibration probe. */
#include <stdbool.h>
#include <stdint.h>

#ifdef OPENFCLW_NOR_CALIBRATION
#include "calibration.h"
#endif

#define REG(address) (*(volatile uint32_t *)(address))
#define PAD(pin) REG(0x40010000u + 4u * (pin))
#define PADKEY REG(0x40010400u)
#define GPIO_IN(bank) REG(0x40010404u + 4u * (bank))
#define GPIO_OUT(bank) REG(0x40010420u + 4u * (bank))
#define GPIO_SET(bank) REG(0x4001043cu + 4u * (bank))
#define GPIO_CLEAR(bank) REG(0x40010458u + 4u * (bank))

#ifdef OPENFCLW_NOR_IMU
#include "docked-imu.inc"
#endif

enum {
    CHIP_SELECT = 49, DATA_OUT = 95, DATA_IN = 96, WRITE_PROTECT = 97,
    HOLD = 98, CLOCK = 103,
    GPIO_INPUT = 0x13, GPIO_PUSH_PULL = 0x103, PULL_UP_50K = 0xc000,
};

volatile const uint32_t nor_challenge __attribute__((section(".rodata.nor_challenge"), used)) = 0;

volatile struct {
    uint32_t marker;
    uint32_t identity[2];
    uint32_t challenge;
#ifdef OPENFCLW_NOR_CALIBRATION
    struct calibration factory;
    struct calibration settings;
    struct calibration als_scale;
    struct calibration imu_calibration;
#endif
} nor_report;

static void drive(unsigned pin, bool high)
{
    uint32_t mask = 1u << (pin % 32u);
    if (high) GPIO_SET(pin / 32u) = mask;
    else GPIO_CLEAR(pin / 32u) = mask;
}

static void pause(void)
{
    for (unsigned i = 512; i; --i) __asm volatile("nop");
}

static uint8_t exchange(uint8_t value)
{
    uint8_t received = 0;
    for (unsigned bit = 0x80; bit; bit >>= 1) {
        drive(DATA_OUT, value & bit);
        pause();
        drive(CLOCK, true);
        pause();
        bool high = GPIO_IN(DATA_IN / 32u) & (1u << (DATA_IN % 32u));
        received = (uint8_t)((received << 1) | high);
        drive(CLOCK, false);
    }
    return received;
}

static uint32_t read_identity(void)
{
    drive(CHIP_SELECT, false);
    pause();
    (void)exchange(0x9fu);
    uint32_t id = 0;
    for (unsigned i = 0; i < 3; ++i) id = (id << 8) | exchange(0);
    pause();
    drive(CHIP_SELECT, true);
    pause();
    return id;
}

#ifdef OPENFCLW_NOR_CALIBRATION
static void read_nor(uint32_t address, uint8_t *bytes, unsigned count)
{
    drive(CHIP_SELECT, false);
    pause();
    /* Dedicated READ4B leaves the global address mode untouched. */
    (void)exchange(0x13u);
    for (int shift = 24; shift >= 0; shift -= 8)
        (void)exchange((uint8_t)(address >> shift));
    while (count--) *bytes++ = exchange(0);
    pause();
    drive(CHIP_SELECT, true);
    pause();
}
#endif

void rev45_ram_test(void)
{
    static const unsigned pins[] = {CHIP_SELECT, CLOCK, DATA_OUT, DATA_IN, WRITE_PROTECT, HOLD};
    uint32_t pads[sizeof(pins) / sizeof(*pins)];
    uint32_t output[3];
    for (unsigned i = 0; i < 3; ++i) output[i] = GPIO_OUT(i + 1);
    for (unsigned i = 0; i < sizeof(pins) / sizeof(*pins); ++i) pads[i] = PAD(pins[i]);

    PADKEY = 0x73;
    drive(CHIP_SELECT, true);
    PAD(CHIP_SELECT) = GPIO_PUSH_PULL;
    drive(CLOCK, false);
    drive(DATA_OUT, false);
    PAD(CLOCK) = PAD(DATA_OUT) = GPIO_PUSH_PULL;
    PAD(DATA_IN) = GPIO_INPUT;
    PAD(WRITE_PROTECT) = PAD(HOLD) = GPIO_INPUT | PULL_UP_50K;

    pause();
    nor_report.identity[0] = read_identity();
    nor_report.identity[1] = read_identity();
#ifdef OPENFCLW_NOR_CALIBRATION
    if (nor_report.identity[0] == 0xc22539u && nor_report.identity[1] == 0xc22539u) {
        scan(read_nor, FACTORY_DISPLAY, OPENFCLW_NOR_RIGHT, &nor_report.factory);
        scan(read_nor, SAVED_DISPLAY, OPENFCLW_NOR_RIGHT, &nor_report.settings);
        if (OPENFCLW_NOR_RIGHT) {
            scan(read_nor, ALS_SCALE, true, &nor_report.als_scale);
            scan(read_nor, IMU_CALIBRATION, true, &nor_report.imu_calibration);
        }
    }
#endif

    for (unsigned i = 1; i < sizeof(pins) / sizeof(*pins); ++i) PAD(pins[i]) = pads[i];
    PAD(CHIP_SELECT) = pads[0];
    drive(CLOCK, output[2] & (1u << (CLOCK % 32u)));
    drive(DATA_OUT, output[1] & (1u << (DATA_OUT % 32u)));
    drive(CHIP_SELECT, output[0] & (1u << (CHIP_SELECT % 32u)));
    PADKEY = 0;
#ifdef OPENFCLW_NOR_IMU
    docked_imu_check();
#endif
    nor_report.challenge = nor_challenge;
    __asm volatile("dsb" ::: "memory");
#ifdef OPENFCLW_NOR_CALIBRATION
    nor_report.marker = 0x4e4f5242u + OPENFCLW_NOR_RIGHT;
#else
    nor_report.marker = 0x4e4f5231u;
#endif
}
