/* RAM trial. Retain the transport, panel and sensor domains during core sleep. */
#define SLEEP_SCR MMIO(0xe000ed10u)
#define SLEEP_SYSTICK MMIO(0xe000e010u)
#define SLEEP_NVIC_ENABLE MMIO(0xe000e104u)
#define SLEEP_NVIC_DISABLE MMIO(0xe000e184u)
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
#define SLEEP_OTP_STATUS MMIO(0x40014ac4u)

enum {
    SLEEP_COMPARE_A = 1u,
    SLEEP_OTP_POWER = 1u << 27,
    SLEEP_CRYPTO_POWER = 1u << 21,
    SLEEP_CORE_DEEP = 1u << 30,
    SLEEP_SYSTEM_DEEP = 1u << 31,
    SLEEP_INTERVAL_TICKS = 328u,
    OTP_ENABLE_MISSING = 1u,
    OTP_CRYPTO_POWERED = 2u,
    OTP_STATUS_BUSY = 4u,
};

volatile struct {
    uint32_t attempts, core_returns, system_returns, timer_returns;
    uint32_t radio_ready_returns, elapsed_ticks, longest_ticks, last_power;
    uint32_t fault, at_head_up, at_present;
    uint32_t otp_guard_hits, first_guard_attempt, first_guard_flags;
    uint32_t first_guard_enable, first_guard_power, first_guard_otp_status;
    uint32_t otp_gated_core_returns, otp_retained_core_returns;
} physical_connected_sleep_report;

bool physical_panel_black_committed(void);
extern volatile uint32_t physical_present_acks;

static bool sleep_wait_otp(bool enabled)
{
    for (unsigned i = 0; i < 1000000u; ++i)
        if (((POWER_STATUS & SLEEP_OTP_POWER) != 0) == enabled) return true;
    return false;
}

static void poll_connected_sleep(void)
{
    static uint32_t tick_remainder;
    if (!transport_report.handle || !control_state.framebuffer_active || !physical_present_acks
        || (PHYSICAL_ROLE == 82 ? !app_suspended : !physical_panel_black_committed())
        || physical_connected_sleep_report.fault || (READY & RADIO_PIN)) return;

    if (SLEEP_TIMER_CONFIG != 0x103u) {
        physical_connected_sleep_report.fault = 1;
        return;
    }

    __asm volatile("cpsid i" ::: "memory");
    const uint32_t device_power = POWER_STATUS;
    const bool otp_powered = (device_power & SLEEP_OTP_POWER) != 0;
    bool gate_otp = otp_powered;
    if (otp_powered) {
        const uint32_t enables = POWER_ENABLE;
        const uint32_t otp_status = enables & SLEEP_OTP_POWER ? SLEEP_OTP_STATUS : 0;
        const uint32_t guard = ((enables & SLEEP_OTP_POWER) ? 0 : OTP_ENABLE_MISSING)
            | ((device_power & SLEEP_CRYPTO_POWER) ? OTP_CRYPTO_POWERED : 0)
            | ((otp_status & 1u) ? OTP_STATUS_BUSY : 0);
        if (guard) {
            if (!physical_connected_sleep_report.otp_guard_hits++) {
                physical_connected_sleep_report.first_guard_attempt = physical_connected_sleep_report.attempts + 1;
                physical_connected_sleep_report.first_guard_flags = guard;
                physical_connected_sleep_report.first_guard_enable = enables;
                physical_connected_sleep_report.first_guard_power = device_power;
                physical_connected_sleep_report.first_guard_otp_status = otp_status;
            }
            // Leave the guarded domain alone. Core sleep may retain it.
            gate_otp = false;
        }
    }
    if (gate_otp) {
        POWER_ENABLE &= ~SLEEP_OTP_POWER;
        if (!sleep_wait_otp(false)) {
            physical_connected_sleep_report.fault = 3;
            goto restore_otp;
        }
    }

    const uint32_t timer_start = SLEEP_TIMER_COUNTER;
    SLEEP_TIMER_ENABLE &= ~SLEEP_COMPARE_A;
    SLEEP_TIMER_COMPARE = SLEEP_INTERVAL_TICKS;
    unsigned attempts = 100000u;
    while (SLEEP_TIMER_COUNTER - timer_start < 12u && --attempts) {}
    if (!attempts) {
        physical_connected_sleep_report.fault = 4;
        goto restore_otp;
    }

    SLEEP_TIMER_CLEAR = SLEEP_COMPARE_A;
    SLEEP_NVIC_CLEAR = SLEEP_COMPARE_A;
    if (!(READY & RADIO_PIN)) {
        const uint32_t systick = SLEEP_SYSTICK & 7u, scr = SLEEP_SCR;
        const uint32_t tcm = SLEEP_TCM_CONFIG, sram = SLEEP_SRAM_CONFIG;
        SLEEP_SYSTICK = 0;
        SLEEP_TCM_CONFIG = tcm & ~1u;
        SLEEP_SRAM_CONFIG = sram & ~7u;
        SLEEP_SYSTEM_POWER = 0xe0000000u;
        SLEEP_NVIC_ENABLE = SLEEP_COMPARE_A;
        SLEEP_TIMER_ENABLE |= SLEEP_COMPARE_A;
        SLEEP_SCR = scr | 4u;
        const uint32_t start = SLEEP_TIMER_COUNTER;
        ++physical_connected_sleep_report.attempts;
        __asm volatile("dsb\n wfi\n isb" ::: "memory");

        const uint32_t power = SLEEP_SYSTEM_POWER;
        const uint32_t elapsed = SLEEP_TIMER_COUNTER - start;
        physical_connected_sleep_report.last_power = power;
        if (power & SLEEP_CORE_DEEP) {
            ++physical_connected_sleep_report.core_returns;
            if (gate_otp) ++physical_connected_sleep_report.otp_gated_core_returns;
            else if (otp_powered) ++physical_connected_sleep_report.otp_retained_core_returns;
        }
        physical_connected_sleep_report.system_returns += (power & SLEEP_SYSTEM_DEEP) != 0;
        physical_connected_sleep_report.timer_returns += (SLEEP_TIMER_STATUS & SLEEP_COMPARE_A) != 0;
        physical_connected_sleep_report.radio_ready_returns += (READY & RADIO_PIN) != 0;
        physical_connected_sleep_report.elapsed_ticks += elapsed;
        if (elapsed > physical_connected_sleep_report.longest_ticks)
            physical_connected_sleep_report.longest_ticks = elapsed;

        SLEEP_SCR = scr;
        SLEEP_TIMER_ENABLE &= ~SLEEP_COMPARE_A;
        SLEEP_TIMER_CLEAR = SLEEP_COMPARE_A;
        SLEEP_NVIC_DISABLE = SLEEP_COMPARE_A;
        SLEEP_NVIC_CLEAR = SLEEP_COMPARE_A;
        SLEEP_TCM_CONFIG = tcm;
        SLEEP_SRAM_CONFIG = sram;
        SLEEP_SYSTICK = systick;
        // Advance protocol clocks for the interval the MCU timer was paused.
        tick_remainder += elapsed * 100u;
        while (tick_remainder >= 32768u) {
            tick_remainder -= 32768u;
            (void)transport_tick_irq();
        }
    }

restore_otp:
    if (gate_otp) {
        POWER_ENABLE |= SLEEP_OTP_POWER;
        if (!sleep_wait_otp(true)) physical_connected_sleep_report.fault = 5;
    }
    __asm volatile("dsb\n cpsie i\n isb" ::: "memory");
}
