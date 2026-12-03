#!/usr/bin/env python3
"""Verify virtual GPIO/SPI connection ingress, Faceclaw PRESENT, and its ACK."""
import argparse
from binascii import crc_hqx
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import tarfile
import tempfile

import ble_session_fixture as cold
import compressed_fixture as compressed
from bond_mram_layout import BOND_START, initialize_bond_region
from smoke import BLACKWALL_COMMIT, RENODE_VERSION, build, output, output_env_version

HERE = Path(__file__).resolve().parent
DISPLAY = importlib.util.spec_from_file_location("display_smoke", HERE / "display-smoke.py")
display = importlib.util.module_from_spec(DISPLAY)
DISPLAY.loader.exec_module(display)
HANDLE = 0x40
STREAM = 0x39
PRESENT = bytes([28])
CONNECTION = bytes.fromhex("043e1301004000010011223344556618000000c80000")
CORDIO_SHA256 = "753c3fc589aefb6e89309500fea3b739fdfbae3b1cc069806be1231407897f13"


def build_transport(destination, sources, flags, archive, crypto_probe, pairing_session, bond_fixture, accessory_pairing, bond_mram=False):
    scene_flags = {HERE / "rev45-scene.c": ("-mfloat-abi=softfp", "-ffp-contract=off")}
    if archive is None:
        return build(destination, sources, flags, source_flags=scene_flags)
    with archive.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != CORDIO_SHA256:
            raise SystemExit("Expected the pinned Cordio source archive")
    with tempfile.TemporaryDirectory(prefix="faceclaw-cordio-src-") as scratch:
        with tarfile.open(archive) as source:
            source.extractall(scratch, filter="data")
        cordio = Path(scratch) / "stacks-3656312d"
        host = cordio / "ble-host/sources/stack"
        wsf = cordio / "wsf/sources/targets/baremetal"
        runtime = [wsf / f"wsf_{name}.c" for name in ("os", "timer", "cs", "buf", "msg", "queue", "assert")]
        headers = [HERE / "cordio-port", cordio / "wsf/include", cordio / "platform/include",
                   cordio / "ble-host/include", host / "cfg", host / "smp"]
        options = ["-DFACECLAW_CORDIO_PAIRING", "-DWSF_ASSERT_ENABLED=1", "-ffunction-sections", "-fdata-sections"]
        source_flags = scene_flags
        if crypto_probe:
            security = cordio / "ble-host/sources/sec/common"
            ecc = cordio / "thirdparty/uecc"
            runtime.extend((HERE / "cordio-crypto.c", security / "sec_main.c", security / "sec_aes.c",
                            security / "sec_cmac_hci.c", HERE / "cordio-p256-check.c", ecc / "uECC.c",
                            cordio / "wsf/sources/util/wstr.c", cordio / "wsf/sources/util/calc128.c"))
            headers.extend((security, ecc))
            options.extend(("-DFACECLAW_CORDIO_CRYPTO_PROBE", "-DuECC_CURVE=uECC_secp256r1", "-DuECC_ASM=0"))
            source_flags.update({path: ("-Wno-unused-parameter",) for path in
                                 (security / "sec_cmac_hci.c", ecc / "uECC.c")})
        if pairing_session:
            sources = [*sources, HERE / "cordio-session.c"]
            smp_sources = [host / "smp" / (name + ".c") for name in
                           ("smp_act", "smp_db", "smp_main", "smp_sc_act", "smp_sc_main", "smpr_sc_act", "smpr_sc_sm")]
            runtime.extend((*smp_sources, cordio / "wsf/sources/util/bda.c"))
            source_flags.update({path: ("-Wno-unused-parameter",) for path in smp_sources})
            headers.append(host / "dm")
            options.append("-DFACECLAW_CORDIO_SESSION")
        if accessory_pairing:
            sources = [*sources, HERE / "accessory-r1.c", HERE / "accessory-keyboard.c"]
            master_sources = [host / "smp" / (name + ".c") for name in
                              ("smpi_act", "smpi_sc_act", "smpi_sc_sm")]
            runtime.extend((*master_sources, host / "dm/dm_sec_master.c"))
            source_flags.update({path: ("-Wno-unused-parameter",) for path in master_sources})
            options.append("-DFACECLAW_ACCESSORY_PAIRING_FIXTURE")
        if bond_fixture:
            sources = [*sources, HERE / "cordio-bond-fixture.c"]
            options.append("-DFACECLAW_CORDIO_BOND_FIXTURE")
        link_flags = ("--gc-sections",)
        if bond_mram:
            sources = [*sources, HERE / "bond-mram.c"]
            options.append("-DFACECLAW_BOND_MRAM")
            link_flags += ("-T", str(HERE / "bond-mram.ld"))
        result = build(destination, [*sources, HERE / "cordio-pairing.c", *runtime,
                                     host / "dm/dm_sec_slave.c", host / "smp/smpr_act.c"],
                       [*flags, *options, *("-I" + str(path) for path in headers)], link_flags, source_flags)
        if bond_mram:
            initialize_bond_region(destination / "faceclaw.bin")
        return result


def checked(data):
    return data + struct.pack("<H", crc_hqx(data, 0xffff))


def acl(handle_flags, att):
    l2cap = struct.pack("<HH", len(att), 4) + att
    return b"\x02" + struct.pack("<HH", handle_flags, len(l2cap)) + l2cap


def present(handle=HANDLE, corrupt_record=False, corrupt_envelope=False):
    record = bytearray(checked(PRESENT))  # Place decoded CRC before the body.
    if corrupt_record:
        record[1] ^= 1
    tpl = bytearray(bytes([0xaa, 0x21, STREAM, 9, 1, 1, 0xf0, 0])
                    + checked(bytes([0xc1, 9, 1, 0]) + record[1:] + record[:1]))
    if corrupt_envelope:
        tpl[-1] ^= 1
    return acl(0x2000 | handle, bytes.fromhex("524200") + tpl)


def expected_ack():
    receipt = bytes([1, STREAM, 0, 0, 1, 1, 0]) + checked(PRESENT)[1:]
    tpl = bytes.fromhex("aa12000b0101f000") + checked(receipt)
    return acl(HANDLE, bytes.fromhex("1b4500") + tpl)


def validate(records, destination, inputs):
    guest = [1, 0, 0, 0, 0, 0, 0]
    expected = {"initial": guest.copy()}
    for index, (name, _) in enumerate(inputs, 1):
        guest[1] = index
        if name == "connected":
            guest[2] = HANDLE
        elif name == "present":
            guest[4:6] = [1, 1]
        else:
            guest[3] += 1
        expected[name] = guest.copy()

    if records.keys() != expected.keys():
        raise ValueError(f"Missing transport phases: {list(records)}")
    for index, (name, state) in enumerate(expected.items()):
        record = records[name]
        sent = int(name == "present")
        exchanges = 2 * (index + sent)
        if (record["guest"] != state or record["edges"] != index or record["irq_pending"]
                or record["received"] != index or record["sent"] != sent
                or record["spi_exchanges"] != exchanges or record["iom_commands"] != exchanges
                or record["wire_output"] != (expected_ack().hex() if sent else "")
                or record["gpu_completion_at_write"] != sent or record["frames"] != sent
                or record["completions"] != sent or record["gpu_fault"] or record["gpu_rejections"]
                or record["blocked_mmio"] or record["fault_exception"]
                or any(record["architectural_faults"]) or record["halted"]):
            raise ValueError(f"{name} did not match the transport contract: {record}")

    return validate_frame(records, destination)


def validate_frame(records, destination):
    width, height = display.WIDTH, display.HEIGHT
    pattern = bytearray(width * height)
    for left, top, right, bottom in ((48, 40, 240, 112), (336, 152, 528, 248)):
        for y in range(top, bottom):
            pattern[y * width + left:y * width + right] = bytes([255]) * (right - left)
    raw = (destination / "present.raw").read_bytes()
    if records["present"]["size"] != [width, height] or raw != pattern:
        raise ValueError("PRESENT pixels did not match the expected display pattern")
    (destination / "present.png").write_bytes(display.png(raw))
    return hashlib.sha256(raw).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blackwall", type=Path)
    parser.add_argument("--renode", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--build-only", action="store_true", help="build the transport image without starting Renode")
    parser.add_argument("--cold-start", action="store_true", help="exercise radio reset and GATT setup")
    parser.add_argument("--fail-advertising", action="store_true", help="reject HCI advertising enable")
    parser.add_argument("--live-hci-port", type=int, help="use the Android emulator localhost H4 controller")
    parser.add_argument("--right-present-ack-delay-ms", type=int, default=0,
                        help="delay the first right PRESENT ACK in the live emulator bridge")
    parser.add_argument("--live-seconds", type=int, default=120)
    parser.add_argument("--measure-stack", action="store_true", help="report a guest stack watermark during live HCI")
    parser.add_argument("--pair-serials", nargs=2, metavar=("RIGHT", "LEFT"),
                        help="provision the two virtual temples for Android discovery")
    parser.add_argument("--pairing-probe", action="store_true", help="trace real Android SMP initiation without bonding")
    parser.add_argument("--cordio-archive", type=Path, help="run the pairing probe through pinned Cordio scheduling")
    parser.add_argument("--cordio-crypto-probe", action="store_true", help="verify controller random and AES via Cordio")
    parser.add_argument("--cordio-session", action="store_true", help="exercise a volatile Cordio Secure Connections session")
    parser.add_argument("--cordio-bond-fixture", action="store_true", help="retain a Cordio bond in emulated storage")
    parser.add_argument("--cordio-bond-mram", action="store_true", help="run the Apollo510 MRAM backend under Blackwall")
    parser.add_argument("--battery-fixture", action="store_true", help="accept modeled battery samples in live HCI")
    parser.add_argument("--touch-gpio", action="store_true", help="exercise GPIO27 and IOM5 touch ingress")
    parser.add_argument("--input-fixture", action="store_true", help="inject modeled idle gestures")
    parser.add_argument("--accessory-link-fixture", action="store_true", help="exercise an independent central link")
    parser.add_argument("--accessory-pairing-fixture", action="store_true", help="encrypt the accessory link with Cordio")
    parser.add_argument("--zlib-source", type=Path, help="run the compressed-record fixture with pinned zlib")
    parser.add_argument("--ack-history-mtu", type=int, choices=(23, 29, 64),
                        help="verify bounded ACK history at the supplied fixture ATT MTU")
    parser.add_argument("--hci-read-retry", action="store_true",
                        help="inject read-header errors and post-header READY loss")
    parser.add_argument("--fast-link-request", action="store_true",
                        help="verify one Rev 45 L2CAP timing request in the HCI fixture")
    args = parser.parse_args()
    if (args.ack_history_mtu or args.hci_read_retry or args.fast_link_request) and (not args.zlib_source or args.cold_start):
        parser.error("Bluetooth parity checks use the already-ready compressed fixture")
    if args.cordio_archive and not (args.pairing_probe or args.accessory_pairing_fixture):
        parser.error("--cordio-archive requires a phone or accessory pairing fixture")
    if args.cordio_crypto_probe and not args.cordio_archive:
        parser.error("--cordio-crypto-probe requires --cordio-archive")
    if args.cordio_session and not args.cordio_crypto_probe:
        parser.error("--cordio-session requires --cordio-crypto-probe")
    if args.cordio_bond_mram and not (args.cordio_bond_fixture and args.live_hci_port):
        parser.error("--cordio-bond-mram requires --cordio-bond-fixture and live HCI")
    if args.cordio_bond_fixture and not args.cordio_session:
        parser.error("--cordio-bond-fixture requires --cordio-session")
    if args.pairing_probe and (not args.pair_serials or args.pair_serials[0] != args.pair_serials[1]):
        parser.error("--pairing-probe requires two matching --pair-serials")
    if args.right_present_ack_delay_ms and not (args.live_hci_port and args.zlib_source
                                                and 1 <= args.right_present_ack_delay_ms <= 15000):
        parser.error("right PRESENT ACK delay requires live HCI, zlib, and a delay of 1–15000 ms")
    if args.battery_fixture and not args.live_hci_port:
        parser.error("--battery-fixture requires live HCI")
    if args.accessory_link_fixture and not args.input_fixture:
        parser.error("--accessory-link-fixture requires --input-fixture")
    if args.accessory_pairing_fixture and (not args.cordio_session or not args.accessory_link_fixture
                                          or args.pairing_probe or args.cordio_bond_fixture):
        parser.error("--accessory-pairing-fixture requires the Cordio session and accessory link")
    if args.input_fixture and not (args.live_hci_port and args.pair_serials):
        parser.error("--input-fixture requires live HCI and --pair-serials")
    if args.pair_serials and (not args.live_hci_port or
                             not all(re.fullmatch(r"[A-Z0-9]{14}", serial) for serial in args.pair_serials)):
        parser.error("--pair-serials requires live HCI and two 14-character uppercase alphanumeric serials")
    if args.zlib_source and args.cold_start and not args.live_hci_port:
        parser.error("the compressed-record fixture requires an already-ready or live controller")
    if args.live_hci_port is not None and not (
            args.cold_start and not args.fail_advertising and 1 <= args.live_hci_port <= 65535
            and 0 <= args.live_seconds <= 600):
        parser.error("live HCI requires --cold-start, a valid port, and 0–600 seconds (zero runs until stopped)")
    if args.measure_stack and not args.live_hci_port:
        parser.error("--measure-stack requires live HCI")
    if args.fail_advertising and not args.cold_start:
        parser.error("--fail-advertising requires --cold-start")
    blackwall = (args.blackwall or HERE.parents[2] / "blackwall").resolve()
    if output("git", "-C", str(blackwall), "rev-parse", "HEAD").strip() != BLACKWALL_COMMIT:
        raise SystemExit(f"Expected Blackwall {BLACKWALL_COMMIT}")
    subprocess.run(["git", "-C", blackwall, "diff", "--quiet", "HEAD", "--", "models/stock24"], check=True)
    renode = (args.renode or blackwall / ".git/local/runtime/renode").resolve()
    destination = args.output.resolve()
    destination.mkdir(parents=True)
    env = dict(os.environ, XDG_CONFIG_HOME=str(destination / "config"))
    if not args.build_only and f"Renode v{RENODE_VERSION}" not in output_env_version(renode, env):
        raise SystemExit(f"Expected Renode {RENODE_VERSION}")

    model = blackwall / "models/stock24"
    strict_source = (model / "strict.cs").read_text()
    (destination / "nema-prologue.h").write_text(display.model_prologue(strict_source))
    sources = [HERE / "display.c", HERE / "transport.c"]
    flags = ["-DFACECLAW_TRANSPORT_SMOKE", "-I", str(destination)]
    if args.ack_history_mtu:
        flags.extend(("-DFACECLAW_ACK_HISTORY", f"-DFACECLAW_ACK_HISTORY_TEST_MTU={args.ack_history_mtu}"))
    if args.hci_read_retry:
        flags.append("-DFACECLAW_HCI_READ_RETRY")
    if args.fast_link_request:
        flags.append("-DFACECLAW_FAST_LINK_REQUEST")
    if args.measure_stack:
        flags.append("-DFACECLAW_STACK_WATERMARK")
    if args.touch_gpio:
        sources.append(HERE / "touch-input.c")
        flags.append("-DFACECLAW_TOUCH_GPIO")
    if args.cold_start:
        sources.append(HERE / "ble-session.c")
        flags.append("-DFACECLAW_COLD_START")
        if args.live_hci_port:
            flags.append("-DFACECLAW_LIVE_HCI")
            if args.pair_serials:
                flags.append("-DFACECLAW_PAIR_DISCOVERY")
            if args.pairing_probe:
                flags.append("-DFACECLAW_PAIRING_PROBE")
                sources.append(HERE / "ble-pairing-probe.c")
            if args.battery_fixture:
                flags.append("-DFACECLAW_BATTERY_FIXTURE")
            if args.input_fixture:
                flags.append("-DFACECLAW_INPUT_FIXTURE")
                sources.extend((HERE / "input-peer.c", HERE / "mic-stream.c"))
            if args.accessory_link_fixture:
                flags.append("-DFACECLAW_ACCESSORY_LINK_FIXTURE")
                sources.append(HERE / "accessory-link.c")
            sources.append(HERE / "session-controls.c")
    if args.zlib_source:
        zlib = args.zlib_source.resolve()
        revision = output("git", "-C", str(zlib), "rev-parse", "HEAD").strip()
        if revision != compressed.REVISION:
            parser.error(f"expected zlib at {compressed.REVISION}")
        subprocess.run(["git", "-C", zlib, "diff", "--quiet", "HEAD"], check=True)
        sources.append(HERE / "cfw-record.c")
        if args.live_hci_port:
            sources.extend((HERE / "flat-scene.c", HERE / "rev45-scene.c", HERE / "scene-session.c"))
            flags.extend(("-DFACECLAW_APP_DISPLAY", "-DFACECLAW_SCENE_ROW_OBSERVATION"))
        else:
            sources.append(HERE / "session-controls.c")
        sources.extend(zlib / name for name in compressed.SOURCES)
        flags.extend(("-DFACECLAW_COMPRESSED", "-DZ_SOLO", "-DNO_GZIP", "-I", str(zlib)))
    flat, ram = build_transport(destination, sources, flags, args.cordio_archive, args.cordio_crypto_probe,
                                args.cordio_session, args.cordio_bond_fixture, args.accessory_pairing_fixture,
                                args.cordio_bond_mram)
    if args.build_only:
        print(flat)
        return
    inputs = [
        ("before_connect", present()),
        ("connected", CONNECTION),
        ("wrong_handle", present(HANDLE + 1)),
        ("bad_envelope_crc", present(corrupt_envelope=True)),
        ("bad_record_crc", present(corrupt_record=True)),
        ("present", present()),
    ]
    expected = {}
    if args.cold_start:
        inputs, expected = cold.scenario(acl, present(), expected_ack(), CONNECTION, args.fail_advertising)
    if args.zlib_source and not args.live_hci_port:
        inputs, expected = compressed.scenario(acl, CONNECTION, args.ack_history_mtu, args.hci_read_retry)
    wire_inputs = [(name, packet.hex()) for name, packet in inputs]
    log = destination / "transport.log"
    with tempfile.TemporaryDirectory(prefix="faceclaw-transport-", dir="/tmp") as temporary:
        scratch = Path(temporary)
        temporary_files = scratch / "renode-temp"
        temporary_files.mkdir()
        env["TMPDIR"] = str(temporary_files)
        # Use the pinned board unchanged except for its controller peer and wiring.
        board = (model / "board.repl").read_text()
        for name in ("em9305_reset", "spi_header", "runtime_link"):
            board, count = re.subn(rf"(?m)^{name}:.*\n(?:[ \t]+[^\n]*\n)*", "", board)
            if count != 1:
                raise ValueError(f"Expected one Blackwall device named {name}")
        board = board.replace("em9305Reset: em9305_reset", "em9305Reset: transport_peer")
        board = board.replace("spiWordPeer: spi_header", "spiWordPeer: transport_peer")
        board += "\ntransport_peer: Miscellaneous.FaceclawTransportPeer @ none\n"
        if args.ack_history_mtu:
            board += "    assembleFixtureAcl: true\n"
        if args.cold_start:
            board += "    coldStart: true\n"
            if args.live_hci_port:
                board += "    externalController: true\n"
            if args.fail_advertising:
                board += "    failedOpcode: 0x200a\n"
        if args.cordio_bond_mram:
            board += ("\nbond_rom_code: Memory.MappedMemory @ sysbus 0x0200f000\n    size: 0x1000\n"
                      "\nbond_rom: Miscellaneous.FaceclawBondMramModel @ sysbus 0x27000000\n"
                      f"    cpu: cpu\n    journalStart: {BOND_START:#x}\n")
            anchor = "Add(0x4002036c,0x0);"
            if strict_source.count(anchor) != 1:
                raise ValueError("Expected the pinned Blackwall HAL storage model")
            strict_source = strict_source.replace(anchor, anchor +
                "\n            Add(0x40014008,0,0,0xc3);\n            Add(0x40014024,0,0);")
            strict_source += "\n" + (HERE / "bond-mram-model.cs").read_text()
        elif args.cordio_bond_fixture:
            board += "\nbondstore: Memory.MappedMemory @ sysbus 0x27000000\n    size: 0x1000\n"
        if args.touch_gpio:
            anchor = "    eventPointerProbe: true\n"
            if board.count(anchor) != 1:
                raise ValueError("Expected the pinned IOM5 touch peer")
            board = board.replace(anchor, anchor + "    reusableEventFrames: true\n")
            peer_class = strict_source.index("class BlackwallIomRegisterProbe")
            start = strict_source.rindex("namespace ", 0, peer_class)
            end = strict_source.index("\nnamespace ", peer_class)
            strict_source = (strict_source[:start]
                             + (blackwall / "tools/renode-iom-register-probe.cs").read_text()
                             + strict_source[end:])
        (scratch / "board.repl").write_text(board)
        (scratch / "strict.cs").write_text(strict_source + "\n" + (HERE / "transport-peer.cs").read_text())
        (scratch / "image.bin").symlink_to(flat)
        (scratch / "output").symlink_to(destination, target_is_directory=True)
        elf = destination / "faceclaw.elf"
        touch_symbols = (
            {name: display.symbol(elf, name) for name in ("touch_frames_read", "touch_invalid_frames", "touch_last_result")}
            if args.touch_gpio else {}
        )
        cold_symbols = ""
        if args.cold_start:
            cold_symbols = (
                f"STARTUP_STEP = {display.symbol(elf, 'ble_startup_step')}\n"
                f"SUBSCRIBED = {display.symbol(elf, 'ble_notifications_enabled')}\n"
            )
        control_symbol = ""
        if args.live_hci_port:
            control_symbol = (
                f"CONTROL_STATE = {display.symbol(elf, 'control_state')}\n"
                f"INGRESS_READY = {display.symbol(elf, 'transport_accepting_ingress')}\n"
            )
        scene_symbol = display.symbol(elf, 'scene_next_row') if args.live_hci_port and args.zlib_source else 0
        battery_symbol = display.symbol(elf, "battery_fixture") if args.battery_fixture else 0
        input_sample_symbol = display.symbol(elf, "input_sample") if args.input_fixture else 0
        ring_input_symbol = display.symbol(elf, "ring_input_fixture") if args.input_fixture else 0
        mic_input_symbol = display.symbol(elf, "mic_input_fixture") if args.input_fixture else 0
        accessory_target = display.symbol(elf, "accessory_target") if args.accessory_link_fixture else 0
        accessory_handle = display.symbol(elf, "accessory_handle") if args.accessory_link_fixture else 0
        cordio_symbol = display.symbol(elf, "cordio_observation") if args.cordio_archive else 0
        stack_bounds = tuple(display.symbol(elf, name) for name in ("bss_end", "stack_top")) if args.measure_stack else None
        crypto_symbol = display.symbol(elf, "cordio_crypto_observation") if args.cordio_crypto_probe else 0
        (scratch / "observe.py").write_text(
            f"TOUCH_SYMBOLS = {touch_symbols!r}\n"
            f"OUTPUT = {str(scratch / 'output')!r}\n"
            f"REPORT = {display.symbol(elf, 'transport_report')}\n"
            f"BOOT_REPORT = {display.symbol(elf, 'report')}\n"
            f"COLD_START = {args.cold_start}\n" + cold_symbols + control_symbol +
            f"HCI_READ_RETRY = {args.hci_read_retry}\n"
            f"FAST_LINK_REQUEST = {args.fast_link_request}\n"
            f"INPUTS = {wire_inputs!r}\n"
            f"SCENE_ROWS = {scene_symbol}\n"
            f"LIVE_HCI_PORT = {args.live_hci_port!r}\n"
            f"STACK_BOUNDS = {stack_bounds!r}\n"
            f"PAIR_DISCOVERY = {bool(args.pair_serials)}\n"
            f"BATTERY_SAMPLE = {battery_symbol}\n"
            f"INPUT_SAMPLE = {input_sample_symbol}\n"
            f"RING_INPUT = {ring_input_symbol}\n"
            f"MIC_INPUT = {mic_input_symbol}\n"
            f"ACCESSORY_TARGET = {accessory_target}\n"
            f"ACCESSORY_HANDLE = {accessory_handle}\n"
            f"CORDIO_REPORT = {cordio_symbol}\n"
            f"CRYPTO_REPORT = {crypto_symbol}\n"
            f"CORDIO_SESSION = {args.cordio_session}\n"
            f"BOND_FIXTURE = {args.cordio_bond_fixture}\n"
            f"BOND_REPORT = {display.symbol(elf, 'bond_store_report') if args.cordio_bond_fixture else 0}\n"
            f"BOND_MRAM = {args.cordio_bond_mram}\n"
            f"BOND_ADDRESS = {BOND_START if args.cordio_bond_mram else 0x27000000}\n"
            f"RIGHT_PRESENT_ACK_DELAY_MS = {args.right_present_ack_delay_ms}\n"
            f"LIVE_SECONDS = {args.live_seconds}\n" + (HERE / "transport-observe.py").read_text()
            + ((HERE / "live-hci-observe.py").read_text() if args.live_hci_port else "")
        )
        recipe = scratch / "transport.resc"
        machines = ("right", "left") if args.live_hci_port else ("faceclaw-transport",)
        provisioning = {}
        if args.pair_serials:
            address = display.symbol(elf, "board_identity")
            for name, serial in zip(machines, args.pair_serials):
                identity = scratch / (name + "-identity.bin")
                identity.write_bytes((name[0].upper() + serial).encode("ascii"))
                provisioning[name] = f"sysbus LoadBinary @{identity} {address:#x}\n"
        configuration = "".join(f"""mach create "{name}"
machine LoadPlatformDescription @{scratch}/board.repl
sysbus LoadBinary @{scratch}/image.bin 0x438000
{provisioning.get(name, '')}cpu VectorTableOffset 0x438000
""" for name in machines)
        recipe.write_text(f"""include @{scratch}/strict.cs
{configuration}{"logLevel 2" if args.live_hci_port else ""}
include @{scratch}/observe.py
quit
""")
        command = [renode, "--disable-gui", "--console", "-p", "-e", f"include @{recipe}"]
        with log.open("w") as handle, subprocess.Popen(
            command, env=env, stdin=subprocess.PIPE, stdout=handle, stderr=subprocess.STDOUT,
        ) as process:
            # Redirecting the Renode console to EOF makes its input thread
            # repeatedly enqueue empty lines while a long script runs.
            try:
                timeout = (args.live_seconds + 30) if args.live_hci_port else 60
                if args.live_hci_port and args.live_seconds == 0:
                    timeout = None
                status = process.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                raise
            if status:
                raise subprocess.CalledProcessError(status, command)

    if args.live_hci_port:
        trace = log.read_text()
        if not (destination / "addresses.json").exists() or "There was an error executing command" in trace:
            raise SystemExit(f"Live HCI bridge failed. See {log}")
        print(log)
        return

    matches = re.findall(r"^FACECLAW_TRANSPORT (.+)$", log.read_text(), re.M)
    if len(matches) != 1:
        raise SystemExit(f"Missing transport observation. See {log}")
    records = json.loads(matches[0])
    if args.cold_start:
        cold.validate(records, inputs, expected, args.fail_advertising)
        frame_hash = None if args.fail_advertising else validate_frame(records, destination)
    elif args.zlib_source:
        compressed.validate(records, inputs, expected, acl, args.ack_history_mtu,
                            args.hci_read_retry, args.fast_link_request)
        frame_hash = validate_frame(records, destination)
    else:
        frame_hash = validate(records, destination, inputs)
    evidence = destination / "transport.json"
    receipt = dict(
        blackwall_commit=BLACKWALL_COMMIT, renode=RENODE_VERSION,
        image_sha256=hashlib.sha256(flat.read_bytes()).hexdigest(), static_ram_bytes=ram,
        frame_sha256=frame_hash, inputs=dict(wire_inputs), phases=records,
    )
    if args.touch_gpio:
        matches = re.findall(r"^FACECLAW_TOUCH (.+)$", log.read_text(), re.M)
        if len(matches) != 1:
            raise ValueError(f"Missing GPIO27/IOM5 observation. See {log}")
        touch_cases = json.loads(matches[0])
        expected_touch = [
            [1, 0, 0x20101, 1, 4, 0, False],
            [2, 0, 0x0010e, 2, 8, 1, False],
            [3, 1, 0, 3, 12, 2, False],
            [4, 1, 0x10111, 4, 16, 3, False],
        ]
        if touch_cases != expected_touch:
            raise ValueError(f"Unexpected GPIO27/IOM5 readback: {touch_cases!r}")
        receipt["touch_gpio"] = touch_cases
    if args.zlib_source:
        receipt["zlib_commit"] = compressed.REVISION
        receipt["fixture_zlib_version"] = compressed.zlib.ZLIB_RUNTIME_VERSION
    if args.ack_history_mtu:
        receipt["ack_history_fixture_att_mtu"] = args.ack_history_mtu
    if args.hci_read_retry:
        receipt["hci_read_retry_fixture"] = True
    if args.fast_link_request:
        receipt["fast_link_request_fixture"] = True
    evidence.write_text(json.dumps(receipt, indent=2, sort_keys=True) + "\n")
    print(evidence)


if __name__ == "__main__":
    main()
