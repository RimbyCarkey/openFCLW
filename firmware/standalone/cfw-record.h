#ifndef FACECLAW_CFW_RECORD_H
#define FACECLAW_CFW_RECORD_H

#include <stddef.h>
#include <stdint.h>

enum RecordResult {
    RECORD_PARTIAL,
    RECORD_COMPLETE,
    RECORD_REJECTED,
};

struct CfwRecord {
    uint8_t stream;
    uint8_t lens;
    uint16_t length;
    uint16_t checksum;
    const uint8_t *body;
#ifdef FACECLAW_ACK_HISTORY
    uint8_t reset_context;
#endif
};

void cfw_record_reset(void);

enum RecordResult cfw_record_receive(const uint8_t *tpl, size_t length, struct CfwRecord *message);

#endif
