#include "cordio-pairing.h"
#include "ble-pairing-probe.h"
#include "ble-session.h"
#include "wsf_types.h"
#include "dm_api.h"
#include "smp_main.h"
#include "smpr_main.h"
#include "wsf_buf.h"
#include "wsf_heap.h"
#include "wsf_msg.h"
#include "pal_rtc.h"
#include "pal_sys.h"
#include <string.h>
#ifdef FACECLAW_CORDIO_SESSION
#include "cordio-session.h"
#endif

/* This profile exercises the upstream request action. The complete SMP
 * state machine is a subsequent integration. */
enum {
    PORT_START_TIMER = 1,
    PORT_PAIR_TIMER = 2,
};

struct CordioObservation {
    uint32_t timer_callbacks;
    uint32_t queued_requests;
    uint32_t sent_requests;
    uint32_t finished_requests;
    uint32_t pairing_timeouts;
};

volatile struct CordioObservation cordio_observation;
#ifdef FACECLAW_CORDIO_CRYPTO_PROBE
#ifdef FACECLAW_CORDIO_SESSION
static _Alignas(8) uint8_t pool[2304];
#else
static _Alignas(8) uint8_t pool[768];
#endif
#else
static _Alignas(8) uint8_t pool[512];
#endif
static uint32_t free_bytes;
static uint32_t last_tick;
static uint32_t interrupt_mask;
static wsfHandlerId_t handler;
static wsfTimer_t start_timer;
static wsfTimer_t pair_timer;
#ifndef FACECLAW_CORDIO_SESSION
static smpCcb_t connection;
static uint16_t active_handle;
#endif
static bool failure;

void *memset(void *destination, int value, size_t size)
{
    uint8_t *out = destination;
    for (size_t i = 0; i < size; ++i) out[i] = (uint8_t)value;
    return destination;
}

void *memcpy(void *destination, const void *source, size_t size)
{
    uint8_t *out = destination;
    const uint8_t *in = source;
    for (size_t i = 0; i < size; ++i) out[i] = in[i];
    return destination;
}

int memcmp(const void *first, const void *second, size_t size)
{
    const uint8_t *left = first, *right = second;
    for (size_t i = 0; i < size; ++i) {
        if (left[i] != right[i]) return (int)left[i] - (int)right[i];
    }
    return 0;
}

void __aeabi_memcpy(void *destination, const void *source, size_t size)
{
    memcpy(destination, source, size);
}

void PalEnterCs(void)
{
    __asm volatile("mrs %0, primask\n\tcpsid i" : "=r"(interrupt_mask) :: "memory");
}

void PalExitCs(void)
{
    __asm volatile("msr primask, %0" :: "r"(interrupt_mask) : "memory");
}

uint32_t PalRtcCounterGet(void)
{
    /* This port drives WsfTimerUpdate from SysTick and never enters WSF sleep. */
    return 0;
}

void PalSysAssertTrap(void)
{
    failure = true;
    __asm volatile("udf #0");
}

uint32_t WsfHeapCountAvailable(void)
{
    return free_bytes;
}

void *WsfHeapGetFreeStartAddress(void)
{
    return pool + sizeof(pool) - free_bytes;
}

void WsfHeapAlloc(uint32_t size)
{
    size = (size + 3) & ~3u;
    if (size > free_bytes) PalSysAssertTrap();
    free_bytes -= size;
}

#ifndef FACECLAW_CORDIO_SESSION
void SmpDmMsgSend(smpDmMsg_t *message)
{
    ++cordio_observation.queued_requests;
    WsfMsgSend(handler, message);
}

void *smpMsgAlloc(uint16_t size)
{
    void *message = WsfMsgDataAlloc(size, 0);
    if (!message) failure = true;
    return message;
}

void smpSendPkt(smpCcb_t *state, uint8_t *packet)
{
    (void)state;
    const uint8_t *smp = packet + L2C_PAYLOAD_START;
    if (active_handle && ble_pairing_probe_send(active_handle, smp[0], smp[1])) {
        ++cordio_observation.sent_requests;
    } else {
        failure = true;
    }
    WsfMsgFree(packet);
}

void smpStartRspTimer(smpCcb_t *state)
{
    (void)state;
    WsfTimerStartSec(&pair_timer, 30);
}
#endif

static void dispatch(wsfEventMask_t events, wsfMsgHdr_t *message)
{
    (void)events;
    if (!message) return;
    if (message == &start_timer.msg) {
        ++cordio_observation.timer_callbacks;
#ifndef FACECLAW_CORDIO_SESSION
    } else if (message == &pair_timer.msg) {
        ++cordio_observation.pairing_timeouts;
        active_handle = 0;
    } else if (message->event == SMP_MSG_API_SECURITY_REQ) {
        smprActSendSecurityReq(&connection, (smpMsg_t *)message);
#endif
    }
}

bool cordio_pairing_init(void)
{
#ifdef FACECLAW_CORDIO_CRYPTO_PROBE
#ifdef FACECLAW_CORDIO_SESSION
    wsfBufPoolDesc_t buffers[] = {{32, 8}, {64, 5}, {128, 5}, {224, 4}};
#else
    wsfBufPoolDesc_t buffers[] = {{32, 4}, {64, 2}, {128, 2}};
#endif
#else
    wsfBufPoolDesc_t buffers[] = {{32, 4}, {64, 2}};
#endif
    free_bytes = sizeof(pool);
    WsfOsInit();
    WsfTimerInit();
    if (!WsfBufInit(sizeof(buffers) / sizeof(buffers[0]), buffers)) return false;
    handler = WsfOsSetNextHandler(dispatch);
    start_timer.handlerId = handler;
    start_timer.msg.event = PORT_START_TIMER;
    pair_timer.handlerId = handler;
    pair_timer.msg.event = PORT_PAIR_TIMER;
    WsfTimerStartMs(&start_timer, 20);
#ifdef FACECLAW_CORDIO_SESSION
    cordio_session_init();
#endif
    return true;
}

bool cordio_pairing_poll(uint32_t ticks)
{
    uint32_t elapsed = ticks - last_tick;
    while (elapsed) {
        const uint16_t step = elapsed > UINT16_MAX ? UINT16_MAX : (uint16_t)elapsed;
        WsfTimerUpdate(step);
        elapsed -= step;
    }
    last_tick = ticks;
    wsfOsDispatcher();
    return !failure;
}

#ifndef FACECLAW_CORDIO_SESSION
bool cordio_pairing_request(uint16_t handle)
{
    active_handle = handle;
    const uint32_t previous = cordio_observation.queued_requests;
    DmSecSlaveReq(1, 0x09);
    return cordio_observation.queued_requests != previous;
}

void cordio_pairing_finish(uint16_t handle)
{
    if (handle != active_handle) return;
    WsfTimerStop(&pair_timer);
    active_handle = 0;
    ++cordio_observation.finished_requests;
}
#endif
