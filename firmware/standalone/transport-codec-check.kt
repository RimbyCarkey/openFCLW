import com.faceclaw.app.CfwTransport
import com.faceclaw.app.CFW_MSG_PRESENT
import java.util.HexFormat

fun main(args: Array<String>) {
    val hex = HexFormat.of()
    val present = byteArrayOf(CFW_MSG_PRESENT.toByte())
    val input = hex.parseHex(args[0]).copyOfRange(12, 29)
    val output = hex.parseHex(args[1]).copyOfRange(12, 31)
    check(CfwTransport.frame(present, 0x39, 1, 23).single().contentEquals(input))
    val ack = CfwTransport.parseAcks(output)!!.single()
    check(!ack.nack && ack.streamId == 0x39 && ack.messageId == 0 && ack.lens == 1)
    check(ack.size == present.size && ack.checksum == CfwTransport.crc(present))
    println("Phone codec produced the identical PRESENT and accepted the emitted ACK")
}
