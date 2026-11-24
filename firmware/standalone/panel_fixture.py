"""Declared panel inputs for the pinned Blackwall display profile."""

MODES = {
    "normal": 0,
    "stalled": 0,
    "hongshi": 6,
    "unknown": 0xff,
    "bad-id": 0,
    "bad-init": 0,
    "hongshi-bad-id": 6,
    "hongshi-bad-init": 6,
}


def substitute(source, original, replacement):
    if source.count(original) != 1:
        raise ValueError(f"Expected one Blackwall fixture anchor: {original}")
    return source.replace(original, replacement)


def model_source(source, profile):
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
    if profile == "stalled":
        return substitute(source, "completeDma: true", "completeDma: false")
    if profile == "bad-id":
        return substitute(source, 'diagnosticRxHex: "12345678"', 'diagnosticRxHex: "00000000"')
    if profile == "bad-init":
        return substitute(source, 'jbdStatusHex: "5a01"', 'jbdStatusHex: "5a00"')
    return source
