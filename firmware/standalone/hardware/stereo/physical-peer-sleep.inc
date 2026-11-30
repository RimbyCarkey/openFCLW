/* GPIO2 is the peer UART RX pad. Keep it as a falling-edge input only
 * while sleeping, then restore its UART mux before accepting a request. */
#define SLEEP_PEER_PAD MMIO(0x40010008u)
#define SLEEP_PAD_KEY MMIO(0x40010400u)
#define SLEEP_GPIO_CLEAR MMIO(0x40010538u)
#define SLEEP_PEER_PIN (1u << 2)

volatile struct {
    uint32_t peer_gpio_deep_returns, last_peer_gpio_status, last_peer_gpio_ticks;
    uint32_t requests_sent, requests_received, requests_after_peer_gpio;
    uint32_t acks_received, acks_after_peer_gpio, timeouts;
} physical_peer_sleep_report;

static uint32_t sleep_peer_awake_until;
static uint32_t peer_request_started, peer_request_next;
static uint8_t peer_sequence, peer_pending, peer_received;
static bool peer_received_after_gpio;

static void sleep_peer_mux(uint32_t config)
{
    SLEEP_PAD_KEY = 0x73;
    SLEEP_PEER_PAD = config;
    SLEEP_PAD_KEY = 0;
}

static uint32_t sleep_peer_arm(void)
{
    uint32_t saved = SLEEP_PEER_PAD;
    SLEEP_GPIO_CLEAR = SLEEP_PEER_PIN;
    sleep_peer_mux((saved & ~0x3ffu) | 0x53u);
    SLEEP_GPIO_ENABLE |= SLEEP_PEER_PIN;
    return saved;
}

static void sleep_peer_disarm(uint32_t pad)
{
    SLEEP_GPIO_ENABLE &= ~SLEEP_PEER_PIN;
    SLEEP_GPIO_CLEAR = SLEEP_PEER_PIN;
    sleep_peer_mux(pad);
}

static void sleep_peer_note_wake(uint32_t now, uint32_t power, uint32_t elapsed)
{
    ++physical_peer_sleep_report.peer_gpio_deep_returns;
    physical_peer_sleep_report.last_peer_gpio_status = power;
    physical_peer_sleep_report.last_peer_gpio_ticks = elapsed;
    sleep_peer_awake_until = now + 300u;
}

static void sleep_peer_begin(uint32_t now)
{
    if (peer_pending) return;
    if (++peer_sequence == 0) ++peer_sequence;
    peer_pending = peer_sequence;
    peer_request_started = peer_request_next = now;
}

static void sleep_peer_send(uint32_t now)
{
    if (!peer_pending || (int32_t)(now - peer_request_next) < 0) return;
    if (now - peer_request_started >= 2400u) {
        ++physical_peer_sleep_report.timeouts;
        peer_pending = 0;
        (void)offer_wake(0, true);
        return;
    }
    if (input_peer_send(INPUT_PEER_SLEEP_WAKE, &peer_pending)) ++physical_peer_sleep_report.requests_sent;
    peer_request_next = now + 10u;
}

static bool sleep_peer_receive(const struct InputPeerRecord *record, uint32_t now)
{
    unsigned id = record->data[0];
    if (record->kind == INPUT_PEER_SLEEP_WAKE) {
        if (!id) return true;
        const bool fresh = peer_received != id;
        if (fresh) {
            peer_received = id;
            peer_received_after_gpio = (int32_t)(sleep_peer_awake_until - now) > 0;
            sleep_peer_awake_until = 0;
            ++physical_peer_sleep_report.requests_received;
            if (peer_received_after_gpio) ++physical_peer_sleep_report.requests_after_peer_gpio;
        }
        const uint8_t reply[] = {(uint8_t)id, peer_received_after_gpio};
        (void)input_peer_send(INPUT_PEER_SLEEP_ACK, reply);
        if (fresh) {
            ++physical_local_wake_report[1];
            (void)offer_wake(0, true);
        }
        return true;
    }
    if (record->kind == INPUT_PEER_SLEEP_ACK) {
        if (peer_pending && peer_pending == id) {
            ++physical_peer_sleep_report.acks_received;
            if (record->data[1] == 1) ++physical_peer_sleep_report.acks_after_peer_gpio;
            peer_pending = 0;
            (void)offer_wake(0, true);
        }
        return true;
    }
    return false;
}
