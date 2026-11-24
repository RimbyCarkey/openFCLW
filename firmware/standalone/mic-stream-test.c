#include "mic-stream.h"

#include <assert.h>
#include <string.h>

int main(void)
{
    struct MicStream stream = {0};
    uint8_t configure[] = {'M', 'C', 1, 1, 0, 3, 0, 0, 160, 0, 0, 0, 2};
    const uint8_t renew[] = {'M', 'C', 1, 4};
    const uint8_t stop[] = {'M', 'C', 1, 3};
    const uint8_t pcm[] = {1, 0, 0xff, 0x7f, 0, 0, 0, 0x80};
    uint8_t status[MIC_STATUS_BYTES], wire[MIC_HEADER_BYTES + MIC_MAX_PCM_BYTES];
    uint32_t start = UINT32_MAX - 100;
    assert(!mic_frame(&stream, start, pcm, sizeof(pcm), wire));
    assert(mic_control(&stream, configure, sizeof(configure), start));
    assert(!mic_control(&stream, configure, sizeof(configure) - 1, start));
    assert(!mic_frame(&stream, start, pcm, 2, wire));
    assert(mic_frame(&stream, start, pcm, sizeof(pcm), wire) == sizeof(pcm) + MIC_HEADER_BYTES);
    assert(wire[0] == 'S' && wire[1] == 'M' && wire[2] == 1);
    assert(wire[10] == 2 && wire[11] == 160 && wire[13] == 0 && wire[14] == 1);
    assert(wire[19] == sizeof(pcm) && !memcmp(wire + MIC_HEADER_BYTES, pcm, sizeof(pcm)));
    assert(mic_control(&stream, renew, sizeof(renew), start + 1000));
    mic_expire(&stream, start + 90999);
    assert(stream.active);
    mic_expire(&stream, start + 91000);
    assert(!stream.active);
    assert(mic_control(&stream, renew, sizeof(renew), start + 91001));
    assert(!stream.active);
    assert(mic_control(&stream, configure, sizeof(configure), 100));
    assert(mic_control(&stream, stop, sizeof(stop), 101));
    assert(!mic_frame(&stream, 101, pcm, sizeof(pcm), wire));
    mic_status(&stream, 2, status);
    assert(status[0] == 'M' && status[1] == 'C' && status[3] == 0 && status[13] == 0 && status[14] == 2);
}
