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
    uint32_t value[15];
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

enum calibration_key { FACTORY_DISPLAY, SAVED_DISPLAY, ALS_SCALE, IMU_CALIBRATION };

static void extract(volatile struct calibration *out, enum calibration_key key, const uint8_t *data,
                    bool right)
{
    switch (key) {
    case FACTORY_DISPLAY:
        out->value[0] = data[0x2e];
        out->value[1] = (uint32_t)data[0x2c] | (uint32_t)data[0x2d] << 8;
        out->value[2] = right ? le32(data + 0x28) : 0;
        break;
    case SAVED_DISPLAY:
        out->value[0] = data[right ? 0x17 : 0x16];
        break;
    case ALS_SCALE:
        out->value[0] = le32(data + 4);
        break;
    case IMU_CALIBRATION:
        for (unsigned i = 0; i < 15; ++i) out->value[i] = le32(data + 4 + 4 * i);
        break;
    }
}

/* Read metadata and matching committed values into scratch space only. */
static void scan(void (*read)(uint32_t, uint8_t *, unsigned), enum calibration_key selection,
                 bool right, volatile struct calibration *result)
{
    static const struct {
        const char *key;
        uint8_t key_bytes, value_bytes, crc_at, version;
        bool factory;
    } specs[] = {
        [FACTORY_DISPLAY] = {"nvSysDt", 7, 172, 0x26, 2, true},
        [SAVED_DISPLAY] = {"kvSetting", 9, 28, 0x18, 4, false},
        [ALS_SCALE] = {"kvAlsScale", 10, 12, 0x08, 1, false},
        [IMU_CALIBRATION] = {"nvSCaldAG", 9, 68, 0x40, 1, true},
    };
    const bool factory = specs[selection].factory;
    const uint32_t start = factory ? 0x01ff8000u : 0x01fc0000u;
    const uint32_t end = factory ? 0x02000000u : 0x01ff8000u;
    const char *key = specs[selection].key;
    const unsigned key_bytes = specs[selection].key_bytes;
    const unsigned value_bytes = specs[selection].value_bytes;
    uint8_t header[KV_HEADER];
    for (uint32_t sector = start; sector < end; sector += SECTOR_BYTES) {
        read(sector, header, SECTOR_HEADER);
        if (le32(header + 4) != 0x30424446u || status(header[0], 3) < 2) continue;
        if (le32(header + 8) != UINT32_MAX) {
            ++result->invalid_count;
            continue;
        }
        uint32_t limit = sector + SECTOR_BYTES;
        for (uint32_t node = sector + SECTOR_HEADER; node <= limit - KV_HEADER;) {
            read(node, header, KV_HEADER);
            uint32_t magic = le32(header + 4);
            if (magic == UINT32_MAX && header[0] == 0xffu) break;
            uint32_t size = le32(header + 8);
            if (magic != 0x3030564bu || size < KV_HEADER || size > limit - node) {
                ++result->invalid_count;
                break;
            }
            if (status(header[0], 5) == 2 && header[16] == key_bytes
                    && size >= KV_HEADER + key_bytes) {
                uint8_t name[10];
                read(node + KV_HEADER, name, key_bytes);
                unsigned i = 0;
                while (i < key_bytes && name[i] == (uint8_t)key[i]) ++i;
                if (i == key_bytes) {
                    if (le32(header + 20) != value_bytes
                            || size != KV_HEADER + key_bytes + value_bytes) {
                        ++result->invalid_count;
                    } else {
                        uint8_t value[172];
                        read(node + KV_HEADER + key_bytes, value, value_bytes);
                        uint32_t crc = crc32_update(UINT32_MAX, header + 16, 8);
                        crc = crc32_update(crc, name, key_bytes);
                        crc = ~crc32_update(crc, value, value_bytes);
                        unsigned crc_at = specs[selection].crc_at;
                        uint16_t stored_crc = (uint16_t)(value[crc_at] | value[crc_at + 1] << 8);
                        if (crc != le32(header + 12) || value[0] != specs[selection].version
                                || crc16(value, crc_at) != stored_crc) {
                            ++result->invalid_count;
                        } else {
                            ++result->valid_count;
                            result->address = node;
                            extract(result, selection, value, right);
                        }
                    }
                }
            }
            node += size;
        }
    }
}
#endif
