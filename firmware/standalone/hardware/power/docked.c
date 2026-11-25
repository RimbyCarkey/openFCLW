/* Poll read-only nPM1300 status on the qualified mode-5 board. */
#include <stdbool.h>
#include <stdint.h>

#define REG(address) (*(volatile uint32_t *)(address))
#define IOM(offset) REG(0x40057000u + (offset))

enum { SAMPLE_COUNT = 12, WAIT_CYCLES = 400000 };
static const uint16_t registers[] = {0x0207, 0x0334, 0x0336, 0x0337};

volatile struct {
    uint32_t magic, board, samples, read_error;
    uint8_t values[SAMPLE_COUNT][sizeof(registers) / sizeof(registers[0])];
} charging_report;

static bool command(unsigned operation)
{
    IOM(0x208) = 0x7fffu;
    IOM(0x120) = operation;
    for (unsigned i = 0; i < WAIT_CYCLES; ++i) {
        unsigned status = IOM(0x204);
        if (status & 0x27cu) {
            charging_report.read_error = status;
            return false;
        }
        if (status & 1u) return true;
    }
    charging_report.read_error = 0x80000000u | IOM(0x204);
    return false;
}

static bool read_register(uint16_t address, volatile uint8_t *value)
{
    /* Set the register pointer and request one byte. Send no value byte. */
    IOM(0x10c) = (address >> 8) | ((address & 255u) << 8);
    if (!command(0x201) || !command(0x102)) return false;
    *value = IOM(0x108);
    return true;
}

static bool wait_sample(void)
{
    REG(0xe000e010) = 0;
    REG(0xe000e014) = 249999u;
    REG(0xe000e018) = 0;
    REG(0xe000e010) = 5;
    bool complete = true;
    for (unsigned ms = 0; ms < 250; ++ms) {
        unsigned wait = WAIT_CYCLES;
        while (!(REG(0xe000e010) & (1u << 16)) && --wait) {}
        if (!wait) {
            complete = false;
            break;
        }
    }
    REG(0xe000e010) = 0;
    if (!complete) charging_report.read_error = 0x40000000u;
    return complete;
}

void rev45_ram_test(void)
{
    __asm volatile("cpsid i" ::: "memory");
    charging_report.magic = 0x43484731;
    charging_report.board = REG(0x2007763c);
    if ((charging_report.board & 0xffffu) != 0x0501u) return;

    REG(0x40010400) = 0x73;
    REG(0x40010058) = REG(0x4001005c) = 0x4200;
    REG(0x40010400) = 0;
    REG(0x40021004) |= 1u << 8;
    unsigned wait = WAIT_CYCLES;
    while (!(REG(0x40021008) & (1u << 8)) && --wait) {}
    if (!wait) {
        charging_report.read_error = 0x20000000u;
        return;
    }
    IOM(0x118) = 0x773b2201u;
    IOM(0x11c) = (IOM(0x11c) & ~1u) | 0x10;
    IOM(0x200) = 0;
    IOM(0x2c0) = 0x3f270;
    IOM(0x2c4) = 0x6b;
    for (unsigned sample = 0; sample < SAMPLE_COUNT; ++sample) {
        for (unsigned i = 0; i < sizeof(registers) / sizeof(registers[0]); ++i) {
            if (!read_register(registers[i], &charging_report.values[sample][i])) return;
        }
        ++charging_report.samples;
        if (!wait_sample()) return;
    }
    __asm volatile("dsb" ::: "memory");
    charging_report.magic = 0x43484732;
}
