#include "accessory-r1.h"
#include "ble-session.h"

/* R1 legacy glasses channel, in ATT byte order. */
#define R1_UUID(short_id) {0x1f, 0x9d, 0x32, 0xf7, 0xf1, 0x3a, 0x65, 0x8e, \
                           0x03, 0x45, 0x05, 0x4f, short_id, 0, 0xe8, 0xba}

static const uint8_t service_uuid[] = R1_UUID(0x01);
static const uint8_t write_uuid[] = R1_UUID(0x10);
static const uint8_t notify_uuid[] = R1_UUID(0x11);
static enum { IDLE, SERVICES, CHARACTERISTICS, DESCRIPTORS, SUBSCRIBING, AUTHENTICATING, READY, REJECTED } phase;
static uint16_t first, last, write_handle, notify_handle, descriptor_end;

static uint16_t word(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static bool equal(const uint8_t *a, const uint8_t *b, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        if (a[i] != b[i]) return false;
    return true;
}

static bool send_att(uint16_t handle, const uint8_t *att, uint8_t size)
{
    uint8_t packet[16];
    packet[0] = 2;
    packet[1] = handle;
    packet[2] = handle >> 8;
    packet[3] = size + 4;
    packet[4] = 0;
    packet[5] = size;
    packet[6] = 0;
    packet[7] = 4;
    packet[8] = 0;
    for (unsigned i = 0; i < size; ++i) packet[9 + i] = att[i];
    return transport_send(packet, size + 9u);
}

static bool discover(uint16_t link, uint8_t opcode, uint16_t start, uint16_t end, uint16_t uuid)
{
    const uint8_t request[] = {opcode, start, start >> 8, end, end >> 8, uuid, uuid >> 8};
    if (!start || end < start) {
        phase = REJECTED;
        return true;
    }
    return send_att(link, request, uuid ? sizeof(request) : 5);
}

void accessory_r1_reset(void)
{
    phase = IDLE;
    first = last = write_handle = notify_handle = descriptor_end = 0;
}

bool accessory_r1_start(uint16_t link)
{
    if (phase != IDLE) return true;
    phase = SERVICES;
    first = 1;
    return discover(link, 0x10, first, 0xffff, 0x2800);
}

static bool services(uint16_t link, const uint8_t *att, size_t size)
{
    if (size < 2 || att[0] != 0x11 || (att[1] != 6 && att[1] != 20)
        || size <= 2 || (size - 2) % att[1]) {
        phase = REJECTED;
        return true;
    }
    uint16_t cursor = first;
    for (size_t p = 2; p < size; p += att[1]) {
        uint16_t start = word(att + p), end = word(att + p + 2);
        if (start < cursor || end < start) break;
        if (att[1] == 20 && equal(att + p + 4, service_uuid, sizeof(service_uuid))) {
            first = start;
            last = descriptor_end = end;
            phase = CHARACTERISTICS;
            return discover(link, 8, first, last, 0x2803);
        }
        cursor = (uint16_t)(end + 1u);
        if (!cursor) break;
    }
    if (cursor > first) {
        first = cursor;
        return discover(link, 0x10, first, 0xffff, 0x2800);
    }
    phase = REJECTED;
    return true;
}

static bool scan_descriptors(uint16_t link)
{
    phase = DESCRIPTORS;
    first = notify_handle + 1;
    return discover(link, 4, first, descriptor_end, 0);
}

static bool characteristics(uint16_t link, const uint8_t *att, size_t size)
{
    if (size == 5 && att[0] == 1 && att[1] == 8 && att[4] == 0x0a && write_handle && notify_handle)
        return scan_descriptors(link);
    if (size <= 2 || att[0] != 9 || (att[1] != 7 && att[1] != 21) || (size - 2) % att[1]) {
        phase = REJECTED;
        return true;
    }
    uint16_t cursor = first;
    for (size_t p = 2; p < size; p += att[1]) {
        uint16_t declaration = word(att + p), value = word(att + p + 3);
        if (declaration < cursor || value <= declaration || value > last) break;
        if (notify_handle && declaration <= descriptor_end) descriptor_end = declaration - 1;
        if (att[1] == 21) {
            const uint8_t *uuid = att + p + 5;
            if ((att[p + 2] & 4) && equal(uuid, write_uuid, sizeof(write_uuid))) write_handle = value;
            if ((att[p + 2] & 0x10) && equal(uuid, notify_uuid, sizeof(notify_uuid))) notify_handle = value;
        }
        if (write_handle && notify_handle && descriptor_end < declaration) return scan_descriptors(link);
        if (value == last && write_handle && notify_handle) return scan_descriptors(link);
        cursor = (uint16_t)(value + 1u);
        if (!cursor) break;
    }
    if (cursor > first && cursor <= last) {
        first = cursor;
        return discover(link, 8, first, last, 0x2803);
    }
    phase = REJECTED;
    return true;
}

static bool descriptors(uint16_t link, const uint8_t *att, size_t size)
{
    if (size > 2 && att[0] == 5 && (att[1] == 1 || att[1] == 2)) {
        unsigned entry_size = att[1] == 1 ? 4 : 18;
        uint16_t cursor = first;
        if ((size - 2) % entry_size == 0) {
            for (size_t p = 2; p < size; p += entry_size) {
                uint16_t handle = word(att + p);
                if (handle < cursor || handle > descriptor_end) break;
                if (att[1] == 1 && word(att + p + 2) == 0x2902) {
                    const uint8_t subscribe[] = {0x12, handle, handle >> 8, 1, 0};
                    phase = SUBSCRIBING;
                    return send_att(link, subscribe, sizeof(subscribe));
                }
                cursor = (uint16_t)(handle + 1u);
                if (!cursor) break;
            }
            if (cursor > first && cursor <= descriptor_end) {
                first = cursor;
                return discover(link, 4, first, descriptor_end, 0);
            }
        }
    }
    phase = REJECTED;
    return true;
}

bool accessory_r1_att(uint16_t link, const uint8_t *att, size_t size, const uint8_t **report)
{
    if (!size) return true;
    if (att[0] == 0x1b) {
        if (size < 3 || word(att + 1) != notify_handle) return true;
        static const uint8_t accepted[] = {0, 9, 0x8b, 0};
        static const uint8_t rejected[] = {0, 1, 0x96, 0};
        static const uint8_t gesture[] = {0, 9, 0x61, 0};
        if (phase == AUTHENTICATING && size == 9 && equal(att + 3, accepted, sizeof(accepted))
            && att[7] <= 100) phase = READY;
        else if (phase == AUTHENTICATING && size == 7 && equal(att + 3, rejected, sizeof(rejected)))
            phase = REJECTED;
        else if (phase == READY && size == 14 && equal(att + 3, gesture, sizeof(gesture)))
            *report = att + 3;
        return true;
    }
    switch (phase) {
    case SERVICES: return services(link, att, size);
    case CHARACTERISTICS: return characteristics(link, att, size);
    case DESCRIPTORS: return descriptors(link, att, size);
    case SUBSCRIBING:
        if (att[0] == 0x13 && size == 1) {
            const uint8_t auth[] = {0x52, write_handle, write_handle >> 8, 0, 0x35, 0x88, 0};
            phase = AUTHENTICATING;
            return send_att(link, auth, sizeof(auth));
        }
        phase = REJECTED;
        break;
    default: break;
    }
    return true;
}
