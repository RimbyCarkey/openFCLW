#ifndef FACECLAW_INPUT_PEER_H
#define FACECLAW_INPUT_PEER_H

#include <stdbool.h>
#include <stdint.h>

enum InputPeerKind {
    INPUT_PEER_RING = 3,
    INPUT_PEER_TOUCH = 4,
    INPUT_PEER_WAKE = 5,
#ifdef PHYSICAL_AMBIENT_DISPLAY
    INPUT_PEER_AMBIENT = 8,
    INPUT_PEER_AMBIENT_ACK = 9,
#ifdef PHYSICAL_AMBIENT_SYNC
    INPUT_PEER_AMBIENT_PREPARE = 10,
    INPUT_PEER_AMBIENT_READY = 11,
    INPUT_PEER_AMBIENT_CLOCK = 12,
    INPUT_PEER_AMBIENT_CLOCK_REPLY = 13,
    INPUT_PEER_AMBIENT_ARM = 14,
    INPUT_PEER_AMBIENT_ARMED = 15,
    INPUT_PEER_AMBIENT_CANCEL = 16,
#endif
#endif
#ifdef PHYSICAL_TOUCH_LOCAL_PEER_SLEEP
    INPUT_PEER_SLEEP_WAKE = 6,
    INPUT_PEER_SLEEP_ACK = 7,
#endif
};

struct InputPeerRecord {
    uint8_t kind;
    uint8_t data[11];
};

bool input_peer_start(bool right);
#ifdef PHYSICAL_TOUCH_LOCAL_SYSTEM_SLEEP
void input_peer_resume(void);
#endif
bool input_peer_send(uint8_t kind, const uint8_t *data);
bool input_peer_poll(struct InputPeerRecord *record);
#if defined(PHYSICAL_AMBIENT_LIVE) && defined(PHYSICAL_AWAKE_TOUCH)
bool input_peer_poll_ambient(struct InputPeerRecord *record);
#endif
void input_peer_clear(void);
#ifdef PHYSICAL_PEER_UART_TRACE
void input_peer_trace_route(const struct InputPeerRecord *record, bool right, bool awake, bool accepted);
void input_peer_trace_notify(bool result);
#endif

#endif
