/* Poll from the transport loop. Only a presented, visible scene is eligible. */
#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
static uint8_t live_level = 35;

static void physical_ambient_reset_level(void)
{
    live_level = 35;
}
#elif defined(PHYSICAL_AMBIENT_INDOOR_CURVE) && defined(PHYSICAL_AWAKE_TOUCH)
static uint8_t live_level = 62; // Indoor gain while waiting for the first valid sample.
#elif defined(PHYSICAL_AMBIENT_REFERENCE_CURVE)
static uint8_t live_level = 35;
#else
static uint8_t live_level = AMBIENT_LOW;
#endif
static uint8_t live_sequence;
static uint32_t live_sampled_at;
static bool live_peer_ready, live_sensor_saved, live_sensor_active;
#ifdef PHYSICAL_AWAKE_TOUCH
static bool live_frame_active;
static uint32_t live_first_frame_at, live_retry_at;
static unsigned live_prepare_misses;
#endif

#ifdef FACECLAW_DAILY_ALS_TELEMETRY
bool physical_ambient_telemetry(uint32_t *centilux, uint8_t *level, uint8_t *target)
{
    if (!active || !ambient_scene_gain || !live_sensor_active || !ambient_telemetry_valid
            || panel_clock_now() - ambient_telemetry_tick > 2u * PANEL_TIMER_HZ) return false;
    *centilux = ambient_telemetry_centilux;
    *level = live_level;
    *target = ambient_telemetry_target;
    return true;
}
#endif

static uint16_t physical_ambient_pixel_gain(uint16_t gain)
{
#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
    return gain;
#else
#ifdef PHYSICAL_AMBIENT_REFERENCE_CURVE
    const uint32_t scale = ambient_reference_gain(live_level);
#else
    const uint32_t scale = live_level == AMBIENT_HIGH ? 1024u : 272u;
#endif
    return (gain * scale + 512u) / 1024u;
#endif
}

static void live_restore_sensor(void)
{
    if (!live_sensor_saved) return;
    uint16_t restored;
    const uint16_t original = physical_ambient_display_report.original_config & 0xfe1fu;
    if (als_write_config(original) && als_read_register(1, &restored)
        && (restored & 0xfe1fu) == original) {
        physical_ambient_display_report.restored_config = restored;
        live_sensor_saved = live_sensor_active = false;
    } else {
        physical_ambient_display_report.fault = 5;
    }
}

static bool live_start_sensor(void)
{
    ambient_bus_start();
    uint16_t maker, device, original, active_config;
    if (!panel_wait(8) || !als_read_register(0x7e, &maker) || !als_read_register(0x7f, &device))
        return false;
    physical_ambient_display_report.identity = (uint32_t)maker << 16 | device;
    if (maker != 0x5449u || device != 0x3001u || !als_read_register(1, &original)) return false;
    physical_ambient_display_report.original_config = original;
    physical_ambient_display_report.restored_config = 0;
    live_sensor_saved = true;
    const uint16_t desired = (original & 0x001fu) | 0xc600u;
    live_sensor_active = als_write_config(desired) && als_read_register(1, &active_config)
        && (active_config & 0xfe1fu) == desired;
    return live_sensor_active;
}

static bool live_receive_prepare(const struct InputPeerRecord *request)
{
    const uint8_t target = request->data[1];
#if defined(PHYSICAL_AMBIENT_INDOOR_CURVE)
    if (target != 35 && (target < 50 || target > 100)) return false;
#elif defined(PHYSICAL_AMBIENT_REFERENCE_CURVE)
    if (target != 35 && target != 50 && target != 70 && target != 100) return false;
#else
    if (target != AMBIENT_LOW && target != AMBIENT_HIGH) return false;
#endif
    if (!schedule_from_left(request->data[0], target)) {
        panel_discard_staged();
        physical_ambient_display_report.fault = 8;
        return false;
    }
    live_level = target;
    return true;
}

static void live_note_commit(void)
{
    ++physical_ambient_display_report.peer_packets;
    ++panel_report.frames;
    physical_visible_checksum = panel_payload_signature;
}

#ifdef PHYSICAL_AWAKE_TOUCH
void physical_ambient_live_receive(const struct InputPeerRecord *request)
{
    if (live_peer_ready && active && ambient_scene_gain && !physical_ambient_display_report.fault
        && PANEL_TIMER_CONFIG == PANEL_TIMER_XTAL && live_receive_prepare(request)) live_note_commit();
}
#endif

void physical_ambient_live_poll(bool eligible)
{
    const bool right = PHYSICAL_ROLE == 82;
    if (!(eligible && active && ambient_scene_gain)) {
#ifdef PHYSICAL_AWAKE_TOUCH
        live_frame_active = false;
        live_prepare_misses = 0;
#endif
        live_restore_sensor();
#ifdef FACECLAW_DAILY_ALS_TELEMETRY
        ambient_telemetry_valid = false;
#endif
        return;
    }
    if (physical_ambient_display_report.fault || PANEL_TIMER_CONFIG != PANEL_TIMER_XTAL) return;
    if (!live_peer_ready) {
        physical_ambient_display_report.marker = 0x414d0000u | PHYSICAL_AMBIENT_DISPLAY;
#ifdef PHYSICAL_AWAKE_TOUCH
        live_peer_ready = true; // The transport already initialized the shared UART.
#else
        live_peer_ready = input_peer_start(right);
#endif
        if (!live_peer_ready) {
            physical_ambient_display_report.fault = 1;
            return;
        }
    }

    uint8_t target = live_level;
    if (right) {
        const uint32_t now = panel_clock_now();
#ifdef PHYSICAL_AWAKE_TOUCH
        if (!live_frame_active) {
            live_frame_active = true;
            live_first_frame_at = now;
            live_retry_at = now;
        }
        // The phone can present right before left. Wait for the initial
        // stereo transfer before asking the left temple to stage a frame.
        if (now - live_first_frame_at < PANEL_TIMER_HZ || before_tick(live_retry_at)) return;
#endif
        if (now - live_sampled_at < PANEL_TIMER_HZ / 4u) return;
        live_sampled_at = now;
        if (!live_sensor_active && !live_start_sensor()) {
            physical_ambient_display_report.fault = 2;
            live_restore_sensor();
            return;
        }
        if (!ambient_sample(&target)) return;
#ifdef PHYSICAL_PANEL_LUMINANCE_PROBE
        target = 100;
#endif
        if (target == live_level) return;
#ifdef PHYSICAL_AMBIENT_INDOOR_CURVE
        const int delta = (int)target - (int)live_level;
        const bool intermediate = (target > 50 && target < 70) || (target > 70 && target < 100);
        if (intermediate && delta > -5 && delta < 5) return;
#endif
#ifdef PHYSICAL_AWAKE_TOUCH
        bool missing_peer = false;
        bool *prepare_timeout = &missing_peer;
#else
        bool *prepare_timeout = 0;
#endif
        if (!schedule_from_right(++live_sequence, target, prepare_timeout)) {
            (void)input_peer_send(INPUT_PEER_AMBIENT_CANCEL, &live_sequence);
            panel_discard_staged();
#ifdef PHYSICAL_AWAKE_TOUCH
            // No commit was armed. Retry after the left can service UART.
            if (missing_peer && ++live_prepare_misses < 3) {
                live_retry_at = panel_clock_now() + PANEL_TIMER_HZ;
                return;
            }
#endif
            physical_ambient_display_report.fault = 7;
            return;
        }
#ifdef PHYSICAL_AWAKE_TOUCH
        live_prepare_misses = 0;
#endif
    } else {
#ifdef PHYSICAL_AWAKE_TOUCH
        return; // Transport dispatches PREPARE without consuming touch records.
#else
        struct InputPeerRecord request;
        if (!input_peer_poll(&request) || request.kind != INPUT_PEER_AMBIENT_PREPARE
            || !live_receive_prepare(&request)) return;
        live_note_commit();
        return;
#endif
    }

    live_level = target;
    live_note_commit();
}
