/* Receive the case poll on UART2 GPIO44 and drive GPIO42 only for a reply. */
#include <stdint.h>

#define REG(address) (*(volatile uint32_t *)(address))
#define UART(offset) REG(0x4003b000u + (offset))
#define RX_PAD REG(0x40010000u + 4u * 44u)
#define TX_PAD REG(0x40010000u + 4u * 42u)
#define PAD_KEY REG(0x40010400u)
#define TIMER_CONFIG REG(0x40008800u)
#define TIMER_COUNTER REG(0x40008804u)
#define DEVICE_POWER REG(0x40021004u)
#define DEVICE_STATUS REG(0x40021008u)

enum {
    UART2_POWER = 1u << 11, UART_RX_EMPTY = 0x10u,
    CRYSTAL_HZ = 32768u, SAMPLE_SECONDS = 8u, WAIT_LIMIT = 1000000u,
    STARTED = 0x504f4731u, COMPLETE = 0x504f4732u, CAPACITY = 64u,
};

#ifdef FACECLAW_CASE_UART_REPLY
#include "../../case-battery-telemetry.h"
bool display_start(void);
#ifdef FACECLAW_FRESH_BOARD_ADC
uint32_t physical_board_value(void);
#endif
bool physical_case_battery(unsigned *millivolts, uint8_t *percentage, uint8_t *complete,
                           int *milliamps);
#endif

volatile struct {
    uint32_t marker, board, received, error;
    uint16_t data[CAPACITY];
    uint32_t ticks[CAPACITY];
    uint32_t replies, battery_mv, battery_percent, charge_complete, tx_errors;
    int32_t current_ma;
} case_uart_report;
_Static_assert(sizeof(case_uart_report) == 424, "Unexpected case UART report size");

#ifdef FACECLAW_CASE_UART_REPLY
static void answer_status_poll(void)
{
    uint8_t reply[] = {
        0x5a, 0xa5, 0xff, 10, 0x13, 1, 2, 6,
        (uint8_t)case_uart_report.charge_complete,
        (uint8_t)(case_uart_report.battery_mv >> 8), (uint8_t)case_uart_report.battery_mv,
        (uint8_t)case_uart_report.battery_percent,
        case_uart_report.current_ma < 1, (uint8_t)case_uart_report.current_ma,
        0,
    };
    for (unsigned i = 0; i < sizeof(reply) - 1; ++i) reply[sizeof(reply) - 1] += reply[i];

    const uint32_t original_tx = TX_PAD;
    UART(0x30) = 0x319;
    PAD_KEY = 0x73;
    TX_PAD = (original_tx & ~0x31fu) | 0x104u;
    PAD_KEY = 0;
    for (unsigned i = 0; i < sizeof(reply); ++i) UART(0) = reply[i];

    unsigned remaining = WAIT_LIMIT;
    while (((UART(0x18) & 0x88u) != 0x80u) && --remaining) {}
    PAD_KEY = 0x73;
    TX_PAD = original_tx;
    PAD_KEY = 0;
    UART(0x30) = 0x219;
    if (remaining) ++case_uart_report.replies;
    else ++case_uart_report.tx_errors;
}

static bool status_poll_valid(const uint8_t frame[7])
{
#ifdef FACECLAW_CASE_UART_CONNECTED
    const uint8_t side = PHYSICAL_ROLE == 82;
#else
    const uint8_t side = FACECLAW_CASE_UART_PROBE_SIDE;
#endif
    return case_status_poll_valid(frame, side);
}

static bool sample_battery(void)
{
    unsigned millivolts;
    int milliamps;
    uint8_t percentage, complete;
    if (!physical_case_battery(&millivolts, &percentage, &complete, &milliamps)) return false;
    case_uart_report.battery_mv = millivolts;
    case_uart_report.battery_percent = percentage;
    case_uart_report.charge_complete = complete;
    case_uart_report.current_ma = milliamps;
    return true;
}
#endif

#ifdef FACECLAW_CASE_UART_CONNECTED
static uint8_t connected_frame[7];
static unsigned connected_frame_size;
static uint32_t connected_reply_due;
static uint32_t connected_last_byte;
static uint32_t connected_last_sample;
#ifdef FACECLAW_CASE_BATTERY_TELEMETRY
static struct case_battery_reading case_battery;

struct case_battery_reading physical_case_battery_reading(void)
{
    case_battery_expire(&case_battery, TIMER_COUNTER);
    return case_battery;
}
#endif

void physical_case_uart_start(void)
{
    case_uart_report.marker = STARTED;
#ifdef FACECLAW_FRESH_BOARD_ADC
    case_uart_report.board = physical_board_value();
#else
    case_uart_report.board = REG(0x2007763c);
#endif
    if ((case_uart_report.board & 0xffffu) != 0x0501u) {
        case_uart_report.error = 1;
        return;
    }
    if ((TIMER_CONFIG & 0xffu) != 3u) {
        case_uart_report.error = 3;
        return;
    }
    DEVICE_POWER |= UART2_POWER;
    unsigned remaining = WAIT_LIMIT;
    while (!(DEVICE_STATUS & UART2_POWER) && --remaining) {}
    if (!remaining) {
        case_uart_report.error = 2;
        return;
    }
    UART(0x30) = 0;
    UART(0x38) = 0;
    UART(0x24) = 1;
    UART(0x28) = 32;
    UART(0x2c) = 0x70;
    PAD_KEY = 0x73;
    RX_PAD = (RX_PAD & ~0x31fu) | 0x14u;
    PAD_KEY = 0;
    UART(0x30) = 0x219;
    connected_last_sample = TIMER_COUNTER - 10u * CRYSTAL_HZ;
    case_uart_report.marker = COMPLETE;
}

void physical_case_uart_poll(void)
{
    if (case_uart_report.marker != COMPLETE) return;
    const uint32_t now = TIMER_COUNTER;
#ifdef FACECLAW_CASE_BATTERY_TELEMETRY
    case_battery_expire(&case_battery, now);
#endif
    if (connected_reply_due && (int32_t)(now - connected_reply_due) >= 0) {
        if (case_uart_report.battery_mv) answer_status_poll();
        connected_reply_due = 0;
        connected_frame_size = 0;
    }
    for (unsigned budget = 0; budget < 32 && !(UART(0x18) & UART_RX_EMPTY); ++budget) {
        const uint16_t data = UART(0);
        const uint32_t index = case_uart_report.received++;
        if (index < CAPACITY) {
            case_uart_report.data[index] = data;
            case_uart_report.ticks[index] = now;
        }
        if ((data & 0xf00u) || now - connected_last_byte > 8) connected_frame_size = 0;
        connected_last_byte = now;
        if (!(data & 0xf00u) && !connected_reply_due && (connected_frame_size || data == 0x13u)) {
            connected_frame[connected_frame_size++] = (uint8_t)data;
            if (connected_frame_size == sizeof(connected_frame)) {
                if (status_poll_valid(connected_frame)) {
                    connected_reply_due = now + 66u;
#ifdef FACECLAW_CASE_BATTERY_TELEMETRY
                    case_battery = (struct case_battery_reading){
                        .tick = now, .level_and_charge = connected_frame[4], .valid = true,
                    };
#endif
                }
                connected_frame_size = 0;
            }
        }
    }
    const uint32_t sample_interval = case_uart_report.battery_mv ? 10u * CRYSTAL_HZ : CRYSTAL_HZ;
    if (!connected_reply_due && !connected_frame_size &&
        now - connected_last_sample >= sample_interval) {
        connected_last_sample = now;
        if (!sample_battery()) case_uart_report.battery_mv = 0;
    }
}
#endif

#ifndef FACECLAW_CASE_UART_CONNECTED
void rev45_ram_test(void)
{
    __asm volatile("cpsid i" ::: "memory");
    case_uart_report.marker = STARTED;
    case_uart_report.board = REG(0x2007763c);
    if ((case_uart_report.board & 0xffffu) != 0x0501u) {
        case_uart_report.error = 1;
        return;
    }

#ifdef FACECLAW_CASE_UART_REPLY
    if (!display_start()) {
        case_uart_report.error = 4;
        return;
    }
    uint8_t frame[7];
    unsigned frame_size = 0;
    uint32_t last_byte = 0;
    uint32_t reply_due = 0;
#endif

    const uint32_t original_power = DEVICE_POWER;
    DEVICE_POWER = original_power | UART2_POWER;
    unsigned remaining = WAIT_LIMIT;
    while (!(DEVICE_STATUS & UART2_POWER) && --remaining) {}
    if (!remaining) {
        case_uart_report.error = 2;
        DEVICE_POWER = original_power;
        return;
    }

    const uint32_t original_rx = RX_PAD;
    const uint32_t original_timer = TIMER_CONFIG;
    const uint32_t offsets[] = {0x24, 0x28, 0x2c, 0x30, 0x38};
    uint32_t saved[5];
    for (unsigned i = 0; i < 5; ++i) saved[i] = UART(offsets[i]);
    UART(0x30) = 0;
    UART(0x38) = 0;
    UART(0x24) = 1;
    UART(0x28) = 32; /* 24 MHz / (16 * 1.5) = 1 Mbaud. */
    UART(0x2c) = 0x70; /* FIFO, 8N1. */
    PAD_KEY = 0x73;
    RX_PAD = (original_rx & ~0x31fu) | 0x14u;
    PAD_KEY = 0;
    UART(0x30) = 0x219; /* 24 MHz, RX enabled, TX disabled. */
    TIMER_CONFIG = 3;

    const uint32_t start = TIMER_COUNTER;
#ifdef FACECLAW_CASE_UART_REPLY
    uint32_t last_sample = start - CRYSTAL_HZ / 8u;
#endif
    uint32_t previous = start;
    remaining = WAIT_LIMIT;
    for (;;) {
        const uint32_t now = TIMER_COUNTER;
        if (now - start >= CRYSTAL_HZ * SAMPLE_SECONDS) break;
        if (now != previous) remaining = WAIT_LIMIT;
        else if (!--remaining) {
            case_uart_report.error = 3;
            break;
        }
        previous = now;
#ifdef FACECLAW_CASE_UART_REPLY
        if (reply_due && (int32_t)(now - reply_due) >= 0) {
            if (case_uart_report.battery_mv) answer_status_poll();
            reply_due = 0;
            frame_size = 0;
        }
        if (!case_uart_report.battery_mv && !reply_due && !frame_size &&
            now - last_sample >= CRYSTAL_HZ / 8u) {
            last_sample = now;
            (void)sample_battery();
        }
#endif
        if (!(UART(0x18) & UART_RX_EMPTY)) {
            const uint16_t data = UART(0);
            const uint32_t index = case_uart_report.received++;
            if (index < CAPACITY) {
                case_uart_report.data[index] = data;
                case_uart_report.ticks[index] = now - start;
            }
#ifdef FACECLAW_CASE_UART_REPLY
            if ((data & 0xf00u) || now - last_byte > 8) frame_size = 0;
            last_byte = now;
            if (!(data & 0xf00u) && !reply_due && (frame_size || data == 0x13u)) {
                frame[frame_size++] = (uint8_t)data;
                if (frame_size == sizeof(frame)) {
                    if (status_poll_valid(frame)) reply_due = now + 66u;
                    frame_size = 0;
                }
            }
#endif
        }
    }

    UART(0x30) = 0;
    PAD_KEY = 0x73;
    RX_PAD = original_rx;
    PAD_KEY = 0;
    for (unsigned i = 0; i < 5; ++i) UART(offsets[i]) = saved[i];
    TIMER_CONFIG = original_timer;
    DEVICE_POWER = original_power;
    if (!case_uart_report.error) {
        __asm volatile("dsb" ::: "memory");
        case_uart_report.marker = COMPLETE;
    }
}
#endif
