/* Time CPU normal sleep with the Apollo510 system timer's existing crystal clock. */
#include <stdbool.h>
#include <stdint.h>

#define REG(address) (*(volatile uint32_t *)(address))
#define TIMER_CONFIG REG(0x40008800)
#define TIMER_COUNTER REG(0x40008804)
#define TIMER_COMPARE_A REG(0x40008820)
#define TIMER_IRQ_ENABLE REG(0x40008900)
#define TIMER_IRQ_STATUS REG(0x40008904)
#define TIMER_IRQ_CLEAR REG(0x40008908)

enum { COMPARE_A = 1, XTAL_COMPARE_A = 0x103, DELAY_TICKS = 512 };

struct WakeSample {
    uint32_t entered, returned, interrupt_tick, interrupt_status, exception;
};

volatile struct {
    uint32_t magic, original_timer_config, samples, error;
    struct WakeSample wakes[2];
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
    /* PRIMASK keeps the ISR pending until after WFI has returned. */
    __asm volatile("dsb\n wfi\n isb" ::: "memory");
    wake->returned = timer_now();
    __asm volatile("cpsie i\n isb" ::: "memory");
    unsigned wait = 100000;
    while (!wake->exception && --wait) {}
    __asm volatile("cpsid i" ::: "memory");
    uint32_t elapsed = wake->returned - wake->entered;
    return wake->exception == 48 && (wake->interrupt_status & COMPARE_A)
           && elapsed >= DELAY_TICKS - 4 && elapsed < DELAY_TICKS + 16;
}

void stimer_wake_test(void)
{
    __asm volatile("cpsid i" ::: "memory");
    REG(0xe000e010) = 0; /* Stop SysTick and clear pending SysTick/PendSV. */
    REG(0xe000ed04) = (1u << 25) | (1u << 27);
    REG(0xe000ed10) &= ~4u; /* Cortex-M normal sleep, full existing memory retention. */

    wake_report.magic = 0x57534c31;
    wake_report.original_timer_config = TIMER_CONFIG;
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
    if (!wake_report.error) wake_report.magic = 0x57534c32;
}
