/* Observe the resident Apollo system timer without changing its configuration. */
#define PANEL_TIMER_CONFIG REG(0x40008800u)
#define PANEL_TIMER_COUNTER REG(0x40008804u)
#define PANEL_TIMER_XTAL 0x103u

static uint32_t panel_timing_started;
static bool panel_timing_active;
volatile uint32_t panel_timing_ticks[PANEL_TIMING_COUNT];

uint32_t panel_timing_now(void)
{
    uint32_t first = PANEL_TIMER_COUNTER;
    uint32_t second = PANEL_TIMER_COUNTER;
    return first == second ? second : PANEL_TIMER_COUNTER;
}

static void panel_timing_begin(void)
{
    panel_timing_active = !panel_timing_ticks[PANEL_TIMING_TOTAL] && PANEL_TIMER_CONFIG == PANEL_TIMER_XTAL;
    if (panel_timing_active) panel_timing_started = panel_timing_now();
}

void panel_timing_record(enum PanelTimingPhase phase, uint32_t started)
{
    if (panel_timing_active) panel_timing_ticks[phase] = panel_timing_now() - started;
}

static void panel_timing_finish(uint32_t frame_started)
{
    if (!panel_timing_active) return;
    panel_timing_record(PANEL_FRAME_COMMIT, frame_started);
    if (PANEL_TIMER_CONFIG == PANEL_TIMER_XTAL)
        panel_timing_ticks[PANEL_TIMING_TOTAL] = panel_timing_now() - panel_timing_started;
    panel_timing_active = false;
}
