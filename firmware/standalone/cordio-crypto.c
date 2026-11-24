#include "cordio-crypto.h"
#include "ble-session.h"
#include "wsf_types.h"
#include "hci_api.h"
#include "sec_api.h"
#include "sec_main.h"
#include "wsf_os.h"
#include <string.h>

enum {
    LE_ENCRYPT = 0x17,
    LE_RAND = 0x18,
    AES_COMPLETE = 1,
    CMAC_COMPLETE = 2,
};

struct CordioCryptoObservation {
    uint32_t random_completions;
    uint32_t random_received;
    uint32_t aes_verified;
    uint32_t cmac_verified;
    uint32_t p256_verified;
};

volatile struct CordioCryptoObservation cordio_crypto_observation;
static hciSecCback_t security_callback;
static wsfHandlerId_t crypto_handler;
static uint8_t pending_random;
static uint8_t outstanding;
static uint8_t encrypt_parameters[32];
static bool pending_encrypt;
static bool failure;

bool cordio_p256_check(void);

void HciSecRegister(hciSecCback_t callback)
{
    security_callback = callback;
}

void HciLeRandCmd(void)
{
    if (pending_random == UINT8_MAX) {
        failure = true;
    } else {
        ++pending_random;
    }
}

void HciLeEncryptCmd(uint8_t *key, uint8_t *data)
{
    if (pending_encrypt || outstanding == LE_ENCRYPT) {
        failure = true;
        return;
    }
    memcpy(encrypt_parameters, key, 16);
    memcpy(encrypt_parameters + 16, data, 16);
    pending_encrypt = true;
}

static void receive_aes(wsfEventMask_t events, wsfMsgHdr_t *message)
{
    (void)events;
    if (!message) return;
    if (message->event == CMAC_COMPLETE) {
        static const uint8_t cmac_expected[16] = {
            0x07, 0x0a, 0x16, 0xb4, 0x6b, 0x4d, 0x41, 0x44,
            0xf7, 0x9b, 0xdd, 0x9d, 0xd0, 0x4a, 0x28, 0x7c,
        };
        const secCmacMsg_t *reply = (const secCmacMsg_t *)message;
        if (memcmp(reply->pCiphertext, cmac_expected, sizeof(cmac_expected))) {
            failure = true;
        } else {
            ++cordio_crypto_observation.cmac_verified;
        }
        return;
    }
    if (message->event != AES_COMPLETE) return;
    const uint8_t expected[] = {
        0x5a, 0xc5, 0xb4, 0x70, 0x80, 0xb7, 0xcd, 0xd8,
        0x30, 0x04, 0x7b, 0x6a, 0xd8, 0xe0, 0xc4, 0x69,
    };
    const secAes_t *reply = (secAes_t *)message;
    for (size_t i = 0; i < sizeof(expected); ++i) {
        if (reply->pCiphertext[i] != expected[i]) {
            failure = true;
            return;
        }
    }
    ++cordio_crypto_observation.aes_verified;
    static const uint8_t cmac_key[16] = {
        0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6, 0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c,
    };
    static uint8_t cmac_message[16] = {
        0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
    };
    if (!SecCmac(cmac_key, cmac_message, sizeof(cmac_message), crypto_handler, 0, CMAC_COMPLETE)) failure = true;
}

void cordio_crypto_init(void)
{
    SecInit();
    SecAesInit();
    SecCmacInit();
    crypto_handler = WsfOsSetNextHandler(receive_aes);
    SecRandInit();
}

bool cordio_crypto_poll(void)
{
    if (failure || outstanding) return !failure;
    if (!cordio_crypto_observation.p256_verified) {
        if (!cordio_p256_check()) return false;
        cordio_crypto_observation.p256_verified = 1;
    }
    if (pending_random) {
        const uint8_t command[] = {1, LE_RAND, 0x20, 0};
        --pending_random;
        outstanding = LE_RAND;
        return transport_send(command, sizeof(command));
    }
    if (pending_encrypt) {
        uint8_t command[36];
        command[0] = 1;
        command[1] = LE_ENCRYPT;
        command[2] = 0x20;
        command[3] = sizeof(encrypt_parameters);
        memcpy(command + 4, encrypt_parameters, sizeof(encrypt_parameters));
        pending_encrypt = false;
        outstanding = LE_ENCRYPT;
        return transport_send(command, sizeof(command));
    }
    if (!cordio_crypto_observation.random_received) {
        uint8_t random[HCI_RAND_LEN];
        SecRand(random, sizeof(random));
        uint8_t combined = 0;
        for (size_t i = 0; i < sizeof(random); ++i) combined |= random[i];
        if (!combined) return false;
        cordio_crypto_observation.random_received = 1;
        /* FIPS 197 AES-128 example, encoded in HCI little-endian order. */
        uint8_t key[16], plaintext[16];
        for (size_t i = 0; i < 16; ++i) {
            key[i] = (uint8_t)(15 - i);
            plaintext[i] = (uint8_t)((15 - i) * 0x11u);
        }
        if (SecAes(key, plaintext, crypto_handler, 0, AES_COMPLETE) == SEC_TOKEN_INVALID) return false;
    }
    return !failure;
}

bool cordio_crypto_event(const uint8_t *packet, size_t size)
{
    if (size < 7 || packet[0] != 4 || packet[1] != 0x0e || packet[5] != 0x20
        || (packet[4] != LE_RAND && packet[4] != LE_ENCRYPT)) return false;
    size_t required = packet[4] == LE_RAND ? HCI_RAND_LEN : HCI_ENCRYPT_DATA_LEN;
    if (packet[6] || !packet[3] || packet[4] != outstanding || packet[2] != size - 3
        || size != 7 + required) {
        failure = true;
        return true;
    }
    hciEvt_t event;
    event.hdr.status = 0;
    if (outstanding == LE_RAND) {
        event.hdr.event = HCI_LE_RAND_CMD_CMPL_CBACK_EVT;
        memcpy(event.leRandCmdCmpl.randNum, packet + 7, required);
        ++cordio_crypto_observation.random_completions;
    } else {
        event.hdr.event = HCI_LE_ENCRYPT_CMD_CMPL_CBACK_EVT;
        memcpy(event.leEncryptCmdCmpl.data, packet + 7, required);
    }
    outstanding = 0;
    security_callback(&event);
    return true;
}

bool cordio_crypto_ready(void)
{
    return !failure && cordio_crypto_observation.cmac_verified && !pending_random && !outstanding && !pending_encrypt;
}
