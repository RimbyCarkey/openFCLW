#ifndef OPENFCLW_OTA_SLOTS_H
#define OPENFCLW_OTA_SLOTS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Private MRAM layout. Requires a provisioned supervisor at the normal entry. */
enum {
    OTA_LAYOUT_TAG = 0x438800u, OTA_SLOT_BASE = 0x448000u,
    OTA_SLOT_STRIDE = 0x11000u, OTA_IMAGE_OFFSET = 0x1000u, OTA_LIMIT = 65536u,
    OTA_ITCM = 0x1000u, OTA_STACK = 0x2007cc00u,
    OTA_HANDOFF = 0x20078000u, OTA_PROGRAM_BUFFER = 0x20078100u,
};
extern const uint32_t ota_layout_tag[4];
bool ota_layout_ready(void);
bool ota_install_verified(const uint8_t *image, size_t length);
bool ota_confirm_running(void);
uintptr_t ota_select_boot(void);
bool ota_mram_program(uintptr_t destination, const void *data, size_t length);
#endif
