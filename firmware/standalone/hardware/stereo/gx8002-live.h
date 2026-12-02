#ifndef FACECLAW_GX8002_LIVE_H
#define FACECLAW_GX8002_LIVE_H

#include <stdbool.h>
#include <stdint.h>

#include "mic-stream.h"

/* Service one step of codec control or DMA without waiting for a UART response. */
bool gx8002_poll(bool enabled, uint8_t encoded[MIC_LC3_BYTES]);

#endif
