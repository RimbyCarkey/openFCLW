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

#ifdef PHYSICAL_IDLE_TRACE
enum IdleStage {
    IDLE_NOT_STARTED, IDLE_READY_CHECK, IDLE_READY_TRACE, IDLE_TOUCH_PEER,
    IDLE_WAKE_FALLBACK, IDLE_PAIRING, IDLE_CRYPTO, IDLE_SESSION, IDLE_LEASE,
    IDLE_BLANK, IDLE_SCENE, IDLE_STAGE_COUNT
};

static volatile struct {
    uint32_t last_stage, last_edge, last_at, ready_sample_high, h4_buffered;
    uint32_t idle_iteration, marked_iteration;
    uint32_t stages[IDLE_STAGE_COUNT][2];
} physical_idle_trace;
#endif

static void loop_edge(enum LoopStage stage, unsigned leaving)
{
    const uint32_t now = MMIO(0x40008804);
    if (!physical_loop_trace.active) {
        if (!physical_loop_trace.origin) physical_loop_trace.origin = now;
        if (now - physical_loop_trace.origin < 150u * 32768u) return;
        physical_loop_trace.active = 1;
    }
#ifdef PHYSICAL_IDLE_TRACE
    if (stage == LOOP_IDLE && !leaving) ++physical_idle_trace.idle_iteration;
#endif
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

#ifdef PHYSICAL_IDLE_TRACE
static void idle_edge(enum IdleStage stage, unsigned leaving)
{
    if (!physical_loop_trace.active) return;
    const uint32_t now = MMIO(0x40008804);
    physical_idle_trace.stages[stage][leaving] = now;
    physical_idle_trace.last_stage = stage;
    physical_idle_trace.last_edge = leaving;
    physical_idle_trace.last_at = now;
    physical_idle_trace.marked_iteration = physical_idle_trace.idle_iteration;
}

static bool idle_check(void)
{
    idle_edge(IDLE_READY_CHECK, 0);
    const bool ready = (READY & RADIO_PIN) != 0;
    const bool buffered = h4_used != 0;
    if (physical_loop_trace.active) {
        physical_idle_trace.ready_sample_high = ready;
        physical_idle_trace.h4_buffered = buffered;
    }
    idle_edge(IDLE_READY_CHECK, 1);
    return !ready && !buffered;
}

static bool idle_result(enum IdleStage stage, bool result)
{
    idle_edge(stage, 1);
    return result;
}

#define IDLE_EDGE(stage, edge) idle_edge(stage, edge)
#define IDLE_CHECK() idle_check()
#define IDLE_CALL(stage, call) (idle_edge(stage, 0), idle_result(stage, (call)))
#endif
