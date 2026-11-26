/* One legacy advertising set. Broadcast only while the phone link owns the
 * original connectable advertisement, then restore it on link loss. */
enum LogPhase {
    LOG_IDLE, LOG_PARAMETERS, LOG_DATA, LOG_ENABLE, LOG_ACTIVE, LOG_UPDATE,
    LOG_DISABLE, LOG_RESTORE_PARAMETERS, LOG_RESTORE_DATA, LOG_FAILED,
};
static enum LogPhase log_phase;
static bool log_restore;
#ifdef PHYSICAL_PANEL_TIMING
extern volatile uint32_t panel_timing_ticks[5];
#define LOG_AD_BYTES 31
#define LOG_SIGNATURE 'F', 'C', 'P', 'N', 'L'
#else
static uint32_t log_tick;
#define LOG_SIGNATURE 'F', 'C', 'L', 'O', 'G'
#endif
#if defined(PHYSICAL_PANEL_TIMING)
/* Panel timing uses the entire manufacturer data payload. */
#elif defined(PHYSICAL_UNDOCK_TRACE)
void physical_undock_live(uint8_t record[7]);
#define LOG_AD_BYTES 31
#elif defined(PHYSICAL_POWER_STATUS)
#define LOG_AD_BYTES 24
#else
#define LOG_AD_BYTES 19
#endif
#ifdef PHYSICAL_POWER_STATUS
bool physical_read_power_status(uint8_t status[4]);
#endif
static uint8_t log_data[36] = {1, 8, 0x20, 32, LOG_AD_BYTES, LOG_AD_BYTES - 1, 0xff, 'E', 'R',
                               LOG_SIGNATURE, PHYSICAL_LOG_TRIAL, PHYSICAL_ROLE};
static const uint8_t log_parameters[] = {1, 6, 0x20, 15, 0x20, 3, 0x20, 3, 3, 1,
                                        0, 0, 0, 0, 0, 0, 0, 7, 0};
static const uint8_t log_disable[] = {1, 0x0a, 0x20, 1, 0};

static bool log_send(enum LogPhase phase, const uint8_t *command, size_t size)
{
    if (!transport_send(command, size)) {
        log_phase = LOG_FAILED;
        return false;
    }
    log_phase = phase;
    return true;
}

#ifndef PHYSICAL_PANEL_TIMING
static void log_u16(size_t offset, uint32_t value)
{
    log_data[offset] = (uint8_t)value;
    log_data[offset + 1] = (uint8_t)(value >> 8);
}

#endif

void physical_log_poll(uint32_t tick, bool connected, uint32_t error,
                       uint32_t links, uint32_t disconnects, uint32_t presents)
{
    if (!connected || !ble_notifications_enabled || log_restore
        || (log_phase != LOG_IDLE && log_phase != LOG_ACTIVE)) return;
#ifdef PHYSICAL_PANEL_TIMING
    (void)tick;
    (void)error;
    (void)links;
    (void)disconnects;
    (void)presents;
    if (log_phase != LOG_IDLE || !panel_timing_ticks[4]) return;
    for (unsigned i = 0; i < 5; ++i) {
        uint32_t ticks = panel_timing_ticks[i];
        for (unsigned byte = 0; byte < 4; ++byte)
            log_data[16 + 4 * i + byte] = (uint8_t)(ticks >> (8 * byte));
    }
#else
#ifdef PHYSICAL_UNDOCK_TRACE
    uint8_t transition[7];
    physical_undock_live(transition);
    /* Send VBUS changes immediately. Batch other controller state once per tick. */
    bool changed = transition[0] != log_data[29] || ((transition[1] ^ log_data[30]) & 0x71u);
    if (log_phase == LOG_ACTIVE && tick == log_tick && !changed) return;
    for (size_t i = 0; i < sizeof(transition); ++i) log_data[29 + i] = transition[i];
#else
    if (log_phase == LOG_ACTIVE && tick - log_tick < (tick >= PHYSICAL_RUN_TICKS - 4u ? 1u : 4u)) return;
#endif
    log_tick = tick;
    log_u16(16, tick);
    log_data[18] = (uint8_t)error;
    log_data[19] = (uint8_t)links;
    log_data[20] = (uint8_t)disconnects;
    log_u16(21, presents);
    log_data[23] = tick >= PHYSICAL_RUN_TICKS;
#ifdef PHYSICAL_POWER_STATUS
    log_data[24] = physical_read_power_status(log_data + 25);
    if (!log_data[24]) {
        for (size_t i = 25; i < 29; ++i) log_data[i] = 0;
    }
#endif
#endif
    if (log_phase == LOG_IDLE) {
        (void)log_send(LOG_PARAMETERS, log_parameters, sizeof(log_parameters));
    } else {
        (void)log_send(LOG_UPDATE, log_data, sizeof(log_data));
    }
}

bool physical_log_restart(void)
{
    ble_notifications_enabled = false;
    if (log_phase == LOG_IDLE) return ble_restart_advertising();
    log_restore = true;
    if (log_phase == LOG_ACTIVE || log_phase == LOG_FAILED) {
        return log_send(LOG_DISABLE, log_disable, sizeof(log_disable));
    }
    return true; /* Finish the outstanding command before restoring. */
}

bool physical_log_receive(const uint8_t *packet, size_t length)
{
    uint8_t opcode;
    switch (log_phase) {
    case LOG_PARAMETERS: case LOG_RESTORE_PARAMETERS: opcode = 6; break;
    case LOG_DATA: case LOG_UPDATE: case LOG_RESTORE_DATA: opcode = 8; break;
    case LOG_ENABLE: case LOG_DISABLE: opcode = 0x0a; break;
    default: return false;
    }
    if (length != 7 || packet[0] != 4 || packet[1] != 0x0e
        || packet[4] != opcode || packet[5] != 0x20) return false;

    if (log_phase == LOG_DISABLE) {
        (void)log_send(LOG_RESTORE_PARAMETERS, adv_parameters, sizeof(adv_parameters));
    } else if (log_phase == LOG_RESTORE_PARAMETERS && packet[6] == 0) {
        (void)log_send(LOG_RESTORE_DATA, adv_data, sizeof(adv_data));
    } else if (log_phase == LOG_RESTORE_DATA && packet[6] == 0) {
        log_restore = false;
        log_phase = LOG_IDLE;
        (void)ble_restart_advertising();
    } else if (log_phase == LOG_RESTORE_PARAMETERS || log_phase == LOG_RESTORE_DATA) {
        log_phase = LOG_FAILED;
    } else if (log_restore) {
        (void)log_send(LOG_DISABLE, log_disable, sizeof(log_disable));
    } else if (packet[6] != 0) {
        log_phase = LOG_FAILED;
    } else if (log_phase == LOG_PARAMETERS) {
        (void)log_send(LOG_DATA, log_data, sizeof(log_data));
    } else if (log_phase == LOG_DATA) {
        (void)log_send(LOG_ENABLE, adv_enable, sizeof(adv_enable));
    } else {
        log_phase = LOG_ACTIVE;
    }
    return true;
}
