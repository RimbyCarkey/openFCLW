/* Sample the PMIC's latched events without acknowledging or clearing them. */
bool physical_read_vbus_event(uint8_t *events, uint8_t *vbus);

enum {
    UNDOCK_PMIC_VALID = 1, UNDOCK_RADIO_READY = 2, UNDOCK_H4_BUFFERED = 4,
    UNDOCK_TRANSPORT_READY = 8, UNDOCK_REMOVAL_EDGE = 16, UNDOCK_VBUS_PRESENT = 32,
    UNDOCK_VBUS_FALL = 64,
};

struct UndockSnapshot {
    uint32_t tick, flags, vbus, events, handle, hci_packets, last_event, last_disconnect;
};

volatile struct {
    uint32_t magic, samples;
    struct UndockSnapshot last, first_removal;
} physical_undock_trace;
_Static_assert(sizeof(physical_undock_trace) == 72, "Unexpected undock readback layout");

static uint32_t last_undock_poll, last_hci_event, last_hci_disconnect;
static bool previous_valid;
static uint8_t previous_events, previous_vbus, removal_flags;

static void undock_record_hci_event(const uint8_t *packet, size_t length)
{
    if (length < 3 || packet[0] != 4) return;
    /* Advertising-data ACKs belong to the recorder itself. */
    if (length == 7 && packet[1] == 0x0e && packet[4] == 8 && packet[5] == 0x20) return;
    last_hci_event = packet[1];
    if (length == 7 && packet[1] == 5) {
        last_hci_disconnect = (uint32_t)packet[3] << 24 | (uint32_t)packet[6] << 16 | u16(packet + 4);
    }
}

static void undock_snapshot(volatile struct UndockSnapshot *sample, uint8_t flags,
                            uint8_t events, uint8_t vbus)
{
    sample->tick = cordio_tick;
    sample->flags = flags;
    sample->events = events;
    sample->vbus = vbus;
    sample->handle = transport_report.handle;
    sample->hci_packets = transport_report.interrupts;
    sample->last_event = last_hci_event;
    sample->last_disconnect = last_hci_disconnect;
}

static void undock_poll(void)
{
    if (cordio_tick - last_undock_poll < 4u) return;
    last_undock_poll = cordio_tick;
    uint8_t events = 0, vbus = 0, edges = 0, flags = 0;
    LOOP_EDGE(LOOP_VBUS, 0);
    const bool read = physical_read_vbus_event(&events, &vbus);
    LOOP_EDGE(LOOP_VBUS, 1);
    if (read) {
#ifdef PHYSICAL_LOOP_TRACE
        loop_vbus(vbus, events);
#endif
        flags = UNDOCK_PMIC_VALID | ((vbus & 1u) ? UNDOCK_VBUS_PRESENT : 0u);
        if (previous_valid) {
            if ((events & 2u) && !(previous_events & 2u)) edges |= UNDOCK_REMOVAL_EDGE;
            if (!(vbus & 1u) && (previous_vbus & 1u)) edges |= UNDOCK_VBUS_FALL;
        }
        previous_valid = true;
        previous_events = events;
        previous_vbus = vbus;
    }
    if (READY & RADIO_PIN) flags |= UNDOCK_RADIO_READY;
    if (h4_used) flags |= UNDOCK_H4_BUFFERED;
    if (transport_report.ready) flags |= UNDOCK_TRANSPORT_READY;
    if (edges && !removal_flags) {
        undock_snapshot(&physical_undock_trace.first_removal, flags | edges, events, vbus);
    }
    removal_flags |= edges;
    undock_snapshot(&physical_undock_trace.last, flags | removal_flags, events, vbus);
    ++physical_undock_trace.samples;
    physical_undock_trace.magic = 0x554e4431u;
}

void physical_undock_live(uint8_t record[7])
{
    volatile const struct UndockSnapshot *sample = &physical_undock_trace.last;
    record[0] = (uint8_t)sample->events;
    record[1] = (uint8_t)sample->flags;
    record[2] = (uint8_t)sample->handle;
    record[3] = (uint8_t)(sample->handle >> 8);
    record[4] = (uint8_t)sample->hci_packets;
    record[5] = (uint8_t)(sample->hci_packets >> 8);
    record[6] = (uint8_t)sample->last_event;
}
