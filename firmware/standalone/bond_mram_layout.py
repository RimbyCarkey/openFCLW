"""Layout shared by the MRAM application builders and case installer."""

APPLICATION_BASE = 0x438000
APPLICATION_PREFIX_SIZE = 64 * 1024
BOND_SIZE = 128
BOND_START = APPLICATION_BASE + APPLICATION_PREFIX_SIZE - BOND_SIZE


def initialize_bond_region(image):
    data = image.read_bytes()
    offset = BOND_START - APPLICATION_BASE
    if len(data) > offset:
        raise ValueError("Application binary overlaps the MRAM bond slots")
    image.write_bytes(data.ljust(APPLICATION_PREFIX_SIZE, b"\0"))
