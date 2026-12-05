/* Apollo510 board strap, GPIO16 / GPADC SE3. */
#include <stdbool.h>
#include <stdint.h>

#define REG(address) (*(volatile uint32_t *)(address))
#define DEVICE_POWER REG(0x40021004u)
#define DEVICE_STATUS REG(0x40021008u)
#define PAD_KEY REG(0x40010400u)
#define BOARD_PAD REG(0x40010040u)
#define CLOCK_MISC REG(0x40004044u)
#define ADC_CALIBRATION REG(0x4002010cu)
#define ADC(offset) REG(0x40038000u + (offset))

enum {
    ADC_POWER = 1u << 13, ADC_ENABLE = 1u, FIFO_COUNT = 0xffu << 20,
    FORCE_HFRC = 1u, CALIBRATE_ON_POWER_UP = 1u,
    ADC_CONFIG = 0x02171014u, ADC_REPEAT = 4u, ADC_SLOT_3 = 0x07800301u,
    ADC_TIMER_CONFIG = 0x0004001eu, ADC_TIMER_ENABLE = 1u << 31,
    WAIT_LIMIT = 1200000u,
};

volatile struct {
    uint32_t status, raw, millivolts, board;
} physical_board_adc_report;

bool physical_board_detect(void)
{
    /* Keep the result for later display resumes within this boot. */
    if (physical_board_adc_report.status) return physical_board_adc_report.board != 0;

    const bool was_powered = (DEVICE_POWER & ADC_POWER) != 0;
    const uint32_t calibration = ADC_CALIBRATION & CALIBRATE_ON_POWER_UP;
    if (!was_powered) ADC_CALIBRATION = 0;
    DEVICE_POWER |= ADC_POWER;
    unsigned wait = WAIT_LIMIT;
    while (!(DEVICE_STATUS & ADC_POWER) && --wait) {}
    uint32_t status = 1; /* Power timeout. */
    if (wait) {
        const uint32_t config = ADC(0);
        status = 2; /* ADC already active. */
        if (!(config & ADC_ENABLE)) {
            const uint32_t pad = BOARD_PAD;
            const uint32_t slot = ADC(0x18);
            const uint32_t timer = ADC(0x40);
            const uint32_t hfrc = CLOCK_MISC & FORCE_HFRC;
            CLOCK_MISC |= FORCE_HFRC;
            PAD_KEY = 0x73;
            BOARD_PAD = 0; /* ADCSE3, digital input/output and pulls disabled. */
            PAD_KEY = 0;
            ADC(0x40) = ADC_TIMER_CONFIG;
            ADC(0) = ADC_CONFIG;
            ADC(0x18) = ADC_SLOT_3;
            ADC(0) = ADC_CONFIG | ADC_ENABLE;
            for (unsigned i = 0; i < 16 && (ADC(0x38) & FIFO_COUNT); ++i) {
                (void)ADC(0x3c);
            }
            /* Match Rev 45: one software trigger starts the repeating timer scans. */
            ADC(0x40) = ADC_TIMER_CONFIG | ADC_TIMER_ENABLE;
            ADC(8) = 0x37;
            status = 3; /* Conversion timeout. */
            for (unsigned i = 0; i < 3; ++i) {
                wait = WAIT_LIMIT;
                while (!(ADC(0x38) & FIFO_COUNT) && --wait) {}
                if (!wait) break;
                const uint32_t result = ADC(0x3c);
                if (((result >> 28) & 7u) != 3u) {
                    status = 6;
                    break;
                }
                const uint32_t raw = (result >> 6) & 0x3fffu;
                const uint32_t mv = raw * 1190u >> 12;
                physical_board_adc_report.raw = raw;
                physical_board_adc_report.millivolts = mv;
                /* Rev 45 truncates to integer millivolts before classifying. */
                if (mv <= 100u || mv >= 250u) {
                    status = 4; /* Outside the qualified panel profile. */
                    break;
                }
                if (i == 2) {
                    physical_board_adc_report.board = (mv << 16) | 0x0501u;
                    status = 5;
                }
            }
            ADC(0x40) = ADC_TIMER_CONFIG;
            ADC(0) = (ADC_CONFIG & ~ADC_REPEAT) | ADC_ENABLE;
            ADC(0) = ADC_CONFIG & ~ADC_REPEAT;
            ADC(0x18) = slot;
            ADC(0x40) = timer;
            CLOCK_MISC = (CLOCK_MISC & ~FORCE_HFRC) | hfrc;
            ADC(0) = config;
            PAD_KEY = 0x73;
            BOARD_PAD = pad;
            PAD_KEY = 0;
        }
    }
    if (!was_powered) {
        DEVICE_POWER &= ~ADC_POWER;
        ADC_CALIBRATION = calibration;
    }
    physical_board_adc_report.status = status;
    return status == 5;
}

uint32_t physical_board_value(void)
{
    return physical_board_adc_report.board;
}
