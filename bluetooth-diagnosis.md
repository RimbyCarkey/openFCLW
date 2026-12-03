# Paired Bluetooth disconnect on Even G2 and Zinwa Q25

Mac mini OpenCFW project · 3 December 2026 · Existing-evidence diagnosis

**The Q25 is the first reliable observer of failure.** Its controller reports supervision timeout (HCI reason `0x08`) on the established left link, then on the right about a tenth of a second later. The Q25 host issued no disconnect command on either failing connection. Both temple hosts retained their phone handles at readback. The records establish that the phone and temple hosts disagreed about connection state. They do not identify which radio first stopped transmitting or receiving. [evidence/m23-identical-seated-physical.json:58–114](evidence/m23-identical-seated-physical.json#L58-L114) · [RUNBOOK.md:2835–2839](RUNBOOK.md#L2835-L2839)

## Clock alignment

All offsets are seconds from Faceclaw **session ready** on the Q25, on the link generations that actually failed. Idle begins at the restored frame for the Mac runs. The 042 idle start is calculated from the two reported loss offsets. A dash indicates that the receipt does not give the offset.

| Seated RAM pair | Bilateral auth | Idle start | Left timeout | Right timeout | Idle to left timeout |
|---|---:|---:|---:|---:|---:|
| 041 | — | After bilateral wake | +182.580 | +182.685 | — |
| 042 | — | +23.280 | +182.345 | +182.447 | 159.065 |
| Mac 068 | −0.075 | +23.999 | +152.403 | +152.521 | 128.404 |
| Mac 108 | −0.093 | +23.304 | +116.666 | +116.799 | 93.362 |

The Q25 app logs listed below provide the Mac authentication and session-ready anchors. The receipts record the timeout order and offsets. [evidence/m23-unattended-physical.json:48–67](evidence/m23-unattended-physical.json#L48-L67) · [evidence/m23-identical-seated-physical.json:52–84](evidence/m23-identical-seated-physical.json#L52-L84) · [evidence/m23-seated-timeout-mac-068.json:24–43](evidence/m23-seated-timeout-mac-068.json#L24-L43) · [evidence/m23-ready-seated-mac-108.json:20–26](evidence/m23-ready-seated-mac-108.json#L20-L26) · [evidence/m23-ready-seated-mac-108.json:61–67](evidence/m23-ready-seated-mac-108.json#L61-L67)

**Traffic continued after display idle began.** On 068 and 108, both temples acknowledged the restored grayscale frame. The saved Q25 HCI captures then show outbound ATT Write Commands on both links. On 068 the last controller ACL completions preceded the respective timeouts by **16.850 s left and 16.939 s right**. On 108 the gaps were **26.344 s and 26.462 s**. Write Commands have no ATT response. ACL completions do not timestamp the last successful over-the-air connection event. See the two local wire logs and binary captures below.

## Matched comparison and counterexamples

- **Seated:** Installed Rev 45 in Daily Mode held the original links for 210.121 seconds with zero presentations, then completed twelve stereo updates and sleep/wake. OpenCFW RAM pair 042 in Lab Mode completed those operations before idle and then dropped. Both used the same signed Faceclaw 9018 APK and scenes, LE 2M PHY, 15 ms interval, peripheral latency 1 and five-second supervision timeout. Firmware, app mode and workload order differed. Pair 041 separately reproduced the left-first loss, 105 ms apart. [evidence/m23-identical-seated-physical.json:4–84](evidence/m23-identical-seated-physical.json#L4-L84) · [evidence/m23-unattended-physical.json:48–67](evidence/m23-unattended-physical.json#L48-L67)
- **Worn:** The later matched Mac run is available. Rev 45 and RAM pair 066 both held their original encrypted links through roughly 210 seconds idle, twelve updates and wake. The wearer saw both RAM lenses go dark and return. Earlier undocked Trial 043 survived through 225.127 seconds. Seated Trials 039–040 also survived their observation windows. Trial 027 delivered a fresh stereo frame after physical redock, 182.304 seconds after authentication. Seating alone is insufficient. [evidence/m23-identical-undocked-mac.json:9–53](evidence/m23-identical-undocked-mac.json#L9-L53) · [HANDOFF.md:83–84](HANDOFF.md#L83-L84) · [RUNBOOK.md:1196–1198](RUNBOOK.md#L1196-L1198)
- **Separate failures:** Rev 45 startup showed an outbound Android SMP failure before encryption. Trials 007–008 reached a known 340-tick RAM-image cutoff. Mac pair 107 lost microphone groups while both encrypted links remained up. These controls have different signatures from the paired timeout. [evidence/m23-unattended-physical.json:7–15](evidence/m23-unattended-physical.json#L7-L15) · [HANDOFF.md:98–98](HANDOFF.md#L98-L98) · `evidence/m23-daily-journal-mono-mac-107.json:102–138` (Mac-local firmware commit `276ddac`; receipt lines 102, 119, 130 and 138).

## Two explanations that fit

1. **A shared seated condition disrupts both temple radios or their controller servicing.** The seated reproductions and worn passes favor this association. Trial 028 lost the left link 155.538 seconds after successful bilateral authentication while idle. Trial 029 lost it at 155.415 seconds despite periodic stereo frames and a bilateral ACK just 7.213 seconds earlier. Both hosts retained their handles. On the Mac, fresh temple advertisements also ceased. Against a specific SPI, interrupt or power diagnosis, Trial 030 decoded earlier disconnects and recorded clean receive diagnostics. Pair 108 successfully polled READY and completed SPI reads while the GPIO bit was pending and IRQ 59 disabled. All live 108 idle samples showed VBUS present. The retained rings ended at least about **0.73 s left and 2.12 s right** before the respective Q25 timeouts. The older 068 live samples ended about 7.4 s and 6.3 s early. Neither trace covers the temple controller at loss. [RUNBOOK.md:1204–1214](RUNBOOK.md#L1204-L1214) · [RUNBOOK.md:2819–2823](RUNBOOK.md#L2819-L2823) · [RUNBOOK.md:2835–2839](RUNBOOK.md#L2835-L2839)
2. **The Q25 controller stops servicing both connection schedules, or stops receiving both temples.** A common central fits the tight left/right spacing even as the first loss moved from about 182 to 117 seconds after session ready. A Q25 controller failure would not require a host disconnect command. Against a general Q25 idle timer, the same Q25 held seated Rev 45 at the same link settings and held worn OpenCFW. The independent Mac scanner also stopped receiving fresh temple telemetry, although scanner silence alone cannot establish that the transmitters stopped. No host capture shows the central's radio schedule directly. [RUNBOOK.md:2726–2732](RUNBOOK.md#L2726-L2732) · [RUNBOOK.md:2774–2776](RUNBOOK.md#L2774-L2776) · [RUNBOOK.md:2835–2839](RUNBOOK.md#L2835-L2839)

## Smallest separating observation — proposal only

Passively follow **one established left link** over the air across a seated recurrence. Confirm both directions are visible beforehand and that the sniffer stays synchronized through the five-second supervision window. Continued Q25 connection-event packets with disappearing temple replies favor the temple radio or its transmit path. Missing Q25 packets at expected events favor central scheduling. Continued exchanges in both directions through the Q25 timeout would point toward Q25 reception or controller accounting. Loss of sniffer synchronization makes the observation inconclusive.

## Source locations

Links above refer to the diagnostic receipts in this checkout. The historical source revision remains recorded in the analysis.

The following files are local to the Mac mini project. Line numbers refer to the text logs. The binary btsnoop files use packet timestamps instead of text line numbers.

**Mac pair 068**

- `$HOME/Documents/ChatGPT/OpenCFW/bench/build/m23-seated-trace-mac.FlOk3x/app.log`, lines 593–597
- `$HOME/Documents/ChatGPT/OpenCFW/bench/build/m23-seated-trace-mac.FlOk3x/seated-final-wire.jsonl`, lines 1724–1732
- `$HOME/Documents/ChatGPT/OpenCFW/bench/build/m23-seated-trace-mac.FlOk3x/seated-final-events.jsonl`, lines 1401–1402
- `$HOME/Documents/ChatGPT/OpenCFW/bench/build/m23-seated-trace-mac.FlOk3x/seated-final.btsnoop` (binary Q25 HCI capture)

**Mac pair 108**

- `$HOME/Documents/ChatGPT/OpenCFW/bench/build/m23-mac-ready.REgvXz/app.log`, lines 147–151
- `$HOME/Documents/ChatGPT/OpenCFW/bench/build/m23-mac-ready.REgvXz/seated-final-wire.jsonl`, lines 1631–1637
- `$HOME/Documents/ChatGPT/OpenCFW/bench/build/m23-mac-ready.REgvXz/seated-final-events.jsonl`, lines 1306–1307
- `$HOME/Documents/ChatGPT/OpenCFW/bench/build/m23-mac-ready.REgvXz/trace-summary.log`, lines 1–35
- `$HOME/Documents/ChatGPT/OpenCFW/bench/build/m23-mac-ready.REgvXz/seated-final.btsnoop` (binary Q25 HCI capture)
