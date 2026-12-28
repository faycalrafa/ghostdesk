package com.ghostdesk.android

import com.ghostdesk.android.nearby.Invite
import com.ghostdesk.android.nearby.InviteEp
import com.ghostdesk.android.nearby.InviteNode
import com.ghostdesk.android.ui.qr.qrInPixels
import com.google.zxing.qrcode.decoder.ErrorCorrectionLevel
import com.google.zxing.qrcode.encoder.Encoder
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.long
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/** The code of R13 against the fixture that the Linux test reads too. */
class InviteTest {
    private val fixture = Json.parseToJsonElement(javaClass.getResource("/invite.json")!!.readText()).jsonObject

    private fun JsonObject.word(key: String) = getValue(key).jsonPrimitive.content
    private fun ep(text: String) = InviteEp(text.substringBefore(':'), text.substringAfter(':').toInt())
    private fun invite(of: JsonObject) = Invite(
        of.word("id"), of.getValue("at").jsonPrimitive.long, of.word("user"), of.word("name"),
        of.getValue("ep").jsonArray.map { ep(it.jsonPrimitive.content) },
        of.getValue("node").jsonArray.map { InviteNode(it.jsonObject.word("id"), ep(it.jsonObject.word("ep"))) }
    )

    @Test
    fun writesAndReadsTheHostsText() {
        for (case in fixture.getValue("made").jsonArray.map { it.jsonObject }) {
            val out = invite(case.getValue("out").jsonObject)
            val text = case.word("text")
            assertEquals(case.word("what"), text, Invite.text(invite(case.getValue("in").jsonObject)))
            assertEquals(case.word("what"), out, Invite.parse(text))
            assertEquals(out, Invite.parse(" " + text.chunked(40).joinToString("\n ") + "\r\n"))
        }
    }

    @Test
    fun refusesWhatIsNotAWholeRightCode() {
        for (case in fixture.getValue("refused").jsonArray.map { it.jsonObject }) {
            assertNull(case.word("what"), Invite.parse(case.word("text")))
        }
        for (bad in listOf("", "lightsout://me/", "lightsout://me/!!!!", "lightsout://add?v=1")) assertNull(bad, Invite.parse(bad))
    }

    @Test
    fun theSearchGetsThePublicAddressesAndNodesOnly() {
        val record = invite(fixture.getValue("made").jsonArray.first().jsonObject.getValue("out").jsonObject).record()
        assertEquals(listOf("203.0.113.7:40111"), record.endpoints.map { InviteEp.of(it).run { "$ip:$port" } })
        assertEquals(listOf("a1".repeat(16)), record.nodes)
    }

    @Test
    fun aCodeIsReadOutOfPixelsAlsoInverted() {
        val text = fixture.getValue("made").jsonArray.first().jsonObject.word("text")
        val matrix = Encoder.encode(text, ErrorCorrectionLevel.L).matrix
        val side = (matrix.width + 8) * 4
        for ((dark, light) in listOf(BLACK to WHITE, WHITE to BLACK)) {
            val pixels = IntArray(side * side) {
                val x = it % side / 4 - 4
                val y = it / side / 4 - 4
                if (x in 0 until matrix.width && y in 0 until matrix.height && matrix.get(x, y).toInt() == 1) dark else light
            }
            assertEquals(text, qrInPixels(side, side, pixels))
        }
        assertNull(qrInPixels(side, side, IntArray(side * side) { WHITE }))
    }

    private companion object {
        const val BLACK = -0x1000000
        const val WHITE = -1
    }
}
