# Faceclaw/44 compatibility inventory

The reference is Faceclaw profiler commit `2e4dd01677783826c582bd539341d579a7332b4e` and g2flash commit `e42c34b9505c73f06498ebf8fb451cf649a775b5`. The private phone pin `8daa61dc7cee3c03c54ce0a91fa02506951e7a06` carries the same 50 operations and image hashes. The base is Even G2 2.3.0.24. Offsets below are byte offsets within the complete EVENOTA package. The patched image advertises `Faceclaw/44`. The phone's minimum compatible patched revision is 40 and its one-message session start requires 44. [Faceclaw manifest](https://github.com/jimrandomh/faceclaw/blob/2e4dd01677783826c582bd539341d579a7332b4e/app/g2/firmware/cfw-patches.ts) · [g2flash source and manifest](https://github.com/jimrandomh/g2flash/tree/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches)

## Patch sites

The source column is relative to the pinned g2flash `patches/` directory. The implementation column describes the current standalone path or the work still required.

| EVENOTA offset | Effect | Source or entry point | Standalone implementation or dependency |
| --- | --- | --- | --- |
| `0x150e6b` | Keyboard DM queue recovery | `keyboard.c / keyboard_dm_alloc_entry` | Open. Preserve connect, pair and disconnect events under queue pressure. |
| `0x150ebb` | Keyboard ATT queue gaps | `keyboard.c / keyboard_att_alloc_entry` | Open. Report relay sequence gaps when queued reports are lost. |
| `0x286d49` | Keyboard SMP capability, request | `keyboard.c / keyboard_io_cap_entry` | Open. Limit KeyboardDisplay to the owned keyboard link. |
| `0x2876a3` | Keyboard SMP capability, response | `keyboard.c / keyboard_io_cap_entry` | Open. Apply the same ownership rule on the response path. |
| `0x1525f7` | Isolate keyboard peer from system dispatcher | `keyboard.c / keyboard_dispatch_entry` | Open. Route the keyboard link independently of phone and ring. |
| `0xff525` | Unfiltered, timestamped R1 ingress | `gesture_fwd.c / faceclaw_ring_receive` | Open. Supply the physical R1 transport, timestamps and lease ownership. |
| `0x15f0e9` | Route ANCS GATT completion | `ancs_relay.c / cfw_ancs_event` | Open. Feed completions from the standalone BLE host. |
| `0x15f0e3` | ANCS write event callback | `ancs_relay.c / cfw_ancs_event` | Open. Match the completion to its owning connection. |
| `0x15f0ff` | ANCS link up | `ancs_relay.c / cfw_ancs_open` | Open. Bind the relay to the phone's GATT connection. |
| `0x15f111` | ANCS link down | `ancs_relay.c / cfw_ancs_close` | Open. Tear down relay state and restore subscriptions. |
| `0x152f63` | ANCS companion service write callback | `ancs_relay.c / cfw_ancs_write` | Open. Implement the connection-bound EUS adapter. |
| `0xed2e9` | Early private transport / R1 bridge entry 1 | `gesture_fwd.c / faceclaw_input_bridge_received` | Partial. The lab forwards raw R1 reports from left to right over modeled UART0. The R1 accessory BLE ingress is open. |
| `0xed445` | Early private transport / R1 bridge entry 2 | `gesture_fwd.c / faceclaw_input_bridge_received` | Partial. Reuse the same ordered ingress path for each role. |
| `0xef27b` | Early private transport / R1 bridge entry 3 | `gesture_fwd.c / faceclaw_input_bridge_received` | Partial. The standalone lab verifies ordering on its UART0 input link. The stock display bridge and R1 accessory connection are separate paths. |
| `0x15cd9f` | Private SID interception before reassembly | `message_transport.c / cfw_receive_packet` | Partial. Standalone BLE and cfw-record.c handle the bounded Android subset. |
| `0x14ff47` | Enable LE 2M controller feature | `patch_compress.py / BLE_2M_SITE` | Open. Configure controller capability and verify the negotiated PHY on hardware. |
| `0x442fab` | Fast connection interval table | `patch_compress.py / BLE_FAST_INTERVAL_SITE` | Open. Measure intervals and throughput against the patched baseline. |
| `0x1021bf` | Force fast-link mode | `patch_compress.py / BLE_FORCE_FAST_SITE` | Open. Set the link policy independently of display, mic and sleep state. |
| `0x1025ef` | Classify an already-fast link | `ble_link.c / ble_classify_link` | Reuse the interval and latency rule with standalone connection data. |
| `0x113ef3` | Reserve the CFW context tail in stock TLSF | `cfw_context.c / ram_layout.h` | Replaced for current guest by its own BSS, stack and linker reservations. |
| `0x113f01` | Shrink stock LVGL arena | `patch_compress.py / ram_layout.h` | Stock-specific. Budget standalone buffers and allocator peaks directly. |
| `0x292807` | Move stock EvenHub arena | `patch_compress.py / ram_layout.h` | Stock-specific. Link each standalone surface and arena explicitly. |
| `0x2927ad` | Reduce stock EvenHub arena clear | `patch_compress.py / ram_layout.h` | Stock-specific. Standalone owns initialization of its regions. |
| `0x2927bd` | Reduce stock EvenHub TLSF pool | `patch_compress.py / ram_layout.h` | Stock-specific. Keep allocator details behind a standalone adapter. |
| `0x224463` | Adjust stock EvenHub heap accounting | `patch_compress.py / ram_layout.h` | Stock-specific. Measure standalone memory instead of inheriting the stock log. |
| `0x430dff` | Shorten stock LVGL non-cacheable MPU region | `patch_compress.py / ram_layout.h` | Open on physical hardware. Verify DMA cache coherency and MPU policy. |
| `0x130ce7` | Advertise the patched settings revision | `settings_ext.c / settings_send_wrapper` | Separate identities. Lab field 132 selects flat frames while field 100 continues to identify patched firmware. |
| `0x1303e7` | Framebuffer and wake lease settings | `settings_ext.c / settings_decode_wrapper` | Partial. session-controls.c handles leases, deferred CLAIM/READY, and bounded local fallback timing. |
| `0xee173` | Display start on wake | `settings_ext.c / faceclaw_display_start` | The guest implements an opt-in local fallback frame and the deferred wake contract. The production idle display and panel power policy are open. |
| `0xee233` | Display start on head-up | `settings_ext.c / faceclaw_display_start_headup` | The modeled head-up input reaches the Android callback, which sends CLAIM and READY to both temples. IMU-backed sensing is open. |
| `0xee0ff` | Forward idle tap, hold and release | `gesture_fwd.c / headup_gate` | The lab emits field 102 idle gestures and preserves the originating side. |
| `0xcac55` | Ring touch-down and tilt event routing | `gesture_fwd.c / gesture_ring_press_mode` | Open. Match source, timing and lease semantics against the baseline. |
| `0xcad4b` | Foreground press event | `gesture_fwd.c / gesture_press` | The GPIO27/IOM5 fixture now feeds the standalone touch producer and the Android event path. The complete raw gesture set remains open. |
| `0xcada7` | Long press and stock menu gate | `gesture_fwd.c / gesture_short_long` | Open. Keep Faceclaw action routing and source labels. |
| `0xcb113` | Foreground release event | `gesture_fwd.c / gesture_release` | Open. Preserve release and reconnect semantics. |
| `0x17f5a1` | Prevent stock UI writing the owned framebuffer | `settings_ext.c / faceclaw_evenai_display_entry` | Replaced in the lab by framebuffer ownership. Verify physical blank and wake. |
| `0x100b99` | Direct framebuffer copy, entry 1 | `zlib_glue.c / display_copy_hook` | Partial. display.c stages L8, and panel.c transfers A4 in Blackwall. The app still flattens scenes. |
| `0x100cd5` | Direct framebuffer copy, entry 2 | `zlib_glue.c / display_copy_hook` | Partial. Share the same publish path. Hardware DMA remains open. |
| `0x13429d` | Wear event on headset put on | `settings_ext.c / faceclaw_send_wear_event` | Modeled IOM5 proximity changes and the standalone packet shape are connected. |
| `0x134301` | Wear event on headset removed | `settings_ext.c / faceclaw_send_wear_event` | Open. Verify event while idle and across a phone reconnect. |
| `0x13fadd` | Sample-matched compass decode | `compass.c / compass_decode_capture` | Open. GAF input and standalone IMU calibration adapter needed. |
| `0x13f4d9` | Compass heading and diagnostics | `compass.c / compass_report_event` | Open. Match heading and sample metadata used by the app. |
| `0x13d9c9` | Preserve compass calibration while leased | `compass.c / compass_preserve_accuracy` | Open. Preserve calibration through sensor power and ownership changes. |
| `0x453e6b` | Append compiled extension blob | `build.py / patch_compress.py` | Replace stock injection with normal source compilation and explicit adapters. See feature inventory below. |
| `0xbe373` | Main component payload size | `patch_compress.py / build_patch_ops` | Stock packaging only. Define standalone release image boundaries. |
| `0x98` | Main component TOC size | `patch_compress.py / build_patch_ops` | Stock packaging only. Recovery and release tools own their metadata. |
| `0xbe3eb` | Main application preamble length | `patch_compress.py / build_patch_ops` | Stock packaging only. Standalone recovery specifies image length separately. |
| `0xbe3ef` | Main application preamble CRC-32 | `patch_compress.py / build_patch_ops` | Stock packaging only. Validate checksums on standalone artifacts. |
| `0x9c` | Main component TOC CRC32C | `patch_compress.py / build_patch_ops` | Stock packaging only. Preserve existing patched OTA behavior. |
| `0xbe377` | Main component subheader CRC32C | `patch_compress.py / build_patch_ops` | Stock packaging only. Preserve existing patched OTA behavior. |

## Features inside the appended extension

The extension is one patch operation but contains multiple features. Migrate source by interface. The pinned [stock ABI catalog](https://github.com/jimrandomh/g2flash/blob/e42c34b9505c73f06498ebf8fb451cf649a775b5/patches/stock_abi_230.json) identifies fixed addresses to replace before any source is linked into standalone. Review g2flash's GPL-3.0 terms and the licenses of any reused dependencies when porting code.

| Capability | Reuse candidate | Standalone coverage or dependency |
| --- | --- | --- |
| Ordered BLE transport, per-eye ACKs, recovery and compression | `message_transport.c`, `transport_compression.c`, phone `CfwTransport.kt` | `ble-session.c` and `cfw-record.c` cover the lab's Android settings and compressed records. Stock's 65,535-byte limit, repeat ACKs, full NACK recovery and peer forwarding remain open. |
| Session start, wake, and framebuffer ownership | `evenhub_enter.c`, `settings_ext.c`, protobuf field 101/102 formats | The lab has a prelude and bounded leases. The lab has modeled GPIO touch and wear ingress and field-101/102 wake control. Mode 34, resource retention across lease lapse, and independent power policy are open. |
| Raster drawing, display lists, and expressions | `draw.c`, `draw_expression.c`, `display_list.c`, `rle.c`, `texture_draw.c` | The phone currently composes each eye. Standalone accepts full-width RLE DRAW bands (26) and PRESENT (28). Retained lists, animations, general draw operators and surface lifetime are open. |
| Resources, glyphs, and cache allocation | `resource_cache.c`, `resource_cache.h`, `texture_draw.c`, phone cache state and resource encoding | Verify upload, eviction, compaction, stock-font alternatives, and reconnect behavior. The patched 320 KiB cache is a baseline measurement and has no dedicated counterpart in this lab. |
| Panel, brightness, and ambient light | `panel.c`, `brightness.c`, `als_sensor.c` and OpenCFW panel references | Standalone has GPU publication and both logical MSPI0 transfers. Panel read/write/pattern modes 23–25, mode 30 brightness, ALS telemetry, physical timing and power are open. |
| Diagnostics and maintenance | `debug.c`, mode 7 dispatch in `zlib_glue.c`, mode 11 cleanup | Lab rejects unsupported records or acknowledges its bounded probe as documented in the relevant test. Port the expected diagnostics snapshot, resource cleanup, transport counters and RAM telemetry. |
| Touch, R1 and wearable context | `gesture_fwd.c`, `ring_battery.c`, `settings_ext.c` | Blackwall exercises GPIO27/IOM5 touch, wear and UART0 relay of R1 input to the existing Android parser. The right temple also discovers and encrypts a simulated R1 link and relays legacy GATT notifications after glasses-role authorization. A ring double-tap woke both displays. Hardware input qualification is open. Phone-owned inputs retain the app's existing routes. Android fixtures exercised Neural Band wake and system menu actions, Wear text and back-button wake, and phone keyboard draft and submission on both virtual temples. |
| Microphone, heading, and beeper | `mic_control.c`, `compass.c`, command dispatch in `zlib_glue.c` | The opt-in microphone fixture passed field-103/104 controls and raw PCM receipt in Android. A modeled wake-word event reached the existing Even AI callback. The Android lab also acknowledged stock mixed-mic start and stop and decoded guest LC3 packets. The Android voice dialog also submitted a fixed local-provider transcript to Calculator after sending modeled microphone audio. Physical capture, guest LC3 encoding and keyword detection, and the IMU and beeper drivers are open. Test wake-word standby separately from streaming. |
| iOS ANCS and glasses-hosted keyboard | `ancs_relay.c`, `keyboard_core.h`, `keyboard.c` | Reuse protocol and state handling where practical. The right standalone temple reuses the g2flash keyboard core with its own HCI and ATT adapter. Faceclaw Android verified scan, Just Works Secure Connections, dynamic report discovery and report delivery alongside both phone links. ANCS, interactive HID pairing, bond retention and hardware verification remain open. |
| RAM layout, allocation, and persistent state | `ram_layout.h`, `cfw_context.c`, `malloc.c`, `memory.c` | The ELF owns startup RAM, frame buffers and the inflater arena. Standalone resource-budget, physical MPU/cache, persistent settings, and battery/RAM comparison remain open. |

## Phone compatibility boundary

The stock and patched onboarding routes use top-level settings field 100 for the firmware extension and nested fields 5/6 for stock versions. The lab accepts standalone flat display version 1 through top-level field 132 in an acknowledged settings reply. The lab requires a settings group and excludes replies that carry a patched extension or report stock versions. Unsupported capability values leave the existing path in control. The production onboarding screens still classify stock and patched firmware. Production standalone onboarding, agreement between the two temples' identities and capabilities, and unsupported-version messaging are follow-up work.

The lab patch keeps standalone state scoped to the current GATT session and uses the existing phone compositor and wire format. Verification covers separate and conflicting identities at the settings boundary, the unchanged patched onboarding tests, and building the lab APK. Milestone 11 records the earlier emulator reconnect and render proof. See [the runbook](../RUNBOOK.md#15-faceclaw-44-compatibility-inventory).
