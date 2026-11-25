# G2 Bluetooth controller startup on hardware and Blackwall

The physical right G2 temple executed a 2,640-byte standalone ITCM build and advertised a scannable right-only identity. Two omissions in the Blackwall transport fixture let earlier guest code reach advertising in the model while it failed on hardware. The fixture routed SPI directly to its peer without checking the IOM6 data pin mux, and its transmit credit stayed fixed rather than returning the temporary zero credit observed on the controller.

## Test setup

- Physical right S200 temple, hardware revision 5 as reported over pogo, with the reviewed custom 2.3.2.14 recovery bootloader and Faceclaw Rev 44 installed. The left was excluded from every probe. The case was on 1.2.57.
- Blackwall at `0f6c94fbbb7681b48faecfa8566e692f874e8dd4` with Renode 1.17.0, the `stock24` board, and the `FaceclawTransportPeer` from `firmware/standalone/transport-peer.cs`. The test linked LLVM 23.1.5 output at ITCM `0x1000` and captured a DTCM report starting at `0x2007c000`.
- Each hardware image was loaded and checksum-verified in RAM. The case re-entered recovery after the one-time boot and read the retained report. Final stock-app version probe returned the installed Rev 44 base, 2.3.0.24. The recovery bootloader matched before and after. No image was flashed for these comparisons.

## Observations

| Probe | Physical right temple | Blackwall fixture |
| --- | --- | --- |
| Radio reset and SPI startup read with GPIO149 CS, GPIO93 reset, GPIO117 ready, and IOM6 enabled | Ready asserted and the IOM reported completion, but no RX bytes were present with GPIO61–63 unconfigured. The status snapshot was `0x2`, FIFO pointers `0x20002000`, interrupt status `0x1`, and command status `0x80`. Preloading the same transmit word ahead of the SPI command did not change the physical outcome. | The guest received header `c0 04` and controller event `04 ff 01 01` without configuring GPIO61–63. |
| Same probe with GPIO61 `0x1` for SCK, GPIO62 `0x1` for MOSI, and GPIO63 `0x10` for MISO input | Returned `c0 04` and `04 ff 01 01`. Status became `0x4`. | Still returned the same header and event. |
| Advertising setup with an assumed 32-byte transmit capacity | Three HCI commands completed. The 19-byte `LE Set Advertising Parameters` command stopped when the TX header supplied **16** bytes of space (`c0 10`). | The peer offered **32** bytes. |
| Honor the reported space and try the next fragment immediately | The next header returned `c0 00`. Setup stopped before enabling advertising. | A fixed 16-byte fixture allowed the fragmented command to complete. |
| Honor the reported space and poll after a valid zero-space header | Six HCI commands completed. The desktop heard `Faceclaw RAM Right` at −57 and −67 dBm. The subsequent scannable G2 test completed eight HCI commands, observed three zero-credit polls, and produced three distinct desktop RSSI samples with the expected manufacturer record. | A local fixture with 16-byte credit and one zero-credit header after a partial command completed the same command sequence. |

SysTick also differed in the first startup test. Blackwall delivered exception 15 while the minimal guest went directly to `WFI`. On hardware the startup marker survived but the timer fields were zero. A bounded active polling diagnostic observed `COUNTFLAG` and one natural SysTick on both. This establishes that the physical counter and interrupt work after handoff. It leaves open whether sleep clocks or report retention explain the original missing timer fields. [Physical timer evidence](../evidence/hardware-right-itcm-systick.json)

## Reproduce the model checks

1. Bind the pinned G2 board's IOM6 SPI and reset interfaces to `FaceclawTransportPeer` in cold-start mode, as `transport-smoke.py` does. Send the two-byte `81 00` request in full-duplex mode, then read the four-byte packet. Run once with GPIO61–63 left at reset and once with the settings in the table. Keep the clock and command order the same between runs.
2. For the credit check, set the peer capacity to 16 bytes. Have it advertise zero credit once when a command is partially sent, accept CS release without consuming any payload, and offer 16 bytes on the following header. The test guest must resume at the next byte, then match the HCI command-complete opcode and status. The scannable test also uses HCI opcodes `0x2005` and `0x2009` for the temporary address and scan response.
3. Read the DTCM report after startup. The final image reports stage 5, eight successful command completions, final opcode `0x200a`, and HCI status zero. Verify the actual scannable advertisement separately with a Bluetooth adapter. The host observed scan response name `Even G2_0_R_112233` and synthetic serial `FCRAMRIGHT0001`. Faceclaw's existing classifier recognized a right-only G2 row without a selectable pair.

The tested sources, linker script, flat binary, build map and emulator log are saved locally under `outputs/standalone-g2-q25-discovery`. The final flat image SHA-256 is `fedb9e88833207474c0107d665d6405ec7857c15d9c4bec3443e7258edd1865f`. To check pin-mux behavior in the model, route the G2 SPI peer through the documented GPIO61–63 functions and add both positive and missing-mux cases. For credit handling, a configurable sequence of reported credits would cover real controller flow control without imposing a particular timing model.

The pin settings and variable-credit handling can be checked against OpenCFW's reconstructed stock `ble-radio/display_ble_radio_power_config.c`, `ble-hci/display_ble_hci_radio_exchange_receive.c`, and `ble-hci/display_ble_hci_radio_tx_space.c`. [Pinned stock reconstruction](https://github.com/kalanihelekunihi/evenRealities-openCFW/tree/9c54a6b8a06e9ceaf279af62fe88ebe6652ed785/g2/src/apollo-main/ble)

The owner repeated the scannable test in a fresh RAM boot and saw the right-only entry on the physical Q25 in Faceclaw's Pair Glasses screen, with “Both arms must be heard before pairing.” The desktop captured the test identity independently. This confirms discovery and the single-temple pairing gate on Android hardware. Pairing remains a separate two-temple check.
