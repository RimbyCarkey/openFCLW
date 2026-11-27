#include "touch-input.h"

#define MMIO(address) (*(volatile uint32_t *)(address))
#define IOM5(offset) MMIO(0x40055000u + (offset))
#define TOUCH_PIN (1u << 27)
#define TOUCH_POWER (1u << 6)

static volatile bool pending;
volatile uint32_t touch_frames_read;
volatile uint32_t touch_invalid_frames;
volatile uint32_t touch_last_result;
static uint8_t proximity;

bool touch_start(void)
{
    MMIO(0x40021004) |= TOUCH_POWER;
    if (!(MMIO(0x40021008) & TOUCH_POWER)) return false;

    IOM5(0x118) = 1;
    IOM5(0x110) = 2;
    IOM5(0x2c0) = 0x3f270;
    IOM5(0x2c4) = 0x0c;

    MMIO(0x40010400) = 0x73;
    MMIO(0x4001006c) = 0x53;
    MMIO(0x40010400) = 0;
    MMIO(0x40010538) = TOUCH_PIN;
    MMIO(0x40010530) |= TOUCH_PIN;
    MMIO(0xe000e104) = 1u << (56 - 32);
    return true;
}

void touch_irq(void)
{
    if (MMIO(0x40010534) & TOUCH_PIN) {
        // Mask the input until the task owns the pending transaction.
        MMIO(0x40010530) &= ~TOUCH_PIN;
        MMIO(0x40010538) = TOUCH_PIN;
        pending = true;
        __asm volatile("sev" ::: "memory");
    }
}

bool touch_decode(const uint8_t frame[16], struct TouchInput *input)
{
    input->count = 0;
    input->proximity = 0;
    if (frame[0] >= 3 || (frame[1] & 0x80)) return false;
    input->proximity = frame[0];

    // Normal-mode dispatch order and thresholds from Blackwall's stock
    // and Faceclaw38 IOM5 frame-consumption contract.
    uint8_t mask = frame[1];
    uint8_t distance = frame[2];
    if (mask & 0x01) input->subtype[input->count++] = TOUCH_PRESS;
    if ((mask & 0x04) && distance < 2) input->subtype[input->count++] = TOUCH_TAP;
    if (mask & 0x08) input->subtype[input->count++] = TOUCH_DOUBLE_TAP;
    if (mask & 0x10) input->subtype[input->count++] = distance == 2 ? TOUCH_TAP_HOLD : TOUCH_HOLD;
    if (mask & 0x20) input->subtype[input->count++] = TOUCH_SCROLL_BOTTOM;
    if (mask & 0x40) input->subtype[input->count++] = TOUCH_SCROLL_TOP;
    if (mask & 0x02) input->subtype[input->count++] = TOUCH_RELEASE;
    return true;
}

uint8_t touch_foreground_event(uint8_t subtype)
{
    switch (subtype) {
    case TOUCH_TAP: return 0;
    case TOUCH_DOUBLE_TAP: return 3;
    case TOUCH_SCROLL_TOP: return 1;
    case TOUCH_SCROLL_BOTTOM: return 2;
    case TOUCH_PRESS: case TOUCH_HOLD: return 9;
    case TOUCH_RELEASE: return 10;
    case TOUCH_TAP_HOLD: return 11;
    default: return UINT8_MAX;
    }
}

static bool wait_iom(void)
{
    // A stalled peripheral must give control back to the radio loop.
    for (unsigned attempts = 0; attempts < 10000; ++attempts) {
        if (!(IOM5(0x12c) & 31u)) return true;
    }
    return false;
}

bool touch_read_pending(struct TouchInput *input)
{
    if (!pending) return false;
    pending = false;

    uint8_t frame[16];
    IOM5(0x11c) = 0x10;
    IOM5(0x10c) = 3;
    IOM5(0x120) = 0x101;
    bool valid = wait_iom();
    if (valid) {
        IOM5(0x120) = 0x1002;
        for (unsigned offset = 0; offset < sizeof(frame); offset += 4) {
            // The stock polling operation drains one word at a time.
            uint32_t word = IOM5(0x108);
            for (unsigned byte = 0; byte < 4; ++byte) {
                frame[offset + byte] = (uint8_t)(word >> (8 * byte));
            }
        }
        valid = wait_iom();
    }
    if (valid) IOM5(0x11c) = 0;
    MMIO(0x40010530) |= TOUCH_PIN;
    ++touch_frames_read;
    if (!valid || !touch_decode(frame, input)) {
        ++touch_invalid_frames;
        touch_last_result = 0;
        return false;
    }
    if (input->proximity && input->proximity != proximity) {
        proximity = input->proximity;
    } else {
        input->proximity = 0;
    }
    touch_last_result = (uint32_t)input->proximity << 16 | (uint32_t)input->count << 8;
    if (input->count) touch_last_result |= input->subtype[0];
    return true;
}
