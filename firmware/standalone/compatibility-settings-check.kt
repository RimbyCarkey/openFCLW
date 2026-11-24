@file:JvmName("CompatibilitySettingsCheck")

package com.faceclaw.app

import java.util.HexFormat

fun main(args: Array<String>) {
    val hex = HexFormat.of()
    check(args.size == 4)
    for ((index, encoded) in args.withIndex()) {
        val acl = hex.parseHex(encoded)
        val parsed = BleProtocol.parseFrame(acl.copyOfRange(12, acl.size))
        check(parsed.ok && parsed.sid == 9 && parsed.msgSeq == 127 + index % 2)
        check(usesStandaloneFlatDisplay(parsed.pb) == (index >= 2))
        check(BleProtocol.parseSettingsFirmwareInfo(parsed.pb) == null)
    }

    fun reply(version: String = "", capability: Int? = null, stock: String = "", group: Boolean = true): ByteArray {
        val header = BleProtocol.encodeVarintField(1, 2) + BleProtocol.encodeVarintField(2, 127)
        val nested = if (stock.isEmpty()) byteArrayOf() else BleProtocol.encodeBytesField(5, stock.encodeToByteArray())
        val settings = if (group) BleProtocol.encodeBytesField(4, nested) else byteArrayOf()
        val extension = if (version.isEmpty()) byteArrayOf() else BleProtocol.encodeBytesField(100, version.encodeToByteArray())
        val standalone = if (capability == null) byteArrayOf() else BleProtocol.encodeVarintField(132, capability)
        // This fixture enters after settings acknowledgement, with two bytes reserved for the CRC.
        return header + settings + extension + standalone + byteArrayOf(0, 0)
    }

    val separate = listOf(
        reply("Faceclaw/44") to 44,
        reply("Faceclaw/39") to 39,
        reply("Faceclaw/45") to 45,
        reply("EVENCFW/22 img640") to -1,
        reply("OtherCFW/3") to -1,
        reply(stock = "2.3.0.24") to -1,
        reply("Faceclaw/44", 1) to 44,
        reply("OtherCFW/3", 1) to -1,
        reply(capability = 1, stock = "2.3.0.24") to -1,
    )
    for ((payload, expected) in separate) {
        check(!usesStandaloneFlatDisplay(payload))
        val info = checkNotNull(BleProtocol.parseSettingsFirmwareInfo(payload))
        check(info.faceclawRevision() == expected)
        check(info.isCompatible(40) == (expected >= 40))
        check((info.faceclawRevision() >= BleProtocol.SESSION_START_FIRMWARE_REVISION) == (expected >= 44))
    }

    for (payload in listOf(reply(capability = 0), reply(capability = 2), reply(capability = 1, group = false))) {
        check(!usesStandaloneFlatDisplay(payload))
        check(BleProtocol.parseSettingsFirmwareInfo(payload) == null)
    }

    println("4 firmware settings ACKs and 12 phone compatibility cases passed.")
}
