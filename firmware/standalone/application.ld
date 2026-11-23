ENTRY(reset_handler)

MEMORY {
    MAIN (rx) : ORIGIN = 0x00438000, LENGTH = 0x3c0000
    RAM (rwx) : ORIGIN = 0x20080000, LENGTH = 8K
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

    static_ram_bytes = SIZEOF(.data) + SIZEOF(.bss);
    stack_top = ORIGIN(RAM) + LENGTH(RAM);
    ASSERT(bss_end <= stack_top - 1024, "RAM allocations overlap the reserved stack")

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) }
}
