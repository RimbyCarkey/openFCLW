# Help diagnose the G2 development pair

## Left temple sends no recovery beacon

The case detects left seating and removal. Stock case firmware eventually
reports an automatic left reset and then an error LED, with no left charging
reply. The right continues responding. In an earlier matched recovery check,
the right sent its 21-byte UART2 beacon before and after the silent left run.
The case log establishes what its firmware requested. Actual reset delivery
and left Apollo startup remain open.

[Stock case receipt](../evidence/left-stock-case-retry-and-reset.json) ·
[Reset waveform comparison](../evidence/m23-case-reset-waveform-comparison-dec04.json)

Evidence that would help includes a verified left Apollo UART1 or SWD pad map,
a known-good early boot trace, or a way to distinguish a missing reset from
a silent UART2 return path using the charging case.

## Right-only Rev 45 acknowledges frames while the lens stays dark

The phone received right-lens PRESENT acknowledgements on launch and after a
Faceclaw restart. Adding right-local wear routing restored that command's ACK,
and the wearer still saw a dark lens. An independent openFCLW RAM build showed
Home on the same right lens, including after reconnect. The unresolved step
is whether the physical Rev 45 run holds the frame, delivers it to the panel,
or fails to enable scan.

[Wear-routing receipt](../evidence/right-rev45-wear-routing-hardware.json) ·
[Earlier scan-delta receipt](../evidence/right-rev45-scan-fix-hardware.json) ·
[Visible RAM comparison](../evidence/right-home-ram-recheck.json)

A trace of the physical display handoff and JBD scan/commit state would help
separate those possibilities.

## Find the history

The repository retains the development sequence and merge structure. The
runbook has the detailed procedures and acceptance boundaries. Use the
[handoff](../HANDOFF.md) for the current checkpoint or
[Bluetooth diagnosis](../bluetooth-diagnosis.md) for the earlier seated-link
investigation.

Commit IDs changed when the history was sanitized. The phone-side capture
archive is private. Hardware identities in the public discovery receipts
are aliases.
