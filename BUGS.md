# Known bugs

| Issue | Observed behavior | Acceptance impact |
| --- | --- | --- |
| Android pairing dialogs show `Null` | Every Q25 consent dialog in the controlled `FCG2RAMLINK004` trial showed `Null` in place of a name. The desktop decoded both advertised names. The Android name cache was not checked. [Trial evidence](RUNBOOK.md#2112-force-the-right-temple-to-reconnect-on-the-q25) | Pairing and encrypted reconnect succeeded. Non-blocking for Milestone 21. |
| Static at the top and bottom of the right lens | The artifact persisted during a black frame and while a dim border moved. [Panel trials](RUNBOOK.md#215-compare-black-and-bordered-frames-on-the-right-lens) | Display output was usable for the hardware checks. Cleanup is deferred. |
