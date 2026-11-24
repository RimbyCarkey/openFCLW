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
};

struct CordioCryptoObservation {
    uint32_t random_completions;
    uint32_t random_received;
    uint32_t aes_verified;
};

volatile struct CordioCryptoObservation cordio_crypto_observation;
static hciSecCback_t security_callback;
static wsfHandlerId_t crypto_handler;
static uint8_t pending_random;
static uint8_t outstanding;
static uint8_t encrypt_parameters[32];
static bool pending_encrypt;
static bool failure;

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
    if (!message || message->event != AES_COMPLETE) return;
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
}

void cordio_crypto_init(void)
{
    SecInit();
    SecAesInit();
    crypto_handler = WsfOsSetNextHandler(receive_aes);
    SecRandInit();
}

bool cordio_crypto_poll(void)
{
    if (failure || outstanding) return !failure;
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
