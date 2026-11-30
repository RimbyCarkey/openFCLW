/* Apollo510 RAM probe. See Ambiq HAL b0a4d121, PWRCTRL and STIMER registers. */
#define SLEEP_SCR MMIO(0xe000ed10u)
#define SLEEP_SYSTICK MMIO(0xe000e010u)
#define SLEEP_SYSTICK_CURRENT MMIO(0xe000e018u)
#define SLEEP_NVIC_ENABLE MMIO(0xe000e104u)
#define SLEEP_NVIC_DISABLE MMIO(0xe000e184u)
#define SLEEP_NVIC_PENDING MMIO(0xe000e204u)
#define SLEEP_NVIC_CLEAR MMIO(0xe000e284u)
#define SLEEP_SYSTEM_POWER MMIO(0x40021020u)
#define SLEEP_TCM_CONFIG MMIO(0x4002101cu)
#define SLEEP_SRAM_CONFIG MMIO(0x4002102cu)
#define SLEEP_TIMER_CONFIG MMIO(0x40008800u)
#define SLEEP_TIMER_COUNTER MMIO(0x40008804u)
#define SLEEP_TIMER_COMPARE MMIO(0x40008820u)
#define SLEEP_TIMER_ENABLE MMIO(0x40008900u)
#define SLEEP_TIMER_STATUS MMIO(0x40008904u)
#define SLEEP_TIMER_CLEAR MMIO(0x40008908u)
#define SLEEP_GPIO_LEVEL MMIO(0x40010404u)
#define SLEEP_GPIO_STATUS MMIO(0x40010534u)
#define SLEEP_GPIO_ENABLE MMIO(0x40010530u)
#define SLEEP_OTP_STATUS MMIO(0x40014ac4u)

#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
#include "physical-peer-sleep.inc"
#endif

enum {
    SLEEP_COMPARE_A = 1u,
    SLEEP_TOUCH_PIN = 1u << 27,
    SLEEP_TOUCH_IRQ = 1u << (56 - 32),
    SLEEP_OTP_POWER = 1u << 27,
    SLEEP_CORE_DEEP = 1u << 30,
    SLEEP_CRYPTO_POWER = 1u << 21,
    SLEEP_SYS_DEEP = 1u << 31,
    SLEEP_TOUCH_WINDOW_MS = 1200,
};

volatile struct {
    uint32_t attempts, deep_returns, gpio_deep_returns, timer_returns;
    uint32_t other_returns, last_gpio_status, last_gpio_ticks, gesture_after_gpio;
    uint32_t preflight_fault, system_deep_returns;
    uint32_t device_power, timer_config, timer_irq_enable;
    uint32_t otp_gates, otp_restores;
} physical_touch_sleep_report;

#ifdef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
#include "physical-system-sleep.inc"
#endif

static uint32_t sleep_next_ms;
static bool sleep_gpio_recent;

void physical_watchdog_poll(void);

static void note_sleep_double_tap(void)
{
    if (sleep_gpio_recent && (int32_t)(sleep_next_ms - wake_now_ms()) > 0) {
        ++physical_touch_sleep_report.gesture_after_gpio;
    }
    sleep_gpio_recent = false;
}

static bool sleep_wait_ticks(uint32_t ticks)
{
    const uint32_t start = SLEEP_TIMER_COUNTER;
    for (unsigned i = 0; i < 1000000; ++i) {
        if (SLEEP_TIMER_COUNTER - start >= ticks) return true;
    }
    return false;
}

#ifndef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
static bool sleep_wait_otp(bool enabled)
{
    for (unsigned i = 0; i < 1000000; ++i) {
        if (((POWER_STATUS & SLEEP_OTP_POWER) != 0) == enabled) return true;
    }
    return false;
}

#endif

static void poll_touch_deep_sleep(bool visible, bool connected, uint32_t now)
{
#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
    if (peer_pending || control_state.wake_nonce ||
        (int32_t)(sleep_peer_awake_until - now) > 0) return;
#else
    /* Right sleeps first. Left takes over after it presents and blanks
     * the frame requested by the right's local gesture. */
    const bool right = ble_touch_source() == 1u;
    if (physical_local_wake_report[0] || (!right && !physical_local_wake_report[2])) return;
#endif
    if (connected || visible || !transport_report.ready || now < 4000 ||
        (int32_t)(now - sleep_next_ms) < 0 || physical_touch_sleep_report.preflight_fault) return;
#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
    if (!(SLEEP_GPIO_LEVEL & SLEEP_PEER_PIN)) return;
#endif

    const uint32_t device_power = POWER_STATUS;
    const uint32_t timer_config = SLEEP_TIMER_CONFIG;
    const uint32_t timer_irq_enable = SLEEP_TIMER_ENABLE;
    physical_touch_sleep_report.device_power = device_power;
    physical_touch_sleep_report.timer_config = timer_config;
    physical_touch_sleep_report.timer_irq_enable = timer_irq_enable;
    if (timer_config != 0x103u) {
        physical_touch_sleep_report.preflight_fault = 2;
        return;
    }

#ifndef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
    /* The resident loader leaves OTP powered. Gate only a powered, enabled,
     * idle OTP controller while crypto is off. No OTP contents are accessed. */
    const bool gate_otp = (device_power & SLEEP_OTP_POWER) != 0;
    if (gate_otp && (!(POWER_ENABLE & SLEEP_OTP_POWER) ||
                     (device_power & SLEEP_CRYPTO_POWER) || (SLEEP_OTP_STATUS & 1u))) {
        physical_touch_sleep_report.preflight_fault = 1;
        return;
    }

#endif
    physical_watchdog_poll();
    __asm volatile("cpsid i" ::: "memory");
    if (!(SLEEP_GPIO_LEVEL & SLEEP_TOUCH_PIN) || !(SLEEP_GPIO_ENABLE & SLEEP_TOUCH_PIN) ||
        (SLEEP_NVIC_PENDING & SLEEP_TOUCH_IRQ)) {
        __asm volatile("cpsie i" ::: "memory");
        return;
    }
#ifdef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
    struct SystemSleepContext system;
    if (!system_sleep_gate(&system)) {
        physical_touch_sleep_report.preflight_fault = 64;
        if (physical_system_sleep_report.error == 2) (void)system_sleep_restore(&system);
        __asm volatile("cpsie i" ::: "memory");
        return;
    }
#else
    if (gate_otp) {
        POWER_ENABLE &= ~SLEEP_OTP_POWER;
        if (!sleep_wait_otp(false)) {
            POWER_ENABLE |= SLEEP_OTP_POWER;
            physical_touch_sleep_report.preflight_fault = 8;
            __asm volatile("cpsie i" ::: "memory");
            return;
        }
        ++physical_touch_sleep_report.otp_gates;
    }
#endif
    const uint32_t systick = SLEEP_SYSTICK & 7u, scr = SLEEP_SCR;
    const uint32_t tcm = SLEEP_TCM_CONFIG, sram = SLEEP_SRAM_CONFIG;
    const uint32_t other_irq = SLEEP_NVIC_ENABLE & ~(SLEEP_TOUCH_IRQ | SLEEP_COMPARE_A);
    SLEEP_NVIC_DISABLE = other_irq;
    SLEEP_SYSTICK = 0;
    MMIO(0xe000ed04u) = 1u << 25; /* Clear pending SysTick. */
    SLEEP_TCM_CONFIG = tcm & ~1u;
    SLEEP_SRAM_CONFIG = sram & ~7u;
    SLEEP_SYSTEM_POWER = 0xe0000000u; /* Clear the sticky sleep indications. */
    /* This RAM image owns compare A. Keep the resident crystal and let the
     * new two-second target traverse the timer clock domain before arming. */
    SLEEP_TIMER_ENABLE &= ~SLEEP_COMPARE_A;
    SLEEP_TIMER_COMPARE = 65536u;
    const bool timer_ready = sleep_wait_ticks(12u);
    SLEEP_TIMER_CLEAR = SLEEP_COMPARE_A;
    SLEEP_NVIC_CLEAR = SLEEP_COMPARE_A;
    SLEEP_NVIC_ENABLE = SLEEP_COMPARE_A;
    SLEEP_TIMER_ENABLE |= SLEEP_COMPARE_A;
#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
    const uint32_t peer_pad = sleep_peer_arm();
#endif
    SLEEP_SCR = scr | 4u;
    const uint32_t start = SLEEP_TIMER_COUNTER;
    if (timer_ready) {
        ++physical_touch_sleep_report.attempts;
        __asm volatile("dsb\n wfi\n isb" ::: "memory");
    } else {
        physical_touch_sleep_report.preflight_fault = 16;
    }

    const uint32_t power = SLEEP_SYSTEM_POWER;
    const uint32_t elapsed = SLEEP_TIMER_COUNTER - start;
    const bool timer = SLEEP_TIMER_STATUS & SLEEP_COMPARE_A;
#ifdef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
    const bool required_sleep = power & SLEEP_SYS_DEEP;
#else
    const bool required_sleep = power & SLEEP_CORE_DEEP;
#endif
    const uint32_t gpio_status = SLEEP_GPIO_STATUS;
    const bool gpio_pending = SLEEP_NVIC_PENDING & SLEEP_TOUCH_IRQ;
    const bool gpio = (gpio_status & SLEEP_TOUCH_PIN) && gpio_pending;
#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
    const bool peer_gpio = (gpio_status & SLEEP_PEER_PIN) && gpio_pending;
    sleep_peer_disarm(peer_pad);
    if (peer_gpio && !gpio && !timer && required_sleep && elapsed >= 32u) {
        sleep_peer_note_wake(now, power, elapsed);
    }
#else
    const bool peer_gpio = false;
#endif
    SLEEP_SCR = scr;
    SLEEP_TIMER_ENABLE &= ~SLEEP_COMPARE_A;
    SLEEP_TIMER_CLEAR = SLEEP_COMPARE_A;
    SLEEP_NVIC_DISABLE = SLEEP_COMPARE_A;
    SLEEP_NVIC_CLEAR = SLEEP_COMPARE_A;
    SLEEP_NVIC_ENABLE = other_irq;
    SLEEP_TCM_CONFIG = tcm;
    SLEEP_SRAM_CONFIG = sram;
    SLEEP_SYSTICK_CURRENT = 0;
    SLEEP_SYSTICK = systick;
#ifdef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
    if (!system_sleep_restore(&system)) physical_touch_sleep_report.preflight_fault = 128;
#else
    if (gate_otp) {
        POWER_ENABLE |= SLEEP_OTP_POWER;
        if (sleep_wait_otp(true) && sleep_wait_ticks(4u)) {
            ++physical_touch_sleep_report.otp_restores;
        } else {
            physical_touch_sleep_report.preflight_fault = 32;
        }
    }
#endif
    __asm volatile("dsb\n cpsie i\n isb" ::: "memory");

    if (!timer_ready) return;
    if (power & SLEEP_CORE_DEEP) ++physical_touch_sleep_report.deep_returns;
    if (power & SLEEP_SYS_DEEP) ++physical_touch_sleep_report.system_deep_returns;
    if (gpio && !timer && (power & SLEEP_CORE_DEEP) && elapsed >= 32u) {
        ++physical_touch_sleep_report.gpio_deep_returns;
        physical_touch_sleep_report.last_gpio_status = power;
        physical_touch_sleep_report.last_gpio_ticks = elapsed;
        sleep_gpio_recent = required_sleep;
    }
#ifdef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
    if ((power & SLEEP_SYS_DEEP) && !timer && elapsed >= 32u) {
        if (gpio && !peer_gpio) ++physical_system_sleep_report.gpio27_system_returns;
        if (peer_gpio && !gpio) ++physical_system_sleep_report.gpio2_system_returns;
    }
#endif
    if (timer) ++physical_touch_sleep_report.timer_returns;
    if (!timer && !gpio && !peer_gpio) ++physical_touch_sleep_report.other_returns;
    /* Let the complete double-tap decode while awake. Timer returns only
     * service the watchdog and normal transport housekeeping. */
    sleep_next_ms = now + (gpio ? SLEEP_TOUCH_WINDOW_MS : 40u);
}
