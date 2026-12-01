/* Connected, worn RAM trial using the right temple's calibrated mounting. */
static bool imu_worn, imu_was_suspended, imu_woke_this_sleep, imu_head_raised;
static int32_t imu_level_pitch, imu_level_roll;
static unsigned imu_baseline_count, imu_pitch_votes;

static void imu_reset_pitch(void)
{
    imu_baseline_count = imu_pitch_votes = 0;
    imu_was_suspended = imu_woke_this_sleep = imu_head_raised = false;
}

static void imu_track_pitch(uint16_t connection, const int16_t vector[3])
{
    if (!imu_worn) {
        imu_reset_pitch();
        return;
    }
    if (app_suspended != imu_was_suspended) {
        imu_pitch_votes = 0;
        if (app_suspended) imu_woke_this_sleep = imu_head_raised = false;
        imu_was_suspended = app_suspended;
    }

    // Projections onto the level gravity vector, the direction of increasing
    // pitch, and their cross product, rounded from the worn pose benchmark.
    const int32_t x = vector[0], y = vector[1], z = vector[2];
    const int32_t vertical = -41 * x + 91 * y + 4 * z;
    const int32_t forward = -88 * x - 40 * y + 25 * z;
    const int32_t lateral = 24 * x + 7 * y + 97 * z;
    if (vertical <= 0 || forward > 2 * vertical || forward < -2 * vertical
        || lateral > 2 * vertical || lateral < -2 * vertical) {
        imu_pitch_votes = 0;
        return;
    }

    // Angles are represented as tangents scaled by 256. Require roughly
    // 14 degrees above level, 9 degrees of lift, and limited sideways motion.
    const int32_t pitch = forward * 256 / vertical;
    const int32_t roll = lateral * 256 / vertical;
    if (imu_head_raised && pitch <= 38) {
        imu_head_raised = false;
        ++physical_imu_report.head_down;
        (void)ble_notify_head_motion(connection, 7);
    }

    if (!app_suspended) {
        if (imu_baseline_count == 0) {
            imu_level_pitch = pitch;
            imu_level_roll = roll;
        } else {
            imu_level_pitch += (pitch - imu_level_pitch) / 4;
            imu_level_roll += (roll - imu_level_roll) / 4;
        }
        if (imu_baseline_count < 8) ++imu_baseline_count;
        return;
    }
    const int32_t lift = pitch - imu_level_pitch;
    const int32_t roll_change = roll - imu_level_roll;
    if (imu_woke_this_sleep || imu_baseline_count < 8 || pitch < 64 || lift < 40
        || roll_change > lift || roll_change < -lift) {
        imu_pitch_votes = 0;
        return;
    }
    if (++imu_pitch_votes < 4) return;
    imu_woke_this_sleep = imu_head_raised = true;
    imu_pitch_votes = 0;
    ++physical_imu_report.head_up;
#ifdef PHYSICAL_CONNECTED_SLEEP
    physical_connected_sleep_report.at_head_up = physical_connected_sleep_report.core_returns;
#endif
    if (control_state.wake_active) (void)offer_wake(connection, false);
    else (void)ble_notify_head_motion(connection, 6);
}
