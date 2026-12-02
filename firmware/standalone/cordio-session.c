#include "cordio-session.h"
#include "cordio-crypto.h"
#include "ble-session.h"
#include "wsf_types.h"
#include "dm_api.h"
#include "hci_api.h"
#include "l2c_api.h"
#include "smp_api.h"
#include "smp_defs.h"
#include "smp_handler.h"
#include "dm_main.h"
#include "dm_conn.h"
#include "uECC.h"
#include "wsf_msg.h"
#include "wsf_os.h"
#include <string.h>
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
#include "cordio-bond-fixture.h"
#endif

enum { CONNECTION_ID = 1, AUTH_REQ = SMP_AUTH_SC_FLAG | SMP_AUTH_BOND_FLAG };
static const smpCfg_t config = {500, SMP_IO_NO_IN_NO_OUT, 16, 16, 1, SMP_AUTH_SC_FLAG, 64000, 64000, 2};
smpCfg_t *pSmpCfg = (smpCfg_t *)&config;

/* The lab listens on one link per temple. Keys in this profile are volatile. */
static dmConnCcb_t link;
static dmCback_t smp_connection;
static l2cDataCback_t smp_ingress;
static secEccKey_t local_key;
static uint8_t address[6];
static uint16_t connection_handle;
static uint8_t level;
static uint8_t sequence;
static uint8_t magic;
static bool key_ready;
static bool encrypted;
static bool failed;
#ifdef FACECLAW_RAM_BOND_SEED
volatile uint32_t ram_bond_repair_requests;
#endif
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
static bool pairing_complete, accessory_restoring, accessory_encryption_pending;
static uint8_t accessory_pair_error;
static uint8_t accessory_candidate_ltk[16];
static struct {
    bool valid;
    uint8_t type;
    uint8_t address[6];
    uint8_t ltk[16];
} accessory_bond;
#endif
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
static bool restoring, captured_ltk, captured_irk;
static uint8_t peer_identity_type;
static uint8_t peer_identity[6];
#ifdef FACECLAW_PHYSICAL_TRANSPORT
volatile uint32_t physical_reencrypted, physical_bonds;
#endif
static uint8_t candidate_ltk[16];
static dmSecIrk_t candidate_identity;
#endif

void cordio_session_init(void)
{
    SmpHandlerInit(WsfOsSetNextHandler(SmpHandler));
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
    SmpiScInit();
#else
    SmprScInit();
#endif
}

void cordio_session_address(const uint8_t *bytes)
{
    memcpy(address, bytes, sizeof(address));
}

void cordio_session_connected(uint16_t handle, uint8_t peer_type, const uint8_t *peer,
                              const uint8_t *local_rpa, const uint8_t *peer_rpa)
{
    connection_handle = link.handle = handle;
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
    peer_identity_type = peer_type;
    memcpy(peer_identity, peer, sizeof(peer_identity));
#endif
    // Bond lookup uses the resolved identity. Secure Connections uses the
    // addresses exchanged over the air, including any resolvable private address.
    const bool local_private = local_rpa && (local_rpa[5] & 0xc0u) == 0x40u;
    const bool peer_private = peer_rpa && (peer_rpa[5] & 0xc0u) == 0x40u;
    memcpy(link.localAddr, local_private ? local_rpa : address, sizeof(address));
    memcpy(link.peerAddr, peer_private ? peer_rpa : peer, sizeof(address));
#ifdef FACECLAW_PHYSICAL_TRANSPORT
    link.localAddrType = DM_ADDR_RANDOM;
#else
    link.localAddrType = local_private ? DM_ADDR_RANDOM : DM_ADDR_PUBLIC;
#endif
    link.peerAddrType = peer_private ? DM_ADDR_RANDOM : peer_type & 1u;
    dmEvt_t event;
    event.hdr.event = DM_CONN_OPEN_IND;
    event.hdr.param = CONNECTION_ID;
    event.hdr.status = 0;
    event.connOpen.handle = handle;
    smp_connection(&event);
}

void cordio_session_disconnected(uint16_t handle, uint8_t reason)
{
    if (handle != connection_handle) return;
    dmEvt_t event;
    event.hdr.event = DM_CONN_CLOSE_IND;
    event.hdr.param = CONNECTION_ID;
    event.hdr.status = 0;
    event.connClose.reason = reason;
    smp_connection(&event);
    connection_handle = link.handle = 0;
    level = sequence = magic = 0;
    encrypted = false;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
    pairing_complete = accessory_restoring = accessory_encryption_pending = false;
    accessory_pair_error = 0;
    memset(accessory_candidate_ltk, 0, sizeof(accessory_candidate_ltk));
#endif
    volatile uint8_t *secret = local_key.privKey;
    for (size_t i = 0; i < SEC_ECC_KEY_LEN; ++i) secret[i] = 0;
    key_ready = false;
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
    restoring = captured_ltk = captured_irk = false;
    memset(candidate_ltk, 0, sizeof(candidate_ltk));
    memset(&candidate_identity, 0, sizeof(candidate_identity));
#endif
}

static bool prepare_key(void)
{
    if (!key_ready) {
        uint8_t point[64];
        SecRand(local_key.privKey, SEC_ECC_KEY_LEN);
        if (!uECC_compute_public_key(local_key.privKey, point)) return false;
        memcpy(local_key.pubKey_x, point, SEC_ECC_KEY_LEN);
        memcpy(local_key.pubKey_y, point + SEC_ECC_KEY_LEN, SEC_ECC_KEY_LEN);
        key_ready = true;
    }
    return true;
}

#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
static bool accessory_start_encryption(uint16_t handle, const uint8_t *random, uint16_t ediv, const uint8_t *key);

bool cordio_accessory_pair(void)
{
    if (!connection_handle || key_ready || accessory_restoring || accessory_pair_error || !cordio_crypto_ready())
        return true;
    if (accessory_bond.valid && accessory_bond.type == link.peerAddrType
        && !memcmp(accessory_bond.address, link.peerAddr, sizeof(accessory_bond.address))) {
        static const uint8_t random[8] = {0};
        accessory_restoring = true;
        return accessory_start_encryption(connection_handle, random, 0, accessory_bond.ltk);
    }
    if (!prepare_key()) return false;
    DmSecPairReq(CONNECTION_ID, FALSE, AUTH_REQ, 0, 0);
    return true;
}

bool cordio_accessory_secure(void)
{
    return encrypted && pairing_complete;
}

uint8_t cordio_accessory_error(void)
{
    return accessory_pair_error;
}

static bool accessory_start_encryption(uint16_t handle, const uint8_t *random, uint16_t ediv, const uint8_t *key)
{
    uint8_t command[32];
    const uint8_t header[] = {1, 0x19, 0x20, 28, handle, handle >> 8};
    memcpy(command, header, sizeof(header));
    memcpy(command + 6, random, 8);
    command[14] = ediv;
    command[15] = ediv >> 8;
    memcpy(command + 16, key, 16);
    accessory_encryption_pending = true;
    return transport_send(command, sizeof(command));
}

void HciLeStartEncryptionCmd(uint16_t handle, uint8_t *random, uint16_t ediv, uint8_t *key)
{
    if (!SmpDmLescEnabled(CONNECTION_ID)) return;
    memcpy(accessory_candidate_ltk, key, sizeof(accessory_candidate_ltk));
    if (!accessory_start_encryption(handle, random, ediv, key)) failed = true;
}
#endif

bool cordio_session_auth(const uint8_t *frame)
{
    if (!cordio_crypto_ready()) return true;
    uint8_t request = frame[11];
    if (encrypted) return ble_reply_authentication(connection_handle, frame[2], request);
    if (magic) return true;
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
    if (cordio_bond_matches(peer_identity_type, peer_identity)) {
        sequence = frame[2];
        magic = request;
        DmSecSlaveReq(CONNECTION_ID, AUTH_REQ);
        return true;
    }
#endif
    if (!prepare_key()) return false;
    sequence = frame[2];
    magic = request;
    DmSecSlaveReq(CONNECTION_ID, AUTH_REQ);
    return true;
}

void cordio_session_smp(uint16_t handle, uint8_t *acl, size_t payload_size)
{
    if (!smp_ingress || !payload_size) return;
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
    // A known peer can answer our Security Request with fresh pairing after it
    // forgot its bond. Keep the saved-key path free of ephemeral key generation.
    if (!key_ready && handle == connection_handle && magic && !encrypted
        && payload_size == SMP_PAIR_REQ_LEN && acl[L2C_PAYLOAD_START] == SMP_CMD_PAIR_REQ) {
        if (!prepare_key()) {
            failed = true;
            return;
        }
#ifdef FACECLAW_RAM_BOND_SEED
        ++ram_bond_repair_requests;
#endif
    }
#endif
    if (key_ready) smp_ingress(handle, (uint16_t)payload_size, acl);
}

static uint16_t word(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | bytes[1] << 8);
}

bool cordio_session_event(const uint8_t *packet, size_t length)
{
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
    if (accessory_encryption_pending && length == 7 && packet[0] == 4 && packet[1] == 0x0f
        && packet[2] == 4 && packet[5] == 0x19 && packet[6] == 0x20) {
        accessory_encryption_pending = false;
        accessory_pair_error = packet[3];
        return true;
    }
#endif
    if (length == 16 && packet[0] == 4 && packet[1] == 0x3e && packet[2] == 13 && packet[3] == 5
        && connection_handle && word(packet + 4) == connection_handle) {
        uint8_t key_id = 0;
        for (size_t i = 6; i < length; ++i) key_id |= packet[i];
        /* Secure Connections uses an all-zero Rand and EDIV. */
        uint8_t *key = !key_id && SmpDmLescEnabled(CONNECTION_ID)
            ? SmpDmGetStk(CONNECTION_ID, &level) : NULL;
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
        if (key) {
            memcpy(candidate_ltk, key, sizeof(candidate_ltk));
            captured_ltk = true;
        } else if (!key_id && cordio_bond_matches(peer_identity_type, peer_identity)) {
            key = cordio_bond_key();
            restoring = key != NULL;
            if (restoring) level = DM_SEC_LEVEL_ENC;
        }
#endif
        uint8_t command[22];
        command[0] = 1;
        command[1] = key ? 0x1a : 0x1b;
        command[2] = 0x20;
        command[3] = key ? 18 : 2;
        command[4] = packet[4];
        command[5] = packet[5];
        if (key) memcpy(command + 6, key, 16);
        if (!transport_send(command, key ? 22 : 6)) failed = true;
        return true;
    }
    if (length == 7 && packet[0] == 4 && packet[1] == 8 && packet[2] == 4
        && connection_handle && word(packet + 4) == connection_handle) {
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
        if (accessory_restoring) {
            encrypted = !packet[3] && packet[6] != 0;
            pairing_complete = encrypted;
            if (!encrypted) accessory_pair_error = packet[3] ? packet[3] : HCI_ERR_AUTH_FAILURE;
            return true;
        }
#endif
        bool secure_connections = SmpDmLescEnabled(CONNECTION_ID);
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
        secure_connections |= restoring;
#endif
        encrypted = !packet[3] && packet[6] != 0 && secure_connections;
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
        if (restoring) {
#ifdef FACECLAW_PHYSICAL_TRANSPORT
            if (encrypted) ++physical_reencrypted;
#endif
            if (encrypted && magic && !ble_reply_authentication(connection_handle, sequence, magic)) failed = true;
            magic = 0;
            if (!encrypted) level = 0;
            return true;
        }
#endif
        wsfMsgHdr_t event = { .param = CONNECTION_ID, .status = encrypted ? HCI_SUCCESS : HCI_ERR_AUTH_FAILURE };
        SmpDmEncryptInd(&event);
        if (!encrypted) level = 0;
        return true;
    }
    return false;
}

bool cordio_session_ok(void)
{
    return !failed;
}

void L2cRegister(uint16_t cid, l2cDataCback_t ingress, l2cCtrlCback_t control)
{
    (void)control;
    if (cid == L2C_CID_SMP) smp_ingress = ingress;
}

void L2cDataReq(uint16_t cid, uint16_t handle, uint16_t length, uint8_t *data)
{
    uint8_t packet[9 + 65];
    if (cid != L2C_CID_SMP || handle != connection_handle || length > 65) {
        failed = true;
    } else {
        packet[0] = 2;
        packet[1] = (uint8_t)handle;
        packet[2] = (uint8_t)(handle >> 8);
        packet[3] = (uint8_t)(length + 4);
        packet[4] = 0;
        packet[5] = (uint8_t)length;
        packet[6] = 0;
        packet[7] = (uint8_t)cid;
        packet[8] = 0;
        memcpy(packet + 9, data + L2C_PAYLOAD_START, length);
        if (!transport_send(packet, length + 9)) failed = true;
    }
    WsfMsgFree(data);
}

void DmConnRegister(uint8_t client, dmCback_t callback)
{
    if (client == DM_CLIENT_ID_SMP) smp_connection = callback;
}

void DmSmpCbackExec(dmEvt_t *event)
{
    switch (event->hdr.event) {
    case DM_SEC_PAIR_IND:
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
        DmSecPairRsp(CONNECTION_ID, FALSE, AUTH_REQ, DM_KEY_DIST_IRK, 0);
#else
        DmSecPairRsp(CONNECTION_ID, FALSE, AUTH_REQ, 0, 0);
#endif
        break;
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
    case DM_SEC_KEY_IND:
        if (event->keyInd.type == DM_KEY_IRK) {
            candidate_identity = event->keyInd.keyData.irk;
            captured_irk = true;
        }
        break;
#endif
    case DM_SEC_PAIR_CMPL_IND:
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
        pairing_complete = encrypted;
        if (encrypted) {
            accessory_bond.type = link.peerAddrType;
            memcpy(accessory_bond.address, link.peerAddr, sizeof(accessory_bond.address));
            memcpy(accessory_bond.ltk, accessory_candidate_ltk, sizeof(accessory_bond.ltk));
            accessory_bond.valid = true;
        }
        memset(accessory_candidate_ltk, 0, sizeof(accessory_candidate_ltk));
#endif
#ifdef FACECLAW_CORDIO_BOND_FIXTURE
        if (encrypted && captured_ltk && captured_irk) {
#ifdef FACECLAW_PHYSICAL_TRANSPORT
            ++physical_bonds;
#endif
            cordio_bond_write(candidate_ltk, candidate_identity.key, candidate_identity.addrType,
                              candidate_identity.bdAddr);
        }
#endif
        if (encrypted && magic && !ble_reply_authentication(connection_handle, sequence, magic)) failed = true;
        magic = 0;
        break;
    case DM_SEC_PAIR_FAIL_IND:
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
        accessory_pair_error = event->hdr.status ? event->hdr.status : HCI_ERR_AUTH_FAILURE;
#endif
        magic = 0;
        break;
    default:
        break;
    }
}

bool_t SecEccGenSharedSecret(secEccKey_t *key, wsfHandlerId_t handler, uint16_t param, uint8_t event)
{
    secEccMsg_t *message = WsfMsgAlloc(sizeof(*message));
    if (!message) return FALSE;
    uint8_t point[64];
    memcpy(point, key->pubKey_x, SEC_ECC_KEY_LEN);
    memcpy(point + SEC_ECC_KEY_LEN, key->pubKey_y, SEC_ECC_KEY_LEN);
    if (uECC_valid_public_key(point) != 1
        || !uECC_shared_secret(point, key->privKey, message->data.sharedSecret.secret)) {
        WsfMsgFree(message);
        return FALSE;
    }
    message->hdr.param = param;
    message->hdr.event = event;
    message->hdr.status = HCI_SUCCESS;
    WsfMsgSend(handler, message);
    return TRUE;
}

dmConnCcb_t *dmConnCcbById(dmConnId_t id) { return id == CONNECTION_ID ? &link : NULL; }
dmConnId_t DmConnIdByHandle(uint16_t handle) { return handle == connection_handle ? CONNECTION_ID : DM_CONN_ID_NONE; }
uint8_t DmConnRole(dmConnId_t id)
{
    (void)id;
#ifdef FACECLAW_ACCESSORY_PAIRING_FIXTURE
    return DM_ROLE_MASTER;
#else
    return DM_ROLE_SLAVE;
#endif
}
uint8_t DmConnPeerAddrType(dmConnId_t id) { (void)id; return link.peerAddrType; }
uint8_t DmConnLocalAddrType(dmConnId_t id) { (void)id; return link.localAddrType; }
uint8_t *DmConnPeerAddr(dmConnId_t id) { (void)id; return link.peerAddr; }
uint8_t *DmConnLocalAddr(dmConnId_t id) { (void)id; return link.localAddr; }
uint8_t *DmConnPeerRpa(dmConnId_t id) { (void)id; return link.peerRpa; }
uint8_t *DmConnLocalRpa(dmConnId_t id) { (void)id; return link.localRpa; }
uint8_t DmConnSecLevel(dmConnId_t id) { (void)id; return encrypted ? level : DM_SEC_LEVEL_NONE; }
uint8_t DmHostAddrType(uint8_t type) { return type & 1u; }
uint8_t *HciGetBdAddr(void) { return address; }
secEccKey_t *DmSecGetEccKey(void) { return &local_key; }
uint8_t *DmSecGetLocalCsrk(void) { failed = true; return NULL; }
uint8_t *DmSecGetLocalIrk(void) { failed = true; return NULL; }
void DmConnSetIdle(dmConnId_t id, uint16_t mask, uint8_t idle) { (void)id; (void)mask; (void)idle; }
