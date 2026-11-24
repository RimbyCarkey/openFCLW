"""Central-side wire expectations for the bounded cold-start BLE session."""
from uuid import UUID

SERVICE = UUID("00002760-08c2-11e1-9073-0e8ac72e5450").bytes[::-1]
WRITE = UUID("00002760-08c2-11e1-9073-0e8ac72e5401").bytes[::-1]
NOTIFY = UUID("00002760-08c2-11e1-9073-0e8ac72e5402").bytes[::-1]
AD = bytes.fromhex("0201061107") + SERVICE
HCI_SETUP = [
    "01030c00",
    "01010c080000000000000020",
    "010120080100000000000000",
    "0106200fa000a0000000000000000000000700",
    (bytes.fromhex("01082020") + bytes([len(AD)]) + AD.ljust(31, b"\x00")).hex(),
    "010a200101",
]


def scenario(acl, present, expected_ack, connection, fail_advertising):
    if fail_advertising:
        return [], {}

    inputs = [("connected", connection), ("before_subscription", present)]
    expected = {}

    def request(name, req, response):
        inputs.append((name, acl(0x2040, bytes.fromhex(req))))
        expected[name] = acl(0x40, response)

    request("mtu", "020002", bytes.fromhex("031700"))
    request("service", "100100ffff0028", bytes.fromhex("111440004600") + SERVICE)
    request("service_end", "104700ffff0028", bytes.fromhex("011047000a"))
    request("write_characteristic", "08400046000328", bytes.fromhex("09154100044200") + WRITE)
    request("notify_characteristic", "08420046000328", bytes.fromhex("09154400104500") + NOTIFY)
    request("characteristic_end", "08450046000328", bytes.fromhex("010845000a"))
    request("descriptor", "0446004600", bytes.fromhex("050146000229"))
    request("invalid_subscription", "1246000200", bytes.fromhex("0112460013"))
    request("subscribed", "1246000100", b"\x13")
    request("unsubscribed", "1246000000", b"\x13")
    inputs.append(("after_unsubscribe", present))
    request("resubscribed", "1246000100", b"\x13")
    inputs.append(("present", present))
    expected["present"] = expected_ack
    return inputs, expected


def validate(records, inputs, expected, fail_advertising):
    phases = ["initial", *(name for name, _ in inputs)]
    if records.keys() != set(phases):
        raise ValueError(f"Missing session phases: {records}")
    subscribed = False
    rejected = sent = 0
    wire = b""
    startup = len(HCI_SETUP) + 1  # Includes the initial vendor event.
    for index, name in enumerate(phases):
        record = records[name]
        if name in ("subscribed", "resubscribed"):
            subscribed = True
        elif name == "unsubscribed":
            subscribed = False
        if name in ("before_subscription", "after_unsubscribe"):
            rejected += 1
        if name in expected:
            wire = expected[name]
            sent += 1
        displayed = int(name == "present")
        # Each SPI frame has a header and payload. Advertising data uses two TX frames.
        exchanges = 2 * (startup + index + len(HCI_SETUP) + 1 + sent)
        guest = [int(not fail_advertising), startup + index, 0x40 if index else 0, rejected,
                 displayed, displayed, 5 if fail_advertising else 0]
        if (record["guest"] != guest or record["hci_setup"] != HCI_SETUP
                or record["reset_us"] < 1 or record["advertising"] != (index == 0 and not fail_advertising)
                or record["connected"] != bool(index) or record["subscribed"] != subscribed
                or record["startup_step"] != (startup - int(fail_advertising))
                or record["irq_pending"] or record["edges"] != startup + index or record["received"] != startup + index
                or record["sent"] != sent or record["wire_output"] != wire.hex()
                or record["spi_exchanges"] != exchanges or record["iom_commands"] != exchanges
                or record["gpu_completion_at_write"] != displayed or record["frames"] != displayed
                or record["completions"] != displayed or record["gpu_fault"] or record["gpu_rejections"]
                or record["blocked_mmio"] or record["fault_exception"]
                or any(record["architectural_faults"]) or record["halted"]):
            raise ValueError(f"{name} did not match the cold-start session contract: {record}")
