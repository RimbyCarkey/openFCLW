#include "cordio-bond-fixture.h"
#include "session-controls.h"
#include <string.h>

/* This address is supplied by the Renode profile. It is not a G2 storage address. */
#define FIXTURE_ADDRESS UINT32_C(0x27000000)
#define VALID_TAG UINT32_C(0x31444e42)

enum { LTK = 0, IRK = 16, PEER_TYPE = 32, PEER = 33, RECORD_SIZE = 39 };
static uint8_t bond[RECORD_SIZE];
static bool valid;
static volatile uint32_t *const tag = (volatile uint32_t *)FIXTURE_ADDRESS;
static volatile uint32_t *const crc = (volatile uint32_t *)(FIXTURE_ADDRESS + 4);
static volatile uint8_t *const record = (volatile uint8_t *)(FIXTURE_ADDRESS + 8);

bool cordio_bond_load(void)
{
    if (*tag != VALID_TAG) return false;
    for (size_t i = 0; i < sizeof(bond); ++i) bond[i] = record[i];
    valid = bond[PEER_TYPE] <= 1 && *crc == faceclaw_crc(bond, sizeof(bond));
    return valid;
}

void cordio_bond_write(const uint8_t *ltk, const uint8_t *irk, uint8_t type, const uint8_t *address)
{
    if (type > 1) return;
    memcpy(bond + LTK, ltk, 16);
    memcpy(bond + IRK, irk, 16);
    bond[PEER_TYPE] = type;
    memcpy(bond + PEER, address, 6);
    *tag = 0;
    for (size_t i = 0; i < sizeof(bond); ++i) record[i] = bond[i];
    *crc = faceclaw_crc(bond, sizeof(bond));
    *tag = VALID_TAG;
    valid = true;
}

bool cordio_bond_privacy_commands(uint8_t add[43], uint8_t enable[5])
{
    if (!valid) return false;
    add[0] = 1;
    add[1] = 0x27;
    add[2] = 0x20;
    add[3] = 39;
    add[4] = bond[PEER_TYPE];
    memcpy(add + 5, bond + PEER, 6);
    memcpy(add + 11, bond + IRK, 16);
    /* The fixture advertises using the controller's public address. */
    memset(add + 27, 0, 16);
    const uint8_t command[] = {1, 0x2d, 0x20, 1, 1};
    memcpy(enable, command, sizeof(command));
    return true;
}

bool cordio_bond_matches(uint8_t peer_type, const uint8_t *peer)
{
    return valid && (peer_type & 1u) == bond[PEER_TYPE] && !memcmp(peer, bond + PEER, 6);
}

uint8_t *cordio_bond_key(void)
{
    return valid ? bond + LTK : NULL;
}
