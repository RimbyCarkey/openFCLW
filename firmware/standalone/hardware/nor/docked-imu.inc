/* Run the connected driver's IOM4 startup and restore without BLE or display. */
#define MMIO(address) REG(address)
#define POWER_ENABLE REG(0x40021004u)
#define POWER_STATUS REG(0x40021008u)

static bool panel_wait(unsigned milliseconds)
{
    REG(0xe000e010u) = 0;
    REG(0xe000e014u) = 249999u;
    REG(0xe000e018u) = 0;
    REG(0xe000e010u) = 5;
    bool complete = true;
    while (milliseconds--) {
        unsigned wait = 400000;
        while (!(REG(0xe000e010u) & (1u << 16)) && --wait) {}
        if (!wait) {
            complete = false;
            break;
        }
    }
    REG(0xe000e010u) = 0;
    return complete;
}

#define OPENFCLW_DOCKED_IMU_PROBE
#include "../stereo/physical-imu.inc"

static void docked_imu_check(void)
{
    const bool ready = imu_start();
    for (unsigned i = 0; ready && i < 8; ++i) {
        uint8_t vector[6];
        if (!panel_wait(40) || !imu_read(0, vector, sizeof(vector))) break;
        ++physical_imu_report.reads;
        physical_imu_report.samples[i].x = (int16_t)(vector[0] | (uint16_t)vector[1] << 8);
        physical_imu_report.samples[i].y = (int16_t)(vector[2] | (uint16_t)vector[3] << 8);
        physical_imu_report.samples[i].z = (int16_t)(vector[4] | (uint16_t)vector[5] << 8);
        ++physical_imu_report.count;
    }
    if (physical_imu_report.stage >= 3) physical_imu_report.restored = imu_restore();
}
