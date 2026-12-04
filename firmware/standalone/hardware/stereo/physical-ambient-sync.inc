/* Bench-only transaction. Stage both frames before exchanging clock timestamps. */
enum {
    AMBIENT_PREPARE_WINDOW = PANEL_TIMER_HZ / 5u,
    AMBIENT_CLOCK_WINDOW = PANEL_TIMER_HZ / 100u,
    AMBIENT_COMMIT_LEAD = PANEL_TIMER_HZ / 32u,
    AMBIENT_ARM_GUARD = PANEL_TIMER_HZ / 128u,
};

struct AmbientSyncEvent {
    uint32_t sequence, level, deadline, issued, completed;
    uint32_t offset_low, offset_high, offset_used;
};

volatile struct {
    uint32_t count;
    struct AmbientSyncEvent events[AMBIENT_EVENTS];
} physical_ambient_sync_report;

static bool before_tick(uint32_t deadline)
{
    return (int32_t)(deadline - panel_clock_now()) > 0;
}

static uint32_t clock_word(const uint8_t *data)
{
    return (uint32_t)data[0] | (uint32_t)data[1] << 8 |
           (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
}

static void put_clock_word(uint8_t *data, uint32_t tick)
{
    for (unsigned i = 0; i < 4; ++i) data[i] = tick >> (8u * i);
}

#if defined(PHYSICAL_AMBIENT_LIVE) && defined(PHYSICAL_AWAKE_TOUCH)
#define AMBIENT_POLL_PEER input_peer_poll_ambient
#else
#define AMBIENT_POLL_PEER input_peer_poll
#endif

static bool wait_peer(uint8_t kind, uint8_t sequence, uint32_t deadline,
                      struct InputPeerRecord *record)
{
    while (before_tick(deadline)) {
        if (!AMBIENT_POLL_PEER(record) || record->data[0] != sequence) continue;
        if (record->kind == INPUT_PEER_AMBIENT_CANCEL) return false;
        if (record->kind == kind) return true;
    }
    return false;
}

#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
volatile uint32_t physical_ambient_luminance_readbacks[AMBIENT_EVENTS];

#ifdef PHYSICAL_OPENCFW_PANEL_MAX_LUMINANCE
#include "opencfw-panel-brightness.h"
_Static_assert(PHYSICAL_OPENCFW_PANEL_MAX_LUMINANCE <= PANEL_REV45_LUMINANCE_CEILING,
               "openCFW luminance must stay within the Rev 45 ceiling");
#else
static uint16_t ambient_panel_luminance(uint8_t level)
{
    /* Preserve the indoor lux thresholds. The upper endpoint is provisional. */
    return PANEL_LUMINANCE_LOW + ((level - 35u) * (PANEL_LUMINANCE_HIGH - PANEL_LUMINANCE_LOW) + 32u) / 65u;
}
#endif
#endif

static bool scheduled_commit(struct AmbientSyncEvent *event, bool right)
{
    struct InputPeerRecord record;
    while (before_tick(event->deadline)) {
        if (!right && AMBIENT_POLL_PEER(&record) &&
            record.kind == INPUT_PEER_AMBIENT_CANCEL && record.data[0] == event->sequence)
            return false;
    }
    event->issued = panel_clock_now();
#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
#ifdef PHYSICAL_OPENCFW_PANEL_MAX_LUMINANCE
    const struct AmbientPanelOutput output = opencfw_panel_output(event->level, PHYSICAL_OPENCFW_PANEL_MAX_LUMINANCE);
    if (!panel_commit_brightness(output.luminance, output.current)) return false;
#else
    if (!panel_commit_luminance(ambient_panel_luminance(event->level))) return false;
#endif
#else
    if (!panel_commit_staged()) return false;
#endif
    event->completed = panel_clock_now();
    // The ordinary report keeps the output signature and the committed brightness.
    ambient_record_commit(event->level, event->completed);
    const unsigned index = physical_ambient_sync_report.count++;
    if (index < AMBIENT_EVENTS) {
        physical_ambient_sync_report.events[index] = *event;
#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
        physical_ambient_luminance_readbacks[index] = panel_wait(1) ? panel_read_luminance() : 0;
#endif
    }
    return true;
}

static bool schedule_from_right(uint8_t sequence, uint8_t level, bool *missing_peer)
{
    const uint8_t prepare[] = {sequence, level};
    struct InputPeerRecord reply;
    const uint32_t ready_by = panel_clock_now() + AMBIENT_PREPARE_WINDOW;
    if (!input_peer_send(INPUT_PEER_AMBIENT_PREPARE, prepare) ||
        !stage_front_gain(ambient_gain(level))) return false;
    if (!wait_peer(INPUT_PEER_AMBIENT_READY, sequence, ready_by, &reply)) {
        if (missing_peer) *missing_peer = true;
        return false;
    }

    // Use equal UART record lengths and measure each update on fresh clocks.
    const uint8_t request[9] = {sequence};
    const uint32_t t1 = panel_clock_now();
    if (!input_peer_send(INPUT_PEER_AMBIENT_CLOCK, request) ||
        !wait_peer(INPUT_PEER_AMBIENT_CLOCK_REPLY, sequence, t1 + AMBIENT_CLOCK_WINDOW, &reply))
        return false;
    const uint32_t t4 = panel_clock_now();
    const uint32_t t2 = clock_word(reply.data + 1), t3 = clock_word(reply.data + 5);
    // Nonnegative transit time brackets the left-minus-right counter offset.
    const uint32_t low = t3 - t4, high = t2 - t1;
    const uint32_t width = high - low;
    if (width > AMBIENT_CLOCK_WINDOW) return false;

    const uint32_t offset = low + width / 2u;
    struct AmbientSyncEvent event = {
        .sequence = sequence, .level = level, .deadline = panel_clock_now() + AMBIENT_COMMIT_LEAD,
        .offset_low = low, .offset_high = high, .offset_used = offset,
    };
    uint8_t arm[5] = {sequence};
    put_clock_word(arm + 1, event.deadline + offset);
    if (!input_peer_send(INPUT_PEER_AMBIENT_ARM, arm) ||
        !wait_peer(INPUT_PEER_AMBIENT_ARMED, sequence, event.deadline - AMBIENT_ARM_GUARD, &reply))
        return false;
    return scheduled_commit(&event, true);
}

static bool schedule_from_left(uint8_t sequence, uint8_t level)
{
    const uint32_t ready_by = panel_clock_now() + AMBIENT_PREPARE_WINDOW;
    struct InputPeerRecord request;
    if (!stage_front_gain(ambient_gain(level)) ||
        !input_peer_send(INPUT_PEER_AMBIENT_READY, &sequence) ||
        !wait_peer(INPUT_PEER_AMBIENT_CLOCK, sequence, ready_by, &request)) return false;
    const uint32_t t2 = panel_clock_now();
    uint8_t reply[9] = {sequence};
    put_clock_word(reply + 1, t2);
    put_clock_word(reply + 5, panel_clock_now());
    if (!input_peer_send(INPUT_PEER_AMBIENT_CLOCK_REPLY, reply) ||
        !wait_peer(INPUT_PEER_AMBIENT_ARM, sequence, ready_by, &request)) return false;

    struct AmbientSyncEvent event = {
        .sequence = sequence, .level = level, .deadline = clock_word(request.data + 1),
    };
    const int32_t lead = (int32_t)(event.deadline - panel_clock_now());
    if (lead < AMBIENT_ARM_GUARD || lead > AMBIENT_COMMIT_LEAD + AMBIENT_CLOCK_WINDOW ||
        !input_peer_send(INPUT_PEER_AMBIENT_ARMED, &sequence)) return false;
    return scheduled_commit(&event, false);
}

#ifndef PHYSICAL_AMBIENT_LIVE
static void ambient_sync_loop(bool right, uint32_t started)
{
    uint32_t sampled_at = started, watchdog_at = started;
    uint8_t current = AMBIENT_LOW, sequence = 0;
    while (panel_clock_now() - started < 60u * PANEL_TIMER_HZ) {
        const uint32_t now = panel_clock_now();
        if (PANEL_TIMER_CONFIG != PANEL_TIMER_XTAL) {
            physical_ambient_display_report.fault = 1;
            break;
        }
        if (now - watchdog_at >= PANEL_TIMER_HZ / 8u) {
            physical_watchdog_poll();
            watchdog_at = now;
        }

        uint8_t target = current;
        if (right) {
            if (now - sampled_at < PANEL_TIMER_HZ / 4u) continue;
            sampled_at = now;
            if (!ambient_sample(&target)) break;
            if (target == current) continue;
            if (!schedule_from_right(++sequence, target, 0)) {
                (void)input_peer_send(INPUT_PEER_AMBIENT_CANCEL, &sequence);
                physical_ambient_display_report.fault = 7;
                break;
            }
        } else {
            struct InputPeerRecord request;
            if (!input_peer_poll(&request) || request.kind != INPUT_PEER_AMBIENT_PREPARE)
                continue;
            target = request.data[1];
            if (target == current || (target != AMBIENT_LOW && target != AMBIENT_HIGH))
                continue;
            if (!schedule_from_left(request.data[0], target)) {
                physical_ambient_display_report.fault = 8;
                break;
            }
        }
        ++physical_ambient_display_report.peer_packets;
        current = target;
    }
    panel_discard_staged();
}
#endif
