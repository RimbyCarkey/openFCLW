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
