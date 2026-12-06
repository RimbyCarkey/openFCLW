# BLE recovery staging trial

This build runs from ITCM on the right temple after explicit selection by
the USB case. It advertises a separate BLE address and the name
`openFCLW R OTA`. The normal board-diagnostics beacon remains
nonconnectable. The OTA build has no persistent-install command. The
panel, peer UART and normal Faceclaw GATT session stay inactive.

The recovery service has one characteristic with read and write-request
properties. A read returns protocol version, transfer state and received
length. The wire format uses little-endian integers. The messages are
begin (1, package length), chunk (2, offset and bytes), finish (3), and
discard (4). Chunk offsets must be consecutive. A disconnect, idle timeout
or discard clears the staged bytes. Verification also clears them after
recording the result. The mode stops accepting traffic after a bounded
window.

A package has a 12-byte header, 8 to 65,536 image bytes and a 64-byte
ECDSA P-256 signature. The header contains `OFU1`, the target side, three
zero bytes and the image length. SHA-256 covers the header and entire image.
The public key is compiled into the ITCM build. The signing key stays
local. Connecting to the GATT service does not establish trust in a package.

## Build and emulate

Use the pinned [firmware toolchain](../../../../TOOLCHAIN.md) and
dependencies from the [bench guide](../README.md). Use a fresh output
directory. The signer and test runner require Python's `cryptography`
package. The Linux hardware client requires Bleak and BlueZ.

```bash
recovery=firmware/standalone/hardware/recovery-ble
stereo=firmware/standalone/hardware/stereo
python3 "$recovery/client.py" keygen "$work/private.pem" "$work/public.bin"
python3 "$stereo/build.py" --output "$work/images" --zlib-source "$zlib" \
  --cordio-archive "$cordio" --pair-index 128 --no-ambient-live \
  --no-forced-disconnect --right-ble-recovery-key "$work/public.bin"
python3 "$recovery/check.py" --renode "$renode" --firmware "$work/images/right" \
  --image "$nor_free_image" --key "$work/private.pem"
```

The emulator runs the actual ARM ITCM binary with modeled controller
traffic. It checks fragmented HCI delivery, a signed image, tampering,
a signed wrong-side image, an early finish, an offset error, a
disconnect and an idle timeout. It compares all 4 MiB of emulated
MRAM with the initial contents.

## Right-only RAM bench

Verify the right image hash, linker map and USB recovery pins before
loading it. Confirm the ELF links no NOR, littlefs or MSPI routines.
Use a NOR-free signed payload and the case procedure for one ITCM boot.
Keep the left route idle. The client discovers and connects to the
recovery address from the manifest without pairing. It reads progress
before disconnecting, checks zero progress after reconnect and verifies
a fresh transfer.

```bash
python3 "$recovery/client.py" pack "$nor_free_image" "$work/private.pem" "$work/test.ofu"
python3 "$recovery/client.py" test "$right_recovery_address" "$work/test.ofu"
```

Read `physical_recovery_ble_report` over the right case route and release
the installed boot. The report holds six little-endian words for state,
received bytes, verified packages, rejected packages, interrupted
transfers and last verified image size. For the bench fixture, the
expected report after the client completes is `2, 0, 1, 0, 1, image_size`.

The separate [persistent OTA profile](persistent/README.md) uses the same
signed package in a provisioned two-slot MRAM layout. That profile has
only been exercised in Renode. Either mode requires BLE controller startup.
