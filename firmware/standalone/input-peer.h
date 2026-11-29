#ifndef FACECLAW_INPUT_PEER_H
#define FACECLAW_INPUT_PEER_H

#include <stdbool.h>
#include <stdint.h>

enum InputPeerKind {
    INPUT_PEER_RING = 3,
    INPUT_PEER_TOUCH = 4,
    INPUT_PEER_WAKE = 5,
};

struct InputPeerRecord {
    uint8_t kind;
    uint8_t data[11];
};

bool input_peer_start(void);
bool input_peer_send(uint8_t kind, const uint8_t *data);
bool input_peer_poll(struct InputPeerRecord *record);
void input_peer_clear(void);
#ifdef PHYSICAL_PEER_UART_PROBE
void input_peer_probe_read_pads(void);
#endif
#ifdef PHYSICAL_PEER_UART_PROBE_MUX
void input_peer_probe_mux_forward(bool right);
#endif
#ifdef PHYSICAL_PEER_UART_TRACE
void input_peer_trace_route(const struct InputPeerRecord *record, bool right, bool awake, bool accepted);
void input_peer_trace_notify(bool result);
#endif

#endif
