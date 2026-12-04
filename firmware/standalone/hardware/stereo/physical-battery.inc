/* nPM1300 product specification, System Monitor and CHARGER chapters.
 * Only the VBAT measurement task and its ready acknowledgement are written. */
#define PMIC_VBUS_STATUS 0x0207u
#define PMIC_CHARGE_STATUS 0x0334u
#define PMIC_ADC_EVENT_SET 0x0002u
#define PMIC_ADC_EVENT_CLEAR 0x0003u
#define PMIC_VBAT_TASK 0x0500u
#define PMIC_ADC_CONFIG 0x0509u
#define PMIC_VBAT_MSB 0x0511u
#define PMIC_ADC_RESULT_LSB 0x0515u
#define PMIC_VBAT_BURST0_MSB 0x0516u
#define PMIC_ADC_BURST_LSB 0x051au
#define VBAT_READY (1u << 0)
#define VBAT_BURST (1u << 1)
#define CHARGE_COMPLETE (1u << 1)
#define CHARGE_ACTIVE ((1u << 2) | (1u << 3) | (1u << 4))

volatile struct {
    uint32_t samples, failures, millivolts, percentage, charging, vbus, charger;
} physical_battery_report;

bool physical_battery_docked(void)
{
    uint8_t vbus;
    return pmic_ready && iom_read(PMIC_VBUS_STATUS, &vbus) && (vbus & 1u);
}

static bool read_battery_voltage(unsigned *millivolts)
{
    uint8_t config, event, msb, lsb;
    if (!iom_read(PMIC_ADC_CONFIG, &config) ||
        !iom_write(PMIC_ADC_EVENT_CLEAR, VBAT_READY) ||
        !iom_write(PMIC_VBAT_TASK, 1u)) return false;
    for (unsigned i = 0; i < 40u; ++i) {
        if (!iom_read(PMIC_ADC_EVENT_SET, &event)) return false;
        if (!(event & VBAT_READY)) continue;
        bool burst = (config & VBAT_BURST) != 0;
        if (!iom_read(burst ? PMIC_VBAT_BURST0_MSB : PMIC_VBAT_MSB, &msb) ||
            !iom_read(burst ? PMIC_ADC_BURST_LSB : PMIC_ADC_RESULT_LSB, &lsb)) return false;
        *millivolts = (((unsigned)msb * 4u + (lsb & 3u)) * 5000u + 512u) / 1024u;
        return *millivolts >= 2300u && *millivolts <= 4600u;
    }
    return false;
}

bool physical_battery_sample(uint8_t *percentage, uint8_t *charging)
{
    unsigned millivolts;
    uint8_t vbus, charger;
    if (!pmic_ready || !read_battery_voltage(&millivolts) ||
        !iom_read(PMIC_VBUS_STATUS, &vbus) || !iom_read(PMIC_CHARGE_STATUS, &charger)) {
        ++physical_battery_report.failures;
        return false;
    }
    /* RAM bench estimate. Loaded VBAT is not a calibrated state-of-charge gauge. */
    unsigned level = millivolts <= 3300u ? 0u : (millivolts - 3300u) * 100u / 1150u;
    *percentage = (vbus & 1u) && (charger & CHARGE_COMPLETE) ? 100u : (level < 99u ? level : 99u);
    *charging = ((vbus & 1u) && (charger & CHARGE_ACTIVE)) != 0;
    ++physical_battery_report.samples;
    physical_battery_report.millivolts = millivolts;
    physical_battery_report.percentage = *percentage;
    physical_battery_report.charging = *charging;
    physical_battery_report.vbus = vbus;
    physical_battery_report.charger = charger;
    return true;
}

#ifdef FACECLAW_CASE_UART_REPLY
static bool read_case_battery_current(int *milliamps)
{
    /* nPM1300 single-shot VBAT+IBAT. Restore ADC enables after the sample. */
    const uint16_t current_enable = 0x0524, current_status = 0x0510;
    const uint8_t current_ready = 1u << 6;
    uint8_t saved_config, saved_enable, status, event, msb, lsb;
    if (!iom_read(PMIC_ADC_CONFIG, &saved_config) || !iom_read(current_enable, &saved_enable))
        return false;
    if (!iom_write(PMIC_ADC_CONFIG, saved_config & ~VBAT_BURST)) return false;
    bool valid = false;
    if (iom_write(current_enable, 1) && iom_write(PMIC_ADC_EVENT_CLEAR, current_ready)
        && iom_write(PMIC_VBAT_TASK, 1)) {
        for (unsigned i = 0; i < 150; ++i) {
            if (!iom_read(PMIC_ADC_EVENT_SET, &event)) break;
            if (!(event & current_ready)) continue;
            valid = iom_read(current_status, &status) && !(status & 0x10u)
                && iom_read(0x0518, &msb) && iom_read(PMIC_ADC_BURST_LSB, &lsb);
            break;
        }
    }
    bool restored_enable = iom_write(current_enable, saved_enable);
    bool restored_config = iom_write(PMIC_ADC_CONFIG, saved_config);
    if (!valid || !restored_enable || !restored_config) return false;

    const uint8_t mode = (status >> 2) & 3u;
    if (mode == 2) {
        *milliamps = 0; /* VBUS powers the system in this mode. */
        return true;
    }
    if (mode != 3 || !iom_read(0x0308, &event) || !iom_read(0x0309, &status)) return false;
    const unsigned adc = ((unsigned)msb << 2) | ((lsb >> 4) & 3u);
    const unsigned limit_ma = 4u * event + 2u * (status & 1u);
    const unsigned measured = (adc * limit_ma * 125u + 51150u) / 102300u;
    if (measured > 255) return false;
    *milliamps = (int)measured;
    return true;
}

bool physical_case_battery(unsigned *millivolts, uint8_t *percentage, uint8_t *complete,
                           int *milliamps)
{
    uint8_t charging;
    if (!physical_battery_docked() || !physical_battery_sample(percentage, &charging) ||
        !(physical_battery_report.vbus & 1u))
        return false;
    *millivolts = physical_battery_report.millivolts;
    *complete = (physical_battery_report.charger & CHARGE_COMPLETE) != 0;
    return read_case_battery_current(milliamps);
}
#endif
