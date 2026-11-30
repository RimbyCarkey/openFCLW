/* Time sleep with the Apollo510 system timer's existing crystal clock. */
#include <stdbool.h>
#include <stdint.h>

#define REG(address) (*(volatile uint32_t *)(address))
#define TIMER_CONFIG REG(0x40008800)
#define TIMER_COUNTER REG(0x40008804)
#define TIMER_COMPARE_A REG(0x40008820)
#define TIMER_IRQ_ENABLE REG(0x40008900)
#define TIMER_IRQ_STATUS REG(0x40008904)
#define TIMER_IRQ_CLEAR REG(0x40008908)

enum { COMPARE_A = 1, XTAL_COMPARE_A = 0x103 };
#ifdef FACECLAW_SYSTEM_DEEP_SLEEP_TEST
/* Apollo510 PWRCTRL, OTP and SCB register definitions. Ambiq HAL b0a4d121. */
#define DEVICE_ENABLE REG(0x40021004u)
#define DEVICE_STATUS REG(0x40021008u)
#define AUDIO_STATUS REG(0x40021010u)
#define TCM_RETENTION REG(0x4002101cu)
#define SYSTEM_POWER REG(0x40021020u)
#define SRAM_RETENTION REG(0x4002102cu)
#define OTP_STATUS REG(0x40014ac4u)
#define SLEEP_CONTROL REG(0xe000ed10u)
#define CORE_LOW_POWER REG(0xe001e300u)
#define CPU_POWER_CONTROL REG(0x40021050u)
#define MCU_PERFORMANCE REG(0x40021000u)
#define SYSTEM_PLL_CONTROL REG(0x400204d8u)
enum {
    DELAY_TICKS = 2048,
    STARTED = 0x53595731,
    COMPLETE = 0x53595732,
    /* Isolated probe owns no peripherals. Gate only the docked loader's
     * observed IOM4–7, UART0–3, MSPI0 and idle OTP clocks/domains. */
    RESIDENT_DEVICES = 0x08005fe0u,
    OTP_POWER = 1u << 27,
    SLEEP_LATCHES = 0xe0000000u,
};
static volatile uint32_t display_cookie __attribute__((section(".display"), used));
static volatile uint32_t staging_cookie __attribute__((section(".staging"), used));
static volatile uint32_t panel_cookie __attribute__((section(".panel"), used));
#else
enum { DELAY_TICKS = 512, STARTED = 0x57534c31, COMPLETE = 0x57534c32 };
#endif

struct WakeSample {
    uint32_t entered, returned, interrupt_tick, interrupt_status, exception;
#ifdef FACECLAW_SYSTEM_DEEP_SLEEP_TEST
    uint32_t system_power, retention_mask;
#endif
};

volatile struct {
    uint32_t magic, original_timer_config, samples, error;
    struct WakeSample wakes[2];
#ifdef FACECLAW_SYSTEM_DEEP_SLEEP_TEST
    uint32_t device_enable, device_status, audio_status, devices_after_gating;
    uint32_t devices_after_restore, original_tcm, original_sram, original_scr;
    uint32_t original_core_low_power, requested_core_low_power, core_low_power_before_wfi;
    uint32_t cpu_power_control, mcu_performance, system_pll_control;
#endif
} wake_report;

static uint32_t timer_now(void)
{
    uint32_t a = TIMER_COUNTER;
    uint32_t b = TIMER_COUNTER;
    return a == b ? b : TIMER_COUNTER;
}

void stimer_wake_irq(void)
{
    if (wake_report.samples >= 2) return;
    volatile struct WakeSample *wake = &wake_report.wakes[wake_report.samples];
    wake->interrupt_tick = timer_now();
    wake->interrupt_status = TIMER_IRQ_STATUS;
    uint32_t exception;
    __asm volatile("mrs %0, ipsr" : "=r"(exception));
    wake->exception = exception;
    TIMER_IRQ_CLEAR = COMPARE_A;
    (void)TIMER_IRQ_STATUS;
}

static bool wait_timer_ticks(uint32_t start, uint32_t duration)
{
    unsigned attempts = 10000000;
    while (timer_now() - start < duration && --attempts) {}
    return attempts != 0;
}

static bool test_sleep(volatile struct WakeSample *wake)
{
    TIMER_IRQ_ENABLE = 0;
    wake->entered = timer_now();
    TIMER_COMPARE_A = DELAY_TICKS;
    /* Let the new compare cross the clock domain before rearming the IRQ. */
    if (!wait_timer_ticks(wake->entered, 8)) return false;
    TIMER_IRQ_CLEAR = COMPARE_A;
    (void)TIMER_IRQ_STATUS;
    if (!wait_timer_ticks(wake->entered, 12)) return false;
    REG(0xe000e284) = COMPARE_A;
    TIMER_IRQ_ENABLE = COMPARE_A;
    __asm volatile("dsb\n isb" ::: "memory");
    if ((TIMER_IRQ_STATUS | REG(0xe000e204)) & COMPARE_A) return false;
#ifdef FACECLAW_SYSTEM_DEEP_SLEEP_TEST
    volatile uint32_t stack_cookie = 0x51a2d6c8u;
    display_cookie = 0x428a2f01u;
    staging_cookie = 0xc10c3d08u;
    panel_cookie = 0xa92213bcu;
    const uint32_t itcm_word = REG(0x1000u);
    SYSTEM_POWER = SLEEP_LATCHES;
    if (SYSTEM_POWER & SLEEP_LATCHES) return false;
#endif
    /* PRIMASK keeps the ISR pending until after WFI has returned. */
    __asm volatile("dsb\n wfi\n isb" ::: "memory");
    wake->returned = timer_now();
#ifdef FACECLAW_SYSTEM_DEEP_SLEEP_TEST
    wake->system_power = SYSTEM_POWER;
    wake->retention_mask = (REG(0x1000u) == itcm_word ? 1u : 0u) |
                           (stack_cookie == 0x51a2d6c8u ? 2u : 0u) |
                           (display_cookie == 0x428a2f01u ? 4u : 0u) |
                           (staging_cookie == 0xc10c3d08u ? 8u : 0u) |
                           (panel_cookie == 0xa92213bcu ? 16u : 0u);
#endif
    __asm volatile("cpsie i\n isb" ::: "memory");
    unsigned wait = 100000;
    while (!wake->exception && --wait) {}
    __asm volatile("cpsid i" ::: "memory");
    uint32_t elapsed = wake->returned - wake->entered;
    return wake->exception == 48 && (wake->interrupt_status & COMPARE_A)
           && elapsed >= DELAY_TICKS - 4
#ifdef FACECLAW_SYSTEM_DEEP_SLEEP_TEST
           && elapsed < DELAY_TICKS + 96 && wake->retention_mask == 31
#else
           && elapsed < DELAY_TICKS + 16
#endif
           ;
}

#ifdef FACECLAW_SYSTEM_DEEP_SLEEP_TEST
static bool wait_device_status(uint32_t expected)
{
    const uint32_t started = timer_now();
    for (unsigned pass = 0; pass < 2000000; ++pass) {
        if (DEVICE_STATUS == expected) return true;
        if (timer_now() - started >= 3277u) break;
    }
    return false;
}
#endif

void stimer_wake_test(void)
{
    __asm volatile("cpsid i" ::: "memory");
    REG(0xe000e010) = 0; /* Stop SysTick and clear pending SysTick/PendSV. */
    REG(0xe000ed04) = (1u << 25) | (1u << 27);
#ifndef FACECLAW_SYSTEM_DEEP_SLEEP_TEST
    REG(0xe000ed10) &= ~4u; /* Cortex-M normal sleep, full existing memory retention. */
#endif
    wake_report.magic = STARTED;
    wake_report.original_timer_config = TIMER_CONFIG;
#ifdef FACECLAW_SYSTEM_DEEP_SLEEP_TEST
    wake_report.device_enable = DEVICE_ENABLE;
    wake_report.device_status = DEVICE_STATUS;
    wake_report.audio_status = AUDIO_STATUS;
    wake_report.original_tcm = TCM_RETENTION;
    wake_report.original_sram = SRAM_RETENTION;
    wake_report.original_scr = SLEEP_CONTROL;
    wake_report.original_core_low_power = CORE_LOW_POWER;
    wake_report.cpu_power_control = CPU_POWER_CONTROL;
    wake_report.mcu_performance = MCU_PERFORMANCE;
    wake_report.system_pll_control = SYSTEM_PLL_CONTROL;
    const uint32_t original_devices = wake_report.device_enable;
    if (TIMER_CONFIG != XTAL_COMPARE_A || ((original_devices | DEVICE_STATUS) & ~RESIDENT_DEVICES) ||
        AUDIO_STATUS || ((DEVICE_STATUS & OTP_POWER) && (OTP_STATUS & 1u))) {
        wake_report.error = 3;
        return;
    }
    DEVICE_ENABLE = 0;
    const bool gated = wait_device_status(0);
    wake_report.devices_after_gating = DEVICE_STATUS;
    if (!gated) {
        wake_report.error = 4;
        DEVICE_ENABLE = original_devices;
        return;
    }
    TCM_RETENTION &= ~1u;
    SRAM_RETENTION &= ~7u;
    /* Keep the PDRAMS policy and leave an already-off PDEPU off. The
     * Apollo510 HAL requests retention for PDCORE and an active PDEPU. */
    uint32_t original = wake_report.original_core_low_power;
    uint32_t low_power = (original & ~3u) | 2u;
    if ((original & 0x30u) != 0x30u) low_power = (low_power & ~0x30u) | 0x20u;
    wake_report.requested_core_low_power = low_power;
    CORE_LOW_POWER = low_power;
    wake_report.core_low_power_before_wfi = CORE_LOW_POWER;
    SLEEP_CONTROL |= 4u;
#endif
    uint32_t original_irq_enable = TIMER_IRQ_ENABLE;
    TIMER_IRQ_ENABLE = 0;
    TIMER_CONFIG = XTAL_COMPARE_A;
    TIMER_IRQ_CLEAR = COMPARE_A;
    REG(0xe000e284) = COMPARE_A;
    REG(0xe000e104) = COMPARE_A;

    while (wake_report.samples < 2) {
        unsigned i = wake_report.samples;
        if (!test_sleep(&wake_report.wakes[i])) {
            wake_report.error = i + 1;
            break;
        }
        ++wake_report.samples;
    }

    REG(0xe000e184) = COMPARE_A;
    REG(0xe000e284) = COMPARE_A;
    TIMER_IRQ_CLEAR = COMPARE_A;
    TIMER_IRQ_ENABLE = original_irq_enable;
    TIMER_CONFIG = wake_report.original_timer_config;
    __asm volatile("dsb" ::: "memory");
#ifdef FACECLAW_SYSTEM_DEEP_SLEEP_TEST
    SLEEP_CONTROL = wake_report.original_scr;
    CORE_LOW_POWER = wake_report.original_core_low_power;
    TCM_RETENTION = wake_report.original_tcm;
    SRAM_RETENTION = wake_report.original_sram;
    DEVICE_ENABLE = original_devices;
    const bool restored = wait_device_status(wake_report.device_status);
    wake_report.devices_after_restore = DEVICE_STATUS;
    if (!restored) wake_report.error = 5;
#endif
    if (!wake_report.error) wake_report.magic = COMPLETE;
}
