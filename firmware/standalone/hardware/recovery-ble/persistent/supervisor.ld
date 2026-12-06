ENTRY(supervisor_reset)
SECTIONS {
    .vectors 0x438000 : { KEEP(*(.vectors)) }
    .ota_tag 0x438800 : { KEEP(*(.ota_tag)) }
    .text 0x438810 : { *(.text .text.*) *(.rodata .rodata.*) }
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) }
}
ASSERT(ADDR(.text) + SIZEOF(.text) <= 0x448000, "Supervisor overlaps slot A")
ASSERT(SIZEOF(.ota_tag) == 16, "Missing OTA layout tag")
