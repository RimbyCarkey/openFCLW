/* Both slots are part of the 64 KiB development application prefix. */
bond_mram_start = ORIGIN(MAIN) + 64K - 128;
bond_mram_end = bond_mram_start + 128;
ASSERT(ORIGIN(MAIN) == 0x438000, "Persistent bonds require an MRAM application")
ASSERT(LOADADDR(.data) + SIZEOF(.data) <= bond_mram_start,
       "Application overlaps the MRAM bond slots")
