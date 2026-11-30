/* Standalone RAM probe for the docked temple's TI ambient light sensor. */
#include <stdbool.h>
#include <stdint.h>

#include "ambient-bus.h"

#define REG(address) (*(volatile uint32_t *)(address))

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

void rev45_ram_test(void)
{
    __asm volatile("cpsid i" ::: "memory");
    ambient_report.marker = 0x414c5331u;
    ambient_report.failed_stage = 1;
    if ((REG(0x2007763c) & 0xffffu) != 0x0501u) return;

    ambient_bus_start();
    ambient_report.failed_stage = 2;
    if (!delay_ms(8)) return;

    uint16_t maker = 0, device = 0, config = 0;
    ambient_report.failed_stage = 3;
    if (!als_read_register(0x7e, &maker)) return;
    ambient_report.identity = (uint32_t)maker << 16;
    if (!als_read_register(0x7f, &device)) return;
    ambient_report.identity |= device;
    if (maker != 0x5449 || device != 0x3001 || !als_read_register(1, &config)) return;
    ambient_report.original_config = config;

    /* Preserve writable fields, select automatic range and continuous 100 ms
     * conversions. Skip read-only status bits in the configuration write. */
    const unsigned writable = 0xfe1fu;
    ambient_report.failed_stage = 4;
    const uint16_t desired = (config & 0x001fu) | 0xc600u;
    uint16_t active = 0, restored = 0;
    bool configured = als_write_config(desired) && als_read_register(1, &active);
    ambient_report.active_config = active;
    if (configured && (active & writable) == desired) {
        ambient_report.failed_stage = 5;
        for (unsigned i = 0; i < SAMPLE_COUNT; ++i) {
            uint16_t value, status = 0;
            for (unsigned retry = 0; retry < 12; ++retry) {
                status = 0;
                if (!delay_ms(25) || !als_read_register(1, &status) || (status & 0x80u)) break;
            }
            if (!(status & 0x80u) || !als_read_register(0, &value)) break;
            ambient_report.results[i] = value;
            ++ambient_report.samples;
        }
    }

    if (!als_write_config(config & writable) || !als_read_register(1, &restored)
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
