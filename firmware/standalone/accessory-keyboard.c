#include "accessory-keyboard.h"
#include "accessory-link.h"
#include "accessory-keyboard-core.h"
#include "ble-session.h"
#include "session-controls.h"
#include <string.h>

static kb_state bridge __attribute__((section(".staging"), aligned(8)));
static bool initialized;
static uint32_t clock_ms;
static uint32_t scan_until;
static uint8_t request_opcode;
static bool wire_ok = true;

enum { CONNECTION_ID = 1 };

static uint32_t kb_now(void) { return clock_ms; }
static void kb_kick(kb_state *s) { (void)s; }
static int kb_scan_available(void) { return accessory_available(); }

static void kb_scan_start(void)
{
    scan_until = clock_ms + 5000;
    wire_ok &= accessory_keyboard_scan();
}

static int kb_can_connect(uint8_t type, const uint8_t *address)
{
    (void)address;
    if (type > 1) return KB_BAD_REQUEST;
    return accessory_available() ? KB_OK : KB_BUSY;
}

static uint8_t kb_open(uint8_t type, const uint8_t *address)
{
    return accessory_keyboard_connect(type, address) ? CONNECTION_ID : 0;
}

static void kb_close(uint8_t conn) { (void)conn; wire_ok &= accessory_keyboard_close(); }
static int kb_pair(uint8_t conn) { (void)conn; return accessory_keyboard_pair() ? KB_OK : KB_BUSY; }
static void kb_auth(uint8_t conn, const uint8_t *passkey) { (void)conn; (void)passkey; }
static void kb_compare(uint8_t conn, uint8_t accept) { (void)conn; (void)accept; }
static void kb_master_dm(kb_hdr *message) { (void)message; }
static int kb_master_security(kb_hdr *message) { (void)message; return 1; }

static void kb_ind_confirm(uint8_t conn)
{
    (void)conn;
    const uint8_t confirm[] = {0x1e};
    wire_ok &= accessory_send_att((uint16_t)accessory_handle, confirm, sizeof(confirm));
}

static void emit_att(uint8_t event, uint8_t status, uint16_t handle, const uint8_t *data, uint16_t size)
{
    kb_att message = {.hdr = {CONNECTION_ID, event, status}, .handle = handle, .value = data, .len = size};
    kb_event(&bridge, &message.hdr);
}

static int kb_request(uint8_t conn, uint8_t op, uint16_t handle, uint16_t argument,
                      const uint8_t *data, uint16_t size)
{
    (void)conn;
    uint8_t request[23];
    uint8_t length = 3;
    bool write_command = op == KB_WRITE && (argument & 0xffu);
    if (op == KB_FIND) {
        request[0] = 0x04;
        length = 5;
    } else if (op == KB_READ) {
        request[0] = argument ? 0x0c : 0x0a;
        if (argument) length = 5;
    } else {
        request[0] = write_command ? 0x52 : 0x12;
        kb_copy(request + 3, data, size);
        length += size;
    }
    kb_w16(request + 1, handle);
    if (op == KB_FIND || (op == KB_READ && argument)) kb_w16(request + 3, argument);
    if (!accessory_send_att((uint16_t)accessory_handle, request, length)) return 0;
    request_opcode = request[0];
    if (write_command) {
        request_opcode = 0;
        emit_att(10, 0, handle, NULL, 0);
    }
    return 1;
}

bool keyboard_control_frame(const uint8_t *frame, size_t length)
{
    if (length < 25 || length > 97 || frame[0] != 0xaa || frame[1] != 0x21
        || frame[3] != length - 8 || frame[4] != 1 || frame[5] != 1
        || frame[6] != 9 || frame[8] != 8 || frame[9] != 1 || frame[10] != 16 || frame[11] != 0
        || frame[12] != 0x92 || frame[13] != 8 || frame[14] != length - 17
        || kb_u16(frame + length - 2) != faceclaw_crc(frame + 8, length - 10)) return false;
    kb_control(&bridge, frame + 15, frame[14]);
    return true;
}

bool keyboard_poll(uint16_t phone, uint32_t now)
{
    clock_ms = now;
    if (!initialized) {
        memset(&bridge, 0, sizeof(bridge));
        initialized = true;
    }
    if (!phone) return wire_ok;
    if (bridge.scanning && (int32_t)(now - scan_until) >= 0) {
        wire_ok &= accessory_keyboard_stop_scan();
    }
    kb_poll(&bridge);
    if (bridge.tail != bridge.head) {
        const kb_record *record = &bridge.queue[bridge.tail % KB_SLOTS];
        bool sent = ble_notify_keyboard(phone, record->data, record->len);
        ++bridge.tail;
        wire_ok &= sent;
    }
    return wire_ok;
}

void keyboard_phone_disconnected(void)
{
    bridge.enabled = 0;
    kb_disconnect(&bridge);
    bridge.tail = bridge.head;
}

void keyboard_scan_event(uint8_t event, uint8_t status)
{
    kb_hdr message = {0, event, status};
    kb_event(&bridge, &message);
}

void keyboard_advertisement(const uint8_t *report)
{
    kb_advert message = {.hdr = {0, 0x26, 0}, .addr_type = report[1], .type = report[0],
                        .data = report + 9, .len = report[8], .rssi = (int8_t)report[9 + report[8]]};
    kb_copy(message.addr, report + 2, 6);
    kb_event(&bridge, &message.hdr);
}

void keyboard_connection_event(uint8_t event, uint8_t status)
{
    if (event == 0x28) request_opcode = 0;
    kb_hdr message = {CONNECTION_ID, event, status};
    kb_event(&bridge, &message);
}

bool keyboard_receive_att(const uint8_t *att, size_t size)
{
    if (att[0] == 0x1b || att[0] == 0x1d) {
        if (size >= 3) emit_att(att[0] == 0x1b ? 13 : 14, 0, kb_u16(att + 1), att + 3, (uint16_t)(size - 3));
        return true;
    }
    if (!bridge.pending_event || !request_opcode) return true;
    uint8_t status = 0;
    if (att[0] == 0x01) {
        if (size != 5 || att[1] != request_opcode) return true;
        status = att[4];
        size = 1;
    } else if (att[0] != request_opcode + 1u) {
        return true;
    }
    request_opcode = 0;
    emit_att(bridge.pending_event, status, bridge.pending_handle, att + 1, (uint16_t)(size - 1));
    return true;
}
