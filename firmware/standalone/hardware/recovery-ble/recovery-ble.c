#include "recovery-ble.h"
#include "sha256.h"
#include "uECC.h"
#include "recovery-public-key.inc"
#ifdef FACECLAW_BLE_PERSISTENT_OTA
#include "slots.h"
#endif

enum {
    HEADER_BYTES = 12, SIGNATURE_BYTES = 64, IMAGE_LIMIT = 65536,
    SERVICE = 0x40, CHARACTERISTIC = 0x41, VALUE = 0x42, IDLE_TICKS = 12,
};
enum RecoveryStatus { IDLE, RECEIVING, VERIFIED, REJECTED, INTERRUPTED, INSTALLED };

/* Recovery boots never initialize the panel. Use its qualified SRAM region. */
static uint8_t staging[HEADER_BYTES + IMAGE_LIMIT + SIGNATURE_BYTES]
    __attribute__((section(".display"), aligned(16)));
static uint32_t total, activity, now;
#ifdef FACECLAW_BLE_PERSISTENT_OTA
static bool verified_for_install;
#endif
volatile struct {
    uint32_t state, received, verified, rejected, interrupted, last_image_bytes;
} physical_recovery_ble_report;

static uint16_t u16(const uint8_t *b) { return (uint16_t)(b[0] | b[1] << 8); }
static uint32_t u32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static void clear_transfer(enum RecoveryStatus state)
{
    for (uint32_t i = 0; i < physical_recovery_ble_report.received; ++i) staging[i] = 0;
    physical_recovery_ble_report.received = 0;
    physical_recovery_ble_report.state = state;
    total = 0;
#ifdef FACECLAW_BLE_PERSISTENT_OTA
    verified_for_install = false;
#endif
}

void recovery_ble_disconnect(void)
{
    if (total) {
        ++physical_recovery_ble_report.interrupted;
        clear_transfer(INTERRUPTED);
    }
}

void recovery_ble_poll(uint32_t ticks)
{
    now = ticks;
    if (total && now - activity >= IDLE_TICKS) recovery_ble_disconnect();
}

static bool command(const uint8_t *data, size_t length)
{
    if (!length) return false;
    switch (data[0]) {
    case 1: /* Begin with the total package length. */
        if (length != 5 || total) return false;
        const uint32_t proposed = u32(data + 1);
        if (proposed < HEADER_BYTES + SIGNATURE_BYTES + 8 || proposed > sizeof(staging)) return false;
        total = proposed;
        activity = now;
        physical_recovery_ble_report.state = RECEIVING;
        return true;
    case 2: { /* Acknowledged, strictly consecutive chunks. */
        const uint32_t received = physical_recovery_ble_report.received;
        if (length <= 5 || !total || u32(data + 1) != received || length - 5 > total - received) return false;
        for (size_t i = 5; i < length; ++i) staging[received + i - 5] = data[i];
        physical_recovery_ble_report.received += (uint32_t)(length - 5);
        activity = now;
        return true;
    }
    case 3: {
        if (length != 1 || !total || physical_recovery_ble_report.received != total) return false;
#ifdef FACECLAW_BLE_PERSISTENT_OTA
        if (verified_for_install) return false;
#endif
        const uint32_t image_bytes = total - HEADER_BYTES - SIGNATURE_BYTES;
        uint8_t digest[32];
        recovery_sha256(staging, HEADER_BYTES + image_bytes, digest);
        if (u32(staging) != 0x3155464fu || staging[4] != PHYSICAL_ROLE
            || staging[5] || staging[6] || staging[7] || u32(staging + 8) != image_bytes
            || !uECC_verify(recovery_public_key, digest, staging + HEADER_BYTES + image_bytes)) {
            clear_transfer(REJECTED);
            ++physical_recovery_ble_report.rejected;
            return false;
        }
        physical_recovery_ble_report.last_image_bytes = image_bytes;
        ++physical_recovery_ble_report.verified;
#ifdef FACECLAW_BLE_PERSISTENT_OTA
        verified_for_install = true;
        activity = now;
        physical_recovery_ble_report.state = VERIFIED;
#else
        clear_transfer(VERIFIED);
#endif
        return true;
    }
    case 4:
        if (length != 1) return false;
        recovery_ble_disconnect();
        return true;
#ifdef FACECLAW_BLE_PERSISTENT_OTA
    case 5: /* Deliberate installation after a separate signature check. */
        if (length != 1 || !verified_for_install) return false;
        if (!ota_install_verified(staging + HEADER_BYTES, total - HEADER_BYTES - SIGNATURE_BYTES)) {
            clear_transfer(REJECTED);
            ++physical_recovery_ble_report.rejected;
            return false;
        }
        clear_transfer(INSTALLED);
        return true;
#endif
    default:
        return false;
    }
}

extern bool transport_send(const uint8_t *packet, size_t length);

static bool reply(uint16_t link, const uint8_t *payload, size_t length)
{
    uint8_t packet[32] = {
        2, (uint8_t)link, (uint8_t)(link >> 8), (uint8_t)(length + 4), 0,
        (uint8_t)length, 0, 4, 0,
    };
    for (size_t i = 0; i < length; ++i) packet[9 + i] = payload[i];
    return transport_send(packet, length + 9);
}

/* Recovery service 73746964-0429-49a0-9305-20ee2f520010, value ending 0011. */
#define RECOVERY_UUID(end) end, 0, 0x52, 0x2f, 0xee, 0x20, 5, 0x93, 0xa0, 0x49, 0x29, 4, 0x64, 0x69, 0x74, 0x73

bool recovery_ble_att(uint16_t link, const uint8_t *att, size_t length)
{
    if (!length) return true;
    const uint8_t op = att[0];
    const uint16_t first = length >= 3 ? u16(att + 1) : 0;
    const uint16_t last = length >= 5 ? u16(att + 3) : 0;
    uint8_t error = 0x06;
    if (op == 2 && length == 3 && first >= 23) {
        static const uint8_t mtu[] = {3, 128, 0};
        return reply(link, mtu, sizeof(mtu));
    }
    if ((op == 0x10 || op == 0x08) && length == 7) {
        const uint16_t type = u16(att + 5);
        if (op == 0x10 && type == 0x2800 && first && first <= SERVICE && last >= SERVICE) {
            static const uint8_t group[] = {0x11, 20, SERVICE, 0, VALUE, 0, RECOVERY_UUID(0x10)};
            return reply(link, group, sizeof(group));
        }
        if (op == 0x08 && type == 0x2803 && first && first <= CHARACTERISTIC && last >= CHARACTERISTIC) {
            static const uint8_t characteristic[] = {9, 21, CHARACTERISTIC, 0, 0x0a, VALUE, 0, RECOVERY_UUID(0x11)};
            return reply(link, characteristic, sizeof(characteristic));
        }
        error = 0x0a;
    } else if (op == 4 && length == 5) {
        error = 0x0a;
    } else if (op == 0x0a && length == 3 && first == VALUE) {
        const uint32_t received = physical_recovery_ble_report.received;
        const uint8_t status[] = {0x0b, 1, (uint8_t)physical_recovery_ble_report.state,
                                  received, received >> 8, received >> 16, received >> 24};
        return reply(link, status, sizeof(status));
    } else if (op == 0x12 && length > 3 && length <= 128 && first == VALUE) {
        if (command(att + 3, length - 3)) {
            static const uint8_t written[] = {0x13};
            return reply(link, written, sizeof(written));
        }
        error = 0x80;
    }
    if (op & 0x40) return true; /* Commands are never used to mutate recovery state. */
    const uint8_t rejected[] = {1, op, (uint8_t)first, (uint8_t)(first >> 8), error};
    return reply(link, rejected, sizeof(rejected));
}
