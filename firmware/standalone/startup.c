#include <stdint.h>

extern uint32_t data_load, data_start, data_end, bss_start, bss_end, stack_top;

void reset_handler(void);
static void fault_handler(void);
static void systick_handler(void);

typedef void (*Handler)(void);

__attribute__((section(".vectors"), used))
const Handler vectors[256] = {
    [0] = (Handler)&stack_top,
    [1] = reset_handler,
    [2 ... 14] = fault_handler,
    [15] = systick_handler,
    [16 ... 255] = fault_handler,
};

struct BootReport {
    uint32_t started;
    uint32_t timer_interrupts;
    uint32_t timer_exception;
    uint32_t fault_exception;
};

__attribute__((section(".bss.boot_report"), used))
static volatile struct BootReport report;
_Static_assert(sizeof(struct BootReport) == 16, "Unexpected boot report layout");

#define MMIO32(address) (*(volatile uint32_t *)(address))
#define SYSTICK_CONTROL MMIO32(0xe000e010)
#define SYSTICK_RELOAD MMIO32(0xe000e014)
#define SYSTICK_CURRENT MMIO32(0xe000e018)
#define VECTOR_TABLE MMIO32(0xe000ed08)

static uint32_t exception_number(void)
{
    uint32_t value;
    __asm volatile("mrs %0, ipsr" : "=r"(value));
    return value;
}

static void halt(void)
{
    for (;;) {
        __asm volatile("wfi");
    }
}

void reset_handler(void)
{
    __asm volatile("cpsid i" ::: "memory");
    VECTOR_TABLE = (uintptr_t)vectors;
    __asm volatile("dsb\n\tisb" ::: "memory");

    const uint32_t *source = &data_load;
    for (volatile uint32_t *dest = &data_start; (uintptr_t)dest < (uintptr_t)&data_end;) {
        *dest++ = *source++;
    }
    for (volatile uint32_t *dest = &bss_start; (uintptr_t)dest < (uintptr_t)&bss_end;) {
        *dest++ = 0;
    }

    report.started = UINT32_C(0x46434c57);
    SYSTICK_CONTROL = 0;
    SYSTICK_RELOAD = 999;
    SYSTICK_CURRENT = 0;
    SYSTICK_CONTROL = 7; /* Core clock, interrupt enabled, counter enabled. */
    __asm volatile("cpsie i" ::: "memory");
    halt();
}

static void systick_handler(void)
{
    SYSTICK_CONTROL = 0;
    report.timer_exception = exception_number();
    report.timer_interrupts++;
}

static void fault_handler(void)
{
    report.fault_exception = exception_number();
    __asm volatile("cpsid i" ::: "memory");
    halt();
}
