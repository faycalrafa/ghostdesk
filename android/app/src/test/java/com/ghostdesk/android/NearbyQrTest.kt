package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyQr
import com.ghostdesk.android.nearby.NearbyQrCodes
import com.ghostdesk.android.nearby.QrAdd
import com.ghostdesk.android.nearby.QrAddress
import com.ghostdesk.android.nearby.QrKind
import com.ghostdesk.android.nearby.joinToken
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class NearbyQrTest {
    private val fixture = Json.parseToJsonElement(javaClass.getResource("/qr-add.json")!!.readText())
        .jsonObject.getValue("cases").jsonArray.map { it.jsonObject }

    @Test
    fun parsesAndWritesTheHostsText() {
        for (case in fixture) {
            fun word(key: String) = case.getValue(key).jsonPrimitive.content
            val add = QrAdd(
                QrKind.entries.first { it.letter == word("kind") }, word("id"), word("user"), word("token"),
                case.getValue("addresses").jsonArray.map {
                    val at = it.jsonPrimitive.content
                    QrAddress(at.substringBefore(':'), at.substringAfter(':').toInt())
                }
            )
            assertEquals(add, NearbyQr.parse(word("text")))
            assertEquals(word("text"), NearbyQr.text(add))
        }
    }

    @Test
    fun refusesWhatIsNotExactlyACode() {
        val good = fixture.first().getValue("text").jsonPrimitive.content
        val bad = listOf(
            good.replace("v=1", "v=2"), good.replace("k=f", "k=x"), good.replace("id=0011", "id=zz11"),
            good.replace("t=0123", "t=012"), good.replace("192.168.1.20", "8.8.8.8"), good.replace("192.168.1.20", "127.0.0.1"),
            good.replace(":7445,", ":0,"), "$good,10.0.0.1:1,10.0.0.2:1,10.0.0.3:1", "$good&x=1", "$good&v=1",
            good.replace("%20", "%0A"), good.replace("%C3%A9", "%C3"), good.replace("lightsout", "https"),
            good.substringBefore("&a=")
        )
        for (text in bad) assertNull(text, NearbyQr.parse(text))
    }

    @Test
    fun aCodeWorksOnceAndForFiveMinutes() {
        var now = 1000L
        val codes = NearbyQrCodes { now }
        val token = codes.show(QrKind.FRIEND)
        assertFalse(codes.take(QrKind.DEVICE, token))
        assertTrue(codes.take(QrKind.FRIEND, token))
        assertFalse(codes.take(QrKind.FRIEND, token))
        val late = codes.show(QrKind.FRIEND)
        now += 5 * 60_000L
        assertFalse(codes.take(QrKind.FRIEND, late))
        val hidden = codes.show(QrKind.FRIEND)
        codes.hide(QrKind.FRIEND)
        assertFalse(codes.take(QrKind.FRIEND, hidden))
    }

    @Test
    fun fiveWrongTokensEndEveryCode() {
        var now = 0L
        val codes = NearbyQrCodes { now }
        val wrong = "0".repeat(32)
        repeat(12) {
            now += 10 * 60_000L / 4
            assertFalse(codes.take(QrKind.FRIEND, wrong))
        }
        now += 10 * 60_000L
        val friend = codes.show(QrKind.FRIEND)
        val device = codes.show(QrKind.DEVICE)
        repeat(5) { assertFalse(codes.take(QrKind.FRIEND, wrong)) }
        assertFalse(codes.take(QrKind.FRIEND, friend))
        assertFalse(codes.take(QrKind.DEVICE, device))
    }

    @Test
    fun readsOnlyAWholeJoin() {
        val token = "0123456789abcdef0123456789abcdef"
        val good = """{"v":1,"type":"join","token":"$token","name":"Phone","device":"phone"}"""
        assertEquals(token, joinToken(good))
        for (bad in listOf(good.replace("\"v\":1", "\"v\":2"), good.replace(token, "x"), good.replace("Phone", ""), "{}", "x")) {
            assertNull(bad, joinToken(bad))
        }
    }
}
