#include <stddef.h>
#include <stdint.h>

extern uint32_t data_load, data_start, data_end, bss_start, bss_end, stack_top;

/* Clang may lower zero-initialized aligned structs to this ARM EABI call. */
void __aeabi_memclr4(void *destination, size_t size)
{
    volatile uint8_t *bytes = destination;
    while (size--) *bytes++ = 0;
}

void reset_handler(void);
static void start_application(void);
static void fault_handler(void);
static void systick_handler(void);
#if defined(FACECLAW_REV45_RAM_TEST)
void rev45_ram_test(void);
#elif defined(FACECLAW_STIMER_WAKE_TEST)
void stimer_wake_test(void);
void stimer_wake_irq(void);
#elif defined(FACECLAW_DISPLAY_PANEL_TEST)
void display_panel_test(void);
#elif defined(FACECLAW_DISPLAY_RING_TEST)
void display_ring_test(const volatile uint32_t *timer_interrupts);
#elif defined(FACECLAW_DISPLAY_SMOKE)
void display_run(const volatile uint32_t *timer_interrupts);
void display_wake_irq(void);
#elif defined(FACECLAW_TRANSPORT_SMOKE)
void transport_run(void);
void transport_ready_irq(void);
#ifdef FACECLAW_TOUCH_GPIO
void touch_irq(void);
#endif
#ifdef FACECLAW_LIVE_HCI
int transport_tick_irq(void);
#endif
#endif

typedef void (*Handler)(void);

__attribute__((section(".vectors"), used))
const Handler vectors[256] = {
    [0] = (Handler)&stack_top,
    [1] = reset_handler,
    [2 ... 14] = fault_handler,
    [15] = systick_handler,
#ifdef FACECLAW_DISPLAY_SMOKE
    [16] = display_wake_irq,
    [17 ... 255] = fault_handler,
#elif defined(FACECLAW_STIMER_WAKE_TEST)
    [16 ... 47] = fault_handler,
    [48] = stimer_wake_irq, /* System timer compare A, IRQ 32. */
    [49 ... 255] = fault_handler,
#elif defined(FACECLAW_TRANSPORT_SMOKE)
#ifdef FACECLAW_TOUCH_GPIO
    [16 ... 71] = fault_handler,
    [72] = touch_irq, /* GPIO IRQ 56 */
    [73 ... 74] = fault_handler,
#else
    [16 ... 74] = fault_handler,
#endif
    [75] = transport_ready_irq, /* GPIO IRQ 59 */
    [76 ... 255] = fault_handler,
#else
    [16 ... 255] = fault_handler,
#endif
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
#define INTERRUPT_CONTROLLER_TYPE MMIO32(0xe000e004)
#define INTERRUPT_CONTROL_STATE MMIO32(0xe000ed04)
#define VECTOR_TABLE MMIO32(0xe000ed08)
#define NVIC_DISABLE(bank) MMIO32(0xe000e180 + 4u * (bank))
#define NVIC_CLEAR_PENDING(bank) MMIO32(0xe000e280 + 4u * (bank))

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

__attribute__((naked))
void reset_handler(void)
{
    /* The Even bootloader can enter with Thread mode using PSP. Switch
     * stacks before any C prologue and keep interrupts masked. */
    __asm volatile(
        "cpsid i\n"
        "ldr r0, =stack_top\n"
        "msr msp, r0\n"
#if defined(FACECLAW_REV45_RAM_TEST) || defined(FACECLAW_STIMER_WAKE_TEST)
        "ldr r0, =bss_end\n"
        "msr msplim, r0\n"
#endif
#ifdef FACECLAW_STACK_WATERMARK
        /* Paint only unused stack, before the first C frame. */
        "ldr r0, =stack_top\n"
        "ldr r1, =bss_end\n"
        "ldr r2, =0xa55aa55a\n"
        "1: cmp r1, r0\n"
        "bhs 2f\n"
        "str r2, [r1], #4\n"
        "b 1b\n"
        "2:\n"
#endif
        "movs r0, #0\n"
        "msr control, r0\n"
        "msr basepri, r0\n"
        "isb\n"
        "b start_application");
}

__attribute__((used))
static void start_application(void)
{
    SYSTICK_CONTROL = 0;
    unsigned banks = (INTERRUPT_CONTROLLER_TYPE & 0xfu) + 1u;
    for (unsigned bank = 0; bank < banks; ++bank) {
        NVIC_DISABLE(bank) = UINT32_MAX;
        NVIC_CLEAR_PENDING(bank) = UINT32_MAX;
    }
    INTERRUPT_CONTROL_STATE = (1u << 25) | (1u << 27); /* Clear SysTick and PendSV. */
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
    SYSTICK_RELOAD = 999;
    SYSTICK_CURRENT = 0;
    SYSTICK_CONTROL = 7; /* Core clock, interrupt enabled, counter enabled. */
    __asm volatile("cpsie i" ::: "memory");
#if defined(FACECLAW_REV45_RAM_TEST)
    rev45_ram_test();
#elif defined(FACECLAW_STIMER_WAKE_TEST)
    stimer_wake_test();
#elif defined(FACECLAW_DISPLAY_PANEL_TEST)
    display_panel_test();
#elif defined(FACECLAW_DISPLAY_RING_TEST)
    display_ring_test(&report.timer_interrupts);
#elif defined(FACECLAW_DISPLAY_SMOKE)
    display_run(&report.timer_interrupts);
#elif defined(FACECLAW_TRANSPORT_SMOKE)
    transport_run();
#endif
    halt();
}

static void systick_handler(void)
{
#ifdef FACECLAW_LIVE_HCI
    if (transport_tick_irq()) return;
#endif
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
