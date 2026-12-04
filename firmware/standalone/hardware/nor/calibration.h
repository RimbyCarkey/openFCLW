#ifndef OPENFCLW_NOR_CALIBRATION_H
#define OPENFCLW_NOR_CALIBRATION_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

/* FlashDB 714d615, ARM little-endian layout with FDB_WRITE_GRAN=1. */
enum { SECTOR_BYTES = 4096, SECTOR_HEADER = 16, KV_HEADER = 24 };

struct calibration {
    uint32_t address;
    uint32_t valid_count;
    uint32_t invalid_count;
    uint32_t value;
};

static uint32_t le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8
        | (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *bytes, unsigned length)
{
    while (length--) {
        crc ^= *bytes++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return crc;
}

static uint16_t crc16(const uint8_t *bytes, unsigned length)
{
    uint16_t crc = 0xffffu;
    while (length--) {
        crc ^= (uint16_t)*bytes++ << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000u) ? 0x1021u : 0u));
    }
    return crc;
}

static unsigned status(uint8_t flags, unsigned highest)
{
    while (highest && (flags & (0x80u >> (highest - 1u)))) --highest;
    return highest;
}

/* Read metadata and matching committed values into scratch space only. */
static struct calibration scan(void (*read)(uint32_t, uint8_t *, unsigned), bool factory,
                               bool right)
{
    uint32_t start = factory ? 0x01ff8000u : 0x01fc0000u;
    uint32_t end = factory ? 0x02000000u : 0x01ff8000u;
    const char *key = factory ? "nvSysDt" : "kvSetting";
    unsigned key_bytes = factory ? 7u : 9u;
    unsigned value_bytes = factory ? 172u : 28u;
    struct calibration result = {0};
    uint8_t header[KV_HEADER];
    for (uint32_t sector = start; sector < end; sector += SECTOR_BYTES) {
        read(sector, header, SECTOR_HEADER);
        if (le32(header + 4) != 0x30424446u || status(header[0], 3) < 2) continue;
        if (le32(header + 8) != UINT32_MAX) {
            ++result.invalid_count;
            continue;
        }
        uint32_t limit = sector + SECTOR_BYTES;
        for (uint32_t node = sector + SECTOR_HEADER; node <= limit - KV_HEADER;) {
            read(node, header, KV_HEADER);
            uint32_t magic = le32(header + 4);
            if (magic == UINT32_MAX && header[0] == 0xffu) break;
            uint32_t size = le32(header + 8);
            if (magic != 0x3030564bu || size < KV_HEADER || size > limit - node) {
                ++result.invalid_count;
                break;
            }
            if (status(header[0], 5) == 2 && header[16] == key_bytes
                    && size >= KV_HEADER + key_bytes) {
                uint8_t name[9];
                read(node + KV_HEADER, name, key_bytes);
                unsigned i = 0;
                while (i < key_bytes && name[i] == (uint8_t)key[i]) ++i;
                if (i == key_bytes) {
                    if (le32(header + 20) != value_bytes
                            || size != KV_HEADER + key_bytes + value_bytes) {
                        ++result.invalid_count;
                    } else {
                        uint8_t value[172];
                        read(node + KV_HEADER + key_bytes, value, value_bytes);
                        uint32_t crc = crc32_update(UINT32_MAX, header + 16, 8);
                        crc = crc32_update(crc, name, key_bytes);
                        crc = ~crc32_update(crc, value, value_bytes);
                        unsigned crc_at = factory ? 0x26 : 0x18;
                        uint16_t stored_crc = (uint16_t)(value[crc_at] | value[crc_at + 1] << 8);
                        if (crc != le32(header + 12) || value[0] != (factory ? 2u : 4u)
                                || crc16(value, crc_at) != stored_crc) {
                            ++result.invalid_count;
                        } else {
                            ++result.valid_count;
                            result.address = node;
                            result.value = value[factory ? 0x2eu : (right ? 0x17u : 0x16u)];
                        }
                    }
                }
            }
            node += size;
        }
    }
    return result;
}
#endif
