ENTRY(reset_handler)

MEMORY {
    MAIN (rx) : ORIGIN = 0x00438000, LENGTH = 0x3c0000
    RAM (rwx) : ORIGIN = 0x20080000, LENGTH = 8K
    BOARD_ID (r) : ORIGIN = 0x20082000, LENGTH = 32
    DISPLAY (rw) : ORIGIN = 0x20084000, LENGTH = 192K
    INFLATE (rw) : ORIGIN = 0x200b4000, LENGTH = 64K
    STAGING (rw) : ORIGIN = 0x200c4000, LENGTH = 192K
    PANEL (rw) : ORIGIN = 0x200f4000, LENGTH = 160K
}

SECTIONS {
    .vectors : { KEEP(*(.vectors)) } > MAIN
    .text : { *(.text .text.*) *(.rodata .rodata.*) . = ALIGN(4); } > MAIN

    .data : {
        data_start = .;
        *(.data .data.*)
        . = ALIGN(4);
        data_end = .;
    } > RAM AT > MAIN
    data_load = LOADADDR(.data);

    .bss (NOLOAD) : {
        bss_start = .;
        KEEP(*(.bss.boot_report))
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        bss_end = .;
    } > RAM

    .display (NOLOAD) : { *(.display) } > DISPLAY

    .inflate (NOLOAD) : { *(.inflate) } > INFLATE

    .staging (NOLOAD) : { *(.staging) } > STAGING

    .scene (NOLOAD) : { *(.scene) } > STAGING

    .panel (NOLOAD) : { *(.panel) } > PANEL
    .board_identity (NOLOAD) : { KEEP(*(.board_identity)) } > BOARD_ID

    static_ram_bytes = SIZEOF(.data) + SIZEOF(.bss) + SIZEOF(.display) + SIZEOF(.inflate)
        + SIZEOF(.staging) + SIZEOF(.scene) + SIZEOF(.panel);
    stack_top = ORIGIN(RAM) + LENGTH(RAM);
    ASSERT(bss_end <= stack_top - 1024, "RAM allocations overlap the reserved stack")

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) }
}
