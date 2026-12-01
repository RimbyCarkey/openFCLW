/* Connected, worn RAM trial. The pitch axis is selected after the pose probe. */
static bool imu_worn;
static int32_t imu_level[3];
static unsigned imu_baseline_count, imu_pitch_votes;
static bool imu_head_raised;

static void imu_track_pitch(uint16_t connection, const int16_t vector[3])
{
    if (!imu_worn) {
        imu_baseline_count = imu_pitch_votes = 0;
        imu_head_raised = false;
        return;
    }
    int32_t delta = ((int32_t)vector[PHYSICAL_IMU_AXIS] - imu_level[PHYSICAL_IMU_AXIS]) * PHYSICAL_IMU_SIGN;
    // The configured full-scale may differ between boards. Scale the threshold
    // to the measured neutral gravity vector rather than assuming counts/g.
    uint64_t gravity_sq = 0;
    for (unsigned i = 0; i < 3; ++i)
        gravity_sq += (int64_t)imu_level[i] * imu_level[i];
    const uint64_t delta_sq = (int64_t)delta * delta;

    if (imu_head_raised) {
        if (delta <= 0 || delta_sq * 64u <= gravity_sq) {
            imu_head_raised = false;
            ++physical_imu_report.head_down;
            (void)ble_notify_head_motion(connection, 7);
        }
        return;
    }

    if (!app_suspended) {
        imu_pitch_votes = 0;
        for (unsigned i = 0; i < 3; ++i) {
            if (imu_baseline_count == 0) imu_level[i] = vector[i];
            else imu_level[i] += ((int32_t)vector[i] - imu_level[i]) / 4;
        }
        if (imu_baseline_count < 8) ++imu_baseline_count;
        return;
    }
    if (imu_baseline_count < 8 || gravity_sq == 0 || delta <= 0 || delta_sq * 16u < gravity_sq) {
        imu_pitch_votes = 0;
        return;
    }
    if (++imu_pitch_votes < 4) return;
    imu_head_raised = true;
    imu_pitch_votes = 0;
    ++physical_imu_report.head_up;
    if (control_state.wake_active) (void)offer_wake(connection, false);
    else (void)ble_notify_head_motion(connection, 6);
}
