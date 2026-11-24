#ifndef FACECLAW_MIC_STREAM_H
#define FACECLAW_MIC_STREAM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MIC_STATUS_BYTES 21u
#define MIC_HEADER_BYTES 21u
#define MIC_MAX_PCM_BYTES 40u
#define MIC_LC3_FRAME_BYTES 40u
#define MIC_LC3_FRAMES_PER_PACKET 5u
#define MIC_LC3_BYTES (MIC_LC3_FRAME_BYTES * MIC_LC3_FRAMES_PER_PACKET)
#define MIC_LC3_PACKET_BYTES (MIC_LC3_BYTES + 5u)

struct MicStream {
    uint32_t renewed_ms;
    uint32_t frames;
    uint8_t configuration[9];
    bool active;
};

bool mic_control(struct MicStream *stream, const uint8_t *record, size_t length, uint32_t now_ms);
void mic_expire(struct MicStream *stream, uint32_t now_ms);
void mic_status(const struct MicStream *stream, uint8_t side, uint8_t output[MIC_STATUS_BYTES]);
size_t mic_frame(struct MicStream *stream, uint32_t now_ms, const uint8_t *pcm, size_t length,
                 uint8_t output[MIC_HEADER_BYTES + MIC_MAX_PCM_BYTES]);

#endif
