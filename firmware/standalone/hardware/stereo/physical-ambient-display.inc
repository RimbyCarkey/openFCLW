/* RAM-only docked comparison. Thresholds fit the uncalibrated monitor stimulus. */
#include "../power/ambient-bus.h"
#include "input-peer.h"
#ifdef PHYSICAL_AMBIENT_REFERENCE_CURVE
#include "ambient-reference-curve.h"
#endif

enum { AMBIENT_LOW = 1, AMBIENT_HIGH, AMBIENT_EVENTS = 12 };

volatile struct {
    uint32_t marker, fault, identity, samples, min_centilux, max_centilux;
    uint32_t peer_packets, commits, original_config, restored_config;
    struct { uint32_t tick, level, signature, relay_ticks; } events[AMBIENT_EVENTS];
} physical_ambient_display_report;

static uint16_t ambient_gain(uint8_t level)
{
#ifdef PHYSICAL_AMBIENT_PANEL_LUMINANCE
    (void)level;
    return ambient_scene_gain;
#else
#ifdef PHYSICAL_AMBIENT_REFERENCE_CURVE
    uint32_t gain = ambient_reference_gain(level);
#else
    uint32_t gain = level == AMBIENT_HIGH ? 1024u : 272u;
#endif
#ifdef PHYSICAL_AMBIENT_LIVE
    gain = (gain * ambient_scene_gain + 512u) / 1024u;
#endif
    return gain;
#endif
}

static void ambient_record_commit(uint8_t level, uint32_t tick)
{
    const unsigned index = physical_ambient_display_report.commits++;
    if (index < AMBIENT_EVENTS) {
        physical_ambient_display_report.events[index].tick = tick;
        physical_ambient_display_report.events[index].level = level;
        physical_ambient_display_report.events[index].signature = panel_payload_signature;
    }
}

#ifndef PHYSICAL_AMBIENT_LIVE
static bool ambient_commit(uint8_t level)
{
    if (!panel_present_gain(front, ambient_gain(level))) return false;
    ambient_record_commit(level, panel_clock_now());
    return true;
}
#endif

#ifdef FACECLAW_DAILY_ALS_TELEMETRY
static uint32_t ambient_telemetry_centilux, ambient_telemetry_tick;
static bool ambient_telemetry_valid;
static uint8_t ambient_telemetry_target;
#endif

static bool ambient_sample(uint8_t *target)
{
    uint16_t status, value;
    if (!als_read_register(1, &status) ||
        ((status & 0x80u) && !als_read_register(0, &value))) {
        physical_ambient_display_report.fault = 4;
        return false;
    }
    if (status & 0x80u) {
        const uint32_t centilux = (uint32_t)(value & 0xfffu) << (value >> 12);
        if (!physical_ambient_display_report.samples ||
            centilux < physical_ambient_display_report.min_centilux)
            physical_ambient_display_report.min_centilux = centilux;
        if (centilux > physical_ambient_display_report.max_centilux)
            physical_ambient_display_report.max_centilux = centilux;
        ++physical_ambient_display_report.samples;
#if defined(PHYSICAL_AMBIENT_INDOOR_CURVE)
        *target = ambient_indoor_percent(centilux);
#elif defined(PHYSICAL_AMBIENT_REFERENCE_CURVE)
        *target = ambient_reference_percent(centilux);
#else
        if (centilux >= 12u) *target = AMBIENT_HIGH;
        if (centilux <= 4u) *target = AMBIENT_LOW;
#endif
#ifdef FACECLAW_DAILY_ALS_TELEMETRY
        ambient_telemetry_centilux = centilux;
        ambient_telemetry_tick = panel_clock_now();
        ambient_telemetry_target = *target;
        ambient_telemetry_valid = true;
#endif
    }
    return true;
}

#ifdef PHYSICAL_AMBIENT_SYNC
#include "physical-ambient-sync.inc"
#endif

#ifdef PHYSICAL_AMBIENT_LIVE
#include "physical-ambient-live.inc"
#else
void physical_ambient_display_run(bool right)
{
    volatile uint32_t *fault = &physical_ambient_display_report.fault;
    physical_ambient_display_report.marker = 0x414d0000u | PHYSICAL_AMBIENT_DISPLAY;
    *fault = 1;
    if (!input_peer_start(right) || PANEL_TIMER_CONFIG != PANEL_TIMER_XTAL) return;
    uint16_t original = 0;
    bool attempted_config = false;
    if (right) {
        *fault = 2;
        ambient_bus_start();
        uint16_t maker, device, active_config;
        if (!panel_wait(8) || !als_read_register(0x7e, &maker) || !als_read_register(0x7f, &device))
            return;
        physical_ambient_display_report.identity = (uint32_t)maker << 16 | device;
        if (maker != 0x5449u || device != 0x3001u || !als_read_register(1, &original)) return;
        physical_ambient_display_report.original_config = original;
        attempted_config = true;
        const uint16_t desired = (original & 0x001fu) | 0xc600u;
        if (!als_write_config(desired) || !als_read_register(1, &active_config)
            || (active_config & 0xfe1fu) != desired) goto cleanup;
    }

    for (unsigned y = 64; y < 160; ++y)
        for (unsigned x = 100; x < 300; ++x) front[y * WIDTH + x] = 160;
    *fault = 3;
    if (!enable_panel() || !ambient_commit(AMBIENT_LOW)) goto cleanup;
    const uint32_t started = panel_clock_now();
    *fault = 0;
#ifdef PHYSICAL_AMBIENT_SYNC
    ambient_sync_loop(right, started);
#else
    uint8_t current = AMBIENT_LOW;
    uint32_t sampled_at = started, watchdog_at = started;
    uint32_t relay_started = 0;
    bool awaiting_ack = false;
    while (true) {
        const uint32_t now = panel_clock_now();
        if (now - started >= 60u * PANEL_TIMER_HZ) break;
        if (PANEL_TIMER_CONFIG != PANEL_TIMER_XTAL) {
            *fault = 1;
            break;
        }
        if (now - watchdog_at >= PANEL_TIMER_HZ / 8u) {
            physical_watchdog_poll();
            watchdog_at = now;
        }

        struct InputPeerRecord record;
        const bool received = input_peer_poll(&record);
        if (right && awaiting_ack && received && record.kind == INPUT_PEER_AMBIENT_ACK
            && record.data[0] == current) {
            const unsigned index = physical_ambient_display_report.commits - 1u;
            if (index < AMBIENT_EVENTS)
                physical_ambient_display_report.events[index].relay_ticks = panel_clock_now() - relay_started;
            awaiting_ack = false;
        }

        uint8_t target = current;
        if (right && now - sampled_at >= PANEL_TIMER_HZ / 4u) {
            sampled_at = now;
            if (!ambient_sample(&target)) break;

            /* Repeat the current decision so a temple that boots later can join. */
            if (target != current) {
                relay_started = panel_clock_now();
                awaiting_ack = true;
            }
            if (input_peer_send(INPUT_PEER_AMBIENT, &target))
                ++physical_ambient_display_report.peer_packets;
        } else if (!right && received && record.kind == INPUT_PEER_AMBIENT
                   && (record.data[0] == AMBIENT_LOW || record.data[0] == AMBIENT_HIGH)) {
            target = record.data[0];
            ++physical_ambient_display_report.peer_packets;
        }
        if (target != current) {
            if (!ambient_commit(target)) {
                *fault = 3;
                break;
            }
            current = target;
            if (!right && !input_peer_send(INPUT_PEER_AMBIENT_ACK, &current)) {
                *fault = 6;
                break;
            }
        }
    }

#endif

cleanup:
    physical_display_stop();
    if (attempted_config) {
        uint16_t restored;
        if (als_write_config(original & 0xfe1fu) && als_read_register(1, &restored)
            && (restored & 0xfe1fu) == (original & 0xfe1fu))
            physical_ambient_display_report.restored_config = restored;
        else
            *fault = 5;
    }
    while (true) {
        physical_watchdog_poll();
        if (!panel_wait(100)) return;
    }
}
#endif
