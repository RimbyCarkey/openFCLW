#include "mic-stream.h"

#define MIC_LEASE_MS 90000u
#define MIC_FLAG_ARM 2u
#define MIC_RATE_DIV 160u

void mic_expire(struct MicStream *stream, uint32_t now_ms)
{
    if (now_ms - stream->renewed_ms >= MIC_LEASE_MS) stream->active = false;
}

bool mic_control(struct MicStream *stream, const uint8_t *record, size_t length, uint32_t now_ms)
{
    if (length < 4 || record[0] != 'M' || record[1] != 'C' || record[2] != 1) return false;
    mic_expire(stream, now_ms);
    if (record[3] == 1) {
        if (length != 13 || record[4] > 1 || !record[5] || record[5] > 3
            || record[6] > 1 || record[7] != 0 || (record[12] & ~3u)) return false;
        for (unsigned index = 0; index < sizeof(stream->configuration); ++index) {
            stream->configuration[index] = record[4 + index];
        }
        stream->active = (record[12] & MIC_FLAG_ARM) != 0;
        stream->renewed_ms = now_ms;
        stream->frames = 0;
        return true;
    }
    if (length != 4) return false;
    switch (record[3]) {
    case 2: return true;
    case 3: stream->active = false; return true;
    case 4: if (stream->active) stream->renewed_ms = now_ms; return true;
    default: return false;
    }
}

void mic_status(const struct MicStream *stream, uint8_t side, uint8_t output[MIC_STATUS_BYTES])
{
    output[0] = 'M';
    output[1] = 'C';
    output[2] = 1;
    output[3] = stream->active;
    for (unsigned index = 0; index < sizeof(stream->configuration); ++index) {
        output[4 + index] = stream->configuration[index];
    }
    output[13] = stream->active;
    output[14] = side;
    for (unsigned byte = 0; byte < 4; ++byte) output[15 + byte] = (uint8_t)(stream->frames >> (8 * byte));
    output[19] = MIC_RATE_DIV;
    output[20] = 0;
}

size_t mic_frame(struct MicStream *stream, uint32_t now_ms, const uint8_t *pcm, size_t length,
                 uint8_t output[MIC_HEADER_BYTES + MIC_MAX_PCM_BYTES])
{
    mic_expire(stream, now_ms);
    uint8_t channels = stream->configuration[1] == 3 ? 2 : 1;
    if (!stream->active || !length || length > MIC_MAX_PCM_BYTES || length % (2u * channels)) return 0;

    output[0] = 'S';
    output[1] = 'M';
    output[2] = 1;
    output[3] = stream->configuration[8];
    uint32_t sequence = stream->frames++;
    output[4] = (uint8_t)sequence;
    output[5] = (uint8_t)(sequence >> 8);
    for (unsigned byte = 0; byte < 4; ++byte) output[6 + byte] = (uint8_t)(now_ms >> (8 * byte));
    output[10] = channels;
    output[11] = MIC_RATE_DIV;
    output[12] = 0;
    output[13] = 0; /* S16. */
    output[14] = 1; /* PCM, even if the phone requested LC3. */
    for (unsigned byte = 15; byte < 19; ++byte) output[byte] = 0; /* No TDOA or SSR fixture. */
    output[19] = (uint8_t)length;
    output[20] = 0;
    for (unsigned byte = 0; byte < length; ++byte) output[MIC_HEADER_BYTES + byte] = pcm[byte];
    return MIC_HEADER_BYTES + length;
}
