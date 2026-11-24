#include "ble-pairing-probe.h"
#include "ble-session.h"
#include "session-controls.h"
#if defined(FACECLAW_CORDIO_PAIRING) && !defined(FACECLAW_CORDIO_SESSION)
#include "cordio-pairing.h"
#endif

/* Opt-in diagnostic. A live bond is the responsibility of the security
 * manager that replaces this probe. */
#ifndef FACECLAW_CORDIO_SESSION
static bool requested;
#endif

bool ble_pairing_probe_auth(const uint8_t *frame, size_t length)
{
    if ((length != 20 && length != 21) || frame[0] != 0xaa || frame[1] != 0x21
        || frame[3] != length - 8 || frame[4] != 1 || frame[5] != 1
        || frame[6] != 0x80 || frame[7] != 0) return false;

    const uint8_t *body = frame + 8;
    const uint8_t tail[] = {0x1a, 4, 8, 1, 0x10, 4};
    size_t tail_start = body[3] & 0x80 ? 5 : 4;
    if (length != 16 + tail_start || body[0] != 8 || body[1] != 4 || body[2] != 0x10
        || !body[3] || (tail_start == 5 && body[4] != 1)) return false;
    for (size_t i = 0; i < sizeof(tail); ++i) {
        if (body[tail_start + i] != tail[i]) return false;
    }
    return faceclaw_crc(body, length - 10)
        == (uint16_t)(frame[length - 2] | frame[length - 1] << 8);
}

#ifndef FACECLAW_CORDIO_SESSION
bool ble_pairing_probe_send(uint16_t handle, uint8_t opcode, uint8_t value)
{
    const uint8_t packet[] = {
        2, (uint8_t)handle, (uint8_t)(handle >> 8), 6, 0, 2, 0, BLE_SMP_CID, 0, opcode, value,
    };
    return transport_send(packet, sizeof(packet));
}

bool ble_pairing_probe_request(uint16_t handle)
{
    /* One exercise per temple boot. After the diagnostic rejection,
     * Android may reconnect before advancing to the other temple. */
    if (requested) return true;
    requested = true;
#ifdef FACECLAW_CORDIO_PAIRING
    return cordio_pairing_request(handle);
#else
    /* Bonding and LE Secure Connections. */
    return ble_pairing_probe_send(handle, 0x0b, 0x09);
#endif
}

bool ble_pairing_probe_smp(uint16_t handle, const uint8_t *message, size_t length)
{
    if (length != 7 || message[0] != 1) return true;
#ifdef FACECLAW_CORDIO_PAIRING
    cordio_pairing_finish(handle);
#endif
    /* Pairing Failed / Pairing Not Supported. The diagnostic stops before
     * key exchange and never acknowledges application authentication. */
    return ble_pairing_probe_send(handle, 5, 5);
}
#endif
