/* Volatile domains qualified by the docked system-wake probe. */
#define SYSTEM_DEVICE_MASK 0x08005fe0u
#define SYSTEM_CORE_LOW_POWER MMIO(0xe001e300u)
#define SYSTEM_AUDIO_STATUS MMIO(0x40021010u)
#define SYSTEM_TX_PAD MMIO(0x40010000u)
#define SYSTEM_TX_SET MMIO(0x4001043cu)

volatile struct {
    uint32_t gates, restores, last_gated_status, last_restored_status;
    uint32_t gpio27_system_returns, gpio2_system_returns, error;
} physical_system_sleep_report;

struct SystemSleepContext {
    uint32_t enables, status, core, tx_pad;
};

static bool system_wait_domains(uint32_t expected)
{
    for (unsigned i = 0; i < 1000000u; ++i) {
        if (POWER_STATUS == expected) return true;
    }
    return false;
}

static void system_sleep_tx_mux(uint32_t config)
{
    SLEEP_PAD_KEY = 0x73;
    SYSTEM_TX_PAD = config;
    SLEEP_PAD_KEY = 0;
}

static bool system_sleep_gate(struct SystemSleepContext *state)
{
    state->enables = POWER_ENABLE;
    state->status = POWER_STATUS;
    state->core = SYSTEM_CORE_LOW_POWER;
    state->tx_pad = SYSTEM_TX_PAD;
    if (((state->enables | state->status) & ~SYSTEM_DEVICE_MASK) ||
        SYSTEM_AUDIO_STATUS || ((state->status & SLEEP_OTP_POWER) && (SLEEP_OTP_STATUS & 1u))) {
        physical_system_sleep_report.error = 1;
        return false;
    }
    /* Keep the UART wire idle-high while its transmitter is powered off. */
    SYSTEM_TX_SET = 1u;
    system_sleep_tx_mux((state->tx_pad & ~0x3ffu) | 0x103u);
    POWER_ENABLE = 0;
    if (!system_wait_domains(0)) {
        physical_system_sleep_report.error = 2;
        return false;
    }
    physical_system_sleep_report.last_gated_status = POWER_STATUS;
    uint32_t low_power = (state->core & ~3u) | 2u;
    if ((state->core & 0x30u) != 0x30u) low_power = (low_power & ~0x30u) | 0x20u;
    SYSTEM_CORE_LOW_POWER = low_power;
    ++physical_system_sleep_report.gates;
    return true;
}

static bool system_sleep_restore(const struct SystemSleepContext *state)
{
    SYSTEM_CORE_LOW_POWER = state->core;
    POWER_ENABLE = state->enables;
    if (!system_wait_domains(state->status)) {
        physical_system_sleep_report.error = 3;
        return false;
    }
    physical_system_sleep_report.last_restored_status = POWER_STATUS;
    input_peer_resume();
    system_sleep_tx_mux(state->tx_pad);
    if (!touch_resume_bus() || !display_start()) {
        physical_system_sleep_report.error = 4;
        return false;
    }
    IOM(0x118) = 0x1201;
    IOM(0x11c) = 1;
    ++physical_system_sleep_report.restores;
    return true;
}
