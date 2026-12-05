"""Declared panel inputs for the pinned Blackwall display profile."""

MODES = {
    "normal": 0,
    "hardware-pio": 0,
    "hardware-pio-sweep": 0,
    "hardware-pio-startup": 0,
    "hardware-pio-unknown-id": 0,
    "stalled": 0,
    "hongshi": 6,
    "unknown": 0xff,
    "bad-id": 0,
    "bad-init": 0,
    "hongshi-bad-id": 6,
    "hongshi-bad-init": 6,
}


HARDWARE_PIO = ("hardware-pio", "hardware-pio-sweep", "hardware-pio-startup", "hardware-pio-unknown-id")

def substitute(source, original, replacement):
    if source.count(original) != 1:
        raise ValueError(f"Expected one Blackwall fixture anchor: {original}")
    return source.replace(original, replacement)


def model_source(source, profile):
    if profile in HARDWARE_PIO:
        # Permit the observed JBD4010 1-1-4 row writes in this capture only.
        return substitute(source,
            "(configuration&31u)!=1u\n                || control1!=0 || (ddr&31u)!=0",
            "(configuration&31u)!=1u\n"
            "                || (control1!=0 && !(control1==5 && value==0x14200e1u"
            " && instruction==0x62 && configuration==0x00080161u)) || (ddr&31u)!=0")
    if MODES[profile] != 6:
        return source
    # The pinned controller already models PIO service, FIFO and DMA. Extend
    # just its RX response selection for the two addressed A6N-G reads.
    identity = 0 if profile == "hongshi-bad-id" else 1
    ready_value = "0" if profile == "hongshi-bad-init" else "0x28"
    source = substitute(
        source,
        "            if(reply!=null)\n            {\n                if((configuration&31u)!=1u || control1!=0",
        f"""            else if(value==0x10421u && address==0x7906u)
                reply=new byte[]{{{identity}}};
            else if(value==0x10421u && address==0x79f0u)
                reply=new byte[]{{{ready_value}}};
            if(reply!=null)
            {{
                if((configuration&31u)!=1u || control1!=0""",
    )
    return substitute(
        source,
        "requestControl=value;requestInstruction=instruction;requestAddress=0;requestConfiguration=configuration;",
        """requestControl=value;
                requestInstruction=(value&0x40u)!=0 ? instruction:0;
                requestAddress=(value&0x20u)!=0 ? address:0;
                requestConfiguration=configuration;""",
    )


def board_source(source, profile):
    if profile in HARDWARE_PIO and profile != "hardware-pio-unknown-id":
        return substitute(source, 'diagnosticRxHex: "12345678"', 'diagnosticRxHex: "7a80207b"')
    if profile == "stalled":
        return substitute(source, "completeDma: true", "completeDma: false")
    if profile == "bad-id":
        return substitute(source, 'diagnosticRxHex: "12345678"', 'diagnosticRxHex: "00000000"')
    if profile == "bad-init":
        return substitute(source, 'jbdStatusHex: "5a01"', 'jbdStatusHex: "5a00"')
    return source
