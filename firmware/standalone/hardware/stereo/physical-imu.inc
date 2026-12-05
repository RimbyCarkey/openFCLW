/* RAM-only IOM4 probe for the right temple's ICM-45608. */
#define IMU_IOM(offset) MMIO(0x40054000u + (offset))
#define IMU_POWER (1u << 5)
#define IMU_I2C_ADDRESS 0x69u
#define IMU_PMIC_RAIL (1u << (129u - 128u))
enum { IMU_SAMPLES = 96, IMU_WHO_AM_I = 0x72, IMU_POWER_MODE = 0x10, IMU_ACCEL_CONFIG = 0x1b };

volatile struct {
    uint32_t marker, stage, identity, iom_status, reads, errors, count;
    uint32_t original_power, original_config, restored;
#ifdef PHYSICAL_IMU_HEAD_UP
    uint32_t head_up, head_down;
#endif
    struct { uint16_t seconds; int16_t x, y, z; } samples[IMU_SAMPLES];
} physical_imu_report;

static bool imu_command(uint32_t command)
{
    IMU_IOM(0x208) = 0x7fffu;
    IMU_IOM(0x120) = command;
    for (unsigned attempts = 0; attempts < 30000; ++attempts) {
        const uint32_t status = IMU_IOM(0x204);
        if (status & 0x27cu) break;
        if ((status & 1u) && !(IMU_IOM(0x248) & 2u)) return true;
    }
    physical_imu_report.iom_status = IMU_IOM(0x204);
    ++physical_imu_report.errors;
    return false;
}

static bool imu_read(uint8_t reg, uint8_t *data, unsigned size)
{
    IMU_IOM(0x10c) = reg;
    if (!imu_command(0x101u) || !imu_command((size << 8) | 2u)) return false;
    for (unsigned i = 0; i < size; i += 4) {
        const uint32_t word = IMU_IOM(0x108);
        for (unsigned j = 0; j < 4 && i + j < size; ++j)
            data[i + j] = word >> (8u * j);
    }
    return true;
}

static bool imu_write(uint8_t reg, uint8_t value)
{
    IMU_IOM(0x10c) = reg | (uint32_t)value << 8;
    return imu_command(0x201u);
}

static bool imu_start(void)
{
    physical_imu_report.marker = 0x494d5531u;
    physical_imu_report.stage = 1;
    POWER_ENABLE |= IMU_POWER;
    for (unsigned attempts = 0; attempts < 30000 && !(POWER_STATUS & IMU_POWER); ++attempts) {}
    if (!(POWER_STATUS & IMU_POWER)) return false;
    MMIO(0x40010400u) = 0x73;
    MMIO(0x40010088u) = MMIO(0x4001008cu) = 0x4200u; /* GPIO34/35 IOM4. */
    MMIO(0x40010204u) = 0x183u; /* GPIO129, channel 1 rail. */
    MMIO(0x40010400u) = 0;
    MMIO(0x4001044cu) = IMU_PMIC_RAIL;
    if (!panel_wait(8)) return false;
    IMU_IOM(0x118) = 0x1d0e2301u;
    IMU_IOM(0x110) = 0;
    IMU_IOM(0x110) = 2;
    // The RAM loader can leave both submodules disabled.
    IMU_IOM(0x11c) = (IMU_IOM(0x11c) & ~1u) | 0x10u;
    IMU_IOM(0x200) = 0;
    IMU_IOM(0x2c0) = 0x3f270u;
    IMU_IOM(0x2c4) = IMU_I2C_ADDRESS;
    physical_imu_report.stage = 2;
    uint8_t identity, power, config;
    if (!imu_read(IMU_WHO_AM_I, &identity, 1)) return false;
    physical_imu_report.identity = identity;
    if (identity != 0x81u || !imu_read(IMU_POWER_MODE, &power, 1) ||
        !imu_read(IMU_ACCEL_CONFIG, &config, 1)) return false;
    physical_imu_report.original_power = power;
    physical_imu_report.original_config = config;
    physical_imu_report.stage = 3;
    if (!imu_write(IMU_POWER_MODE, power & ~3u) ||
        !imu_write(IMU_ACCEL_CONFIG, (config & 0xf0u) | 9u) ||
        !imu_write(IMU_POWER_MODE, (power & ~3u) | 3u) || !panel_wait(30)) return false;
    physical_imu_report.stage = 4;
    return true;
}

static bool imu_restore(void)
{
    const uint8_t power = physical_imu_report.original_power;
    const uint8_t config = physical_imu_report.original_config;
    uint8_t read_power, read_config;
    return imu_write(IMU_POWER_MODE, power & ~3u)
        && imu_write(IMU_ACCEL_CONFIG, config) && imu_write(IMU_POWER_MODE, power)
        && imu_read(IMU_POWER_MODE, &read_power, 1) && read_power == power
        && imu_read(IMU_ACCEL_CONFIG, &read_config, 1) && read_config == config;
}

#ifndef OPENFCLW_DOCKED_IMU_PROBE
#ifdef PHYSICAL_IMU_HEAD_UP
#include "physical-head-up.inc"
#endif

static void imu_poll(uint16_t connection)
{
    static bool started, available;
    static uint32_t sampled_at;
#ifdef PHYSICAL_IMU_HEAD_UP
    static uint32_t logged_at;
    const uint32_t interval = 50u;
#else
    const uint32_t interval = 1000u;
#endif
    if (!connection) {
        if (started && physical_imu_report.stage >= 3)
            physical_imu_report.restored = imu_restore();
        started = false;
#ifdef PHYSICAL_IMU_HEAD_UP
        imu_worn = false;
        imu_reset_pitch();
#endif
        return;
    }
    if (!control_state.framebuffer_active) return;
    if (!started) {
        started = true;
        available = imu_start();
    }
    const uint32_t now = wake_now_ms();
    if (!available || now - sampled_at < interval) return;
    sampled_at = now;
    uint8_t vector[6];
    if (!imu_read(0, vector, sizeof(vector))) return;
    ++physical_imu_report.reads;
    int16_t axes[3];
    for (unsigned axis = 0; axis < 3; ++axis)
        axes[axis] = (int16_t)((uint16_t)vector[axis * 2 + 1] << 8 | vector[axis * 2]);
#ifdef PHYSICAL_IMU_HEAD_UP
    imu_track_pitch(connection, axes);
    if (now - logged_at < 1000u) return;
    logged_at = now;
#endif
    const unsigned i = physical_imu_report.count++ % IMU_SAMPLES;
    physical_imu_report.samples[i].seconds = now / 1000u;
    physical_imu_report.samples[i].x = axes[0];
    physical_imu_report.samples[i].y = axes[1];
    physical_imu_report.samples[i].z = axes[2];
}
#endif
