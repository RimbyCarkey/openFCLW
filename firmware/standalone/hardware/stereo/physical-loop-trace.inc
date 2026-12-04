/* Capture existing calls and valid VBUS changes without issuing bus commands. */
enum LoopStage {
    LOOP_NOT_STARTED, LOOP_TOP, LOOP_WATCHDOG, LOOP_VBUS, LOOP_LIVE_LOG,
    LOOP_AMBIENT, LOOP_IDLE, LOOP_HCI_READ, LOOP_HCI_DISPATCH, LOOP_STAGE_COUNT
};

enum { LOOP_VBUS_CAPACITY = 8 };

static volatile struct {
    uint32_t origin, active, last_stage, last_edge, last_at, vbus_count;
    uint32_t stages[LOOP_STAGE_COUNT][2];
    uint32_t vbus[LOOP_VBUS_CAPACITY][3];
} physical_loop_trace;

static void loop_edge(enum LoopStage stage, unsigned leaving)
{
    const uint32_t now = MMIO(0x40008804);
    if (!physical_loop_trace.active) {
        if (!physical_loop_trace.origin) physical_loop_trace.origin = now;
        if (now - physical_loop_trace.origin < 150u * 32768u) return;
        physical_loop_trace.active = 1;
    }
    physical_loop_trace.stages[stage][leaving] = now;
    physical_loop_trace.last_stage = stage;
    physical_loop_trace.last_edge = leaving;
    physical_loop_trace.last_at = now;
}

static void loop_vbus(uint8_t vbus, uint8_t events)
{
    if (!physical_loop_trace.active) return;
    const uint32_t state = vbus | (uint32_t)events << 8;
    const uint32_t count = physical_loop_trace.vbus_count;
    if (count && physical_loop_trace.vbus[(count - 1u) % LOOP_VBUS_CAPACITY][1] == state)
        return;
    const uint32_t slot = count % LOOP_VBUS_CAPACITY;
    physical_loop_trace.vbus[slot][0] = MMIO(0x40008804);
    physical_loop_trace.vbus[slot][1] = state;
    physical_loop_trace.vbus[slot][2] = transport_report.interrupts;
    physical_loop_trace.vbus_count = count + 1u;
}
