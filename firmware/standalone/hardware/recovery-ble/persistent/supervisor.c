#include "slots.h"

__attribute__((noreturn)) static void supervisor_boot(void);
__attribute__((naked, noreturn)) void supervisor_reset(void)
{
    __asm volatile("cpsid i\nldr r0, =0x2007a000\nmsr msp, r0\n"
                   "movs r0, #0\nmsr control, r0\nisb\nb supervisor_boot");
}
__attribute__((used, section(".vectors")))
const uintptr_t supervisor_vectors[2] = {0x2007a000u, (uintptr_t)supervisor_reset};

__attribute__((used, noinline, noreturn))
static void supervisor_boot(void)
{
    const uintptr_t selected = ota_select_boot();
    if (selected) {
        const volatile uint8_t *source = (const volatile uint8_t *)selected;
        volatile uint8_t *target = (volatile uint8_t *)OTA_ITCM;
        const uint32_t length = *(const volatile uint32_t *)(selected - OTA_IMAGE_OFFSET + 8);
        for (uint32_t i = 0; i < length; ++i) target[i] = source[i];
        /* ITCM is directly coherent. Invalidate any cached instructions from the previous boot. */
        *(volatile uint32_t *)0xe000ef50u = 0;
        __asm volatile("dsb\nisb" ::: "memory");
        const volatile uint32_t *vectors = (const volatile uint32_t *)OTA_ITCM;
        __asm volatile("msr msp, %0\nbx %1" :: "r"(vectors[0]), "r"(vectors[1]) : "memory");
    }
    for (;;) __asm volatile("wfi");
}

/* The supervisor links without the application C runtime. */
void __aeabi_memcpy(void *destination, const void *source, size_t size)
{
    uint8_t *out = destination;
    const uint8_t *in = source;
    for (size_t i = 0; i < size; ++i) out[i] = in[i];
}
