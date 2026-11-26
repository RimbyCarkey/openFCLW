/* Use the resident Apollo system timer without changing its configuration. */
#define PANEL_TIMER_CONFIG REG(0x40008800u)
#define PANEL_TIMER_COUNTER REG(0x40008804u)
#define PANEL_TIMER_XTAL 0x103u
#define PANEL_TIMER_HZ 32768u

static uint32_t panel_clock_now(void)
{
    uint32_t first = PANEL_TIMER_COUNTER;
    uint32_t second = PANEL_TIMER_COUNTER;
    return first == second ? second : PANEL_TIMER_COUNTER;
}

#ifdef PHYSICAL_PANEL_XTAL_DELAYS
bool panel_crystal_delay(unsigned ms)
{
    if (PANEL_TIMER_CONFIG != PANEL_TIMER_XTAL) return false;
    /* Add one tick to cover a wait that starts just before a timer edge. */
    uint32_t ticks = (ms * PANEL_TIMER_HZ + 999u) / 1000u + 1u;
    uint32_t started = panel_clock_now(), previous = started;
    unsigned unchanged = 0;
    while (true) {
        uint32_t now = panel_clock_now();
        if (now - started >= ticks) return PANEL_TIMER_CONFIG == PANEL_TIMER_XTAL;
        unchanged = now == previous ? unchanged + 1u : 0;
        if (unchanged == 50000u) return false;
        previous = now;
    }
}
#endif
