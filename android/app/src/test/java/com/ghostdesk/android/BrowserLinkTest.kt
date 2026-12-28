package com.ghostdesk.android

import com.ghostdesk.android.call.CallSignal
import com.ghostdesk.android.link.BrowserLink
import com.ghostdesk.android.link.LINK_AGREED_MS
import com.ghostdesk.android.link.LINK_ANSWER_MS
import com.ghostdesk.android.link.LINK_KIND
import com.ghostdesk.android.link.LINK_OPEN_MS
import com.ghostdesk.android.link.LINK_PAGE_CODE
import com.ghostdesk.android.link.LINK_PHONE_CODE
import com.ghostdesk.android.link.LinkPhase
import com.ghostdesk.android.link.NativeLinkCrypto
import com.ghostdesk.android.link.linkKey
import com.ghostdesk.android.link.linkOpen
import com.ghostdesk.android.link.linkPacket
import com.ghostdesk.android.link.linkSeal
import com.ghostdesk.android.reach.ReachNative
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteHands
import com.ghostdesk.android.remote.RemoteSession
import java.util.Base64
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test

class BrowserLinkTest {
    private var now = 0L
    private var unix = 1_800_000_000L
    private var calling = false
    private var made = 0
    private val out = mutableListOf<JsonObject>()
    private val signals = mutableListOf<CallSignal>()
    private val link = BrowserLink(
        { now }, { unix }, { ByteArray(32) { (++made).toByte() } }, { calling },
        { out += Json.parseToJsonElement(it).jsonObject }, { signals += it }
    )
    private var n = 0

    private val first = "0011223344556677"
    private val second = "8899aabbccddeeff"

    private fun page(t: String, s: String = first, extra: String = "", n: Int = ++this.n, at: Long = unix) =
        link.receive("""{"t":"$t","s":"$s","n":$n,"at":$at$extra}""")

    private fun hello(s: String = first) = page("hello", s, ""","name":"Firefox on Linux"""")

    private fun last(key: String) = out.last()[key]?.jsonPrimitive?.content
    private val phase get() = link.shown.value.phase

    private fun letIn() {
        hello()
        link.agree()
        assertTrue(link.letIn())
    }

    @Test
    fun theFixtureOfThePageBothWays() {
        val fixture = fixture()
        fun text(of: JsonObject, key: String) = of.getValue(key).jsonPrimitive.content
        val phone = fixture.getValue("phone").jsonObject
        assertEquals(LINK_PHONE_CODE, text(phone, "code"))
        assertEquals(LINK_PAGE_CODE, text(fixture.getValue("page").jsonObject, "code"))
        val key = linkKey(unhex(text(phone, "f")))
        assertArrayEquals(unhex(text(fixture, "e")), key)
        for (message in fixture.getValue("messages").jsonArray.map { it.jsonObject }) {
            val from = text(message, "from")
            val sealed = Base64.getDecoder().decode(text(message, "content"))
            assertArrayEquals(sealed, linkSeal(key, text(message, "plain"), from, unhex(text(message, "iv"))))
            assertEquals(text(message, "plain"), linkOpen(key, sealed, from))
            assertNull(linkOpen(key, sealed, if (from == "page") "phone" else "page"))
            sealed[sealed.size - 1] = (sealed.last() + 1).toByte()
            assertNull(linkOpen(key, sealed, from))
        }
        // The hello of the fixture reaches the link, and the link's answer has the shape the page reads.
        unix = 1_800_000_000
        assertNotNull(link.create())
        link.receive(text(fixture.getValue("messages").jsonArray[0].jsonObject, "plain"))
        assertEquals(LinkPhase.ASKED, phase)
        assertEquals("Firefox on Linux", link.shown.value.name)
        assertEquals("wait", last("t"))
        assertEquals(first, last("s"))
        assertEquals("1800000000", last("at"))
    }

    /** Only where `liblo.so` of this computer is on the library path. */
    @Test
    fun theKeysAndEventsOfTheSharedLibrary() {
        assumeTrue(ReachNative.available)
        val fixture = fixture()
        val secret = fixture.getValue("s").jsonPrimitive.content
        for (side in listOf("phone", "page")) {
            val want = fixture.getValue(side).jsonObject
            fun value(key: String) = want.getValue(key).jsonPrimitive.content
            val keys = NativeLinkCrypto.keys(secret, value("code"))!!
            assertArrayEquals(unhex(value("f")), keys.f)
            assertArrayEquals(unhex(value("secret")), keys.nostrSecret)
            assertArrayEquals(unhex(value("public")), keys.nostrPublic)
        }
        val to = unhex(fixture.getValue("page").jsonObject.getValue("public").jsonPrimitive.content)
        val event = String(NativeLinkCrypto.event(ByteArray(64) { 7 }, unix, to, byteArrayOf(1, 2, 3))!!)
        // As a relay hands it to a subscriber.
        val read = NativeLinkCrypto.read(event.replaceFirst("[\"EVENT\",", "[\"EVENT\",\"lo\",").toByteArray())!!
        assertEquals(LINK_KIND, read.kind)
        assertArrayEquals(to, read.to)
        assertArrayEquals(byteArrayOf(1, 2, 3), read.content)
        assertTrue(String(NativeLinkCrypto.subscribe(to, unix)!!).contains("\"kinds\":[$LINK_KIND]"))
    }

    @Test
    fun anUnusedLinkExpires() {
        val secret = link.create()!!
        assertTrue(link.shown.value.url.endsWith("/ghostdesk/r/#1$secret"))
        now = LINK_OPEN_MS - 1
        link.tick()
        assertEquals(LinkPhase.OPEN, phase)
        now = LINK_OPEN_MS
        hello()
        assertEquals(LinkPhase.ENDED, phase)
        assertEquals("expired", link.shown.value.why)
        assertTrue(out.isEmpty())
    }

    @Test
    fun noAnswerKeepsTheLink() {
        link.create()
        hello()
        hello()
        assertEquals("wait", last("t"))
        now = LINK_ANSWER_MS
        link.tick()
        assertEquals("timeout", last("why"))
        assertEquals(LinkPhase.OPEN, phase)
        hello(second)
        assertEquals(LinkPhase.ASKED, phase)
        link.agree()
        now += LINK_AGREED_MS
        link.tick()
        assertEquals(LinkPhase.ENDED, phase)
    }

    @Test
    fun aSecondBrowserIsBusy() {
        link.create()
        hello()
        hello(second)
        assertEquals("busy", last("why"))
        assertEquals(second, last("s"))
        assertEquals(LinkPhase.ASKED, phase)
        link.agree()
        link.letIn()
        hello(second)
        assertEquals("busy", last("why"))
        page("bye", second)
        page("ice", second, ""","c":"x","mid":"0","line":0""")
        assertEquals(LinkPhase.LIVE, phase)
        assertTrue(signals.isEmpty())
    }

    @Test
    fun aNoEndsTheLinkAndItIsNotUsedAgain() {
        link.create()
        hello()
        assertFalse("not without a yes", link.letIn())
        link.refuse()
        assertEquals("declined", last("why"))
        assertEquals(LinkPhase.ENDED, phase)
        val said = out.size
        hello()
        hello(second)
        link.agree()
        assertFalse(link.letIn())
        assertEquals(said, out.size)
        assertEquals(LinkPhase.ENDED, phase)
    }

    @Test
    fun aSessionSignalsAndEnds() {
        link.create()
        letIn()
        link.signalled(CallSignal.Sdp("offer", "o"))
        assertEquals("o", last("sdp"))
        link.signalled(CallSignal.Ice("c1", "0", 0))
        assertEquals("c1", last("c"))
        page("sdp", extra = ""","type":"answer","sdp":"a"""")
        page("ice", extra = ""","c":"c2","mid":"0","line":0""")
        assertEquals(listOf(CallSignal.Sdp("answer", "a"), CallSignal.Ice("c2", "0", 0)), signals)
        link.stop()
        assertEquals("bye", last("t"))
        assertEquals(LinkPhase.ENDED, phase)
        hello(second)
        assertEquals("bye", last("t"))
        // Each `n` of the messages of the phone is used once.
        assertEquals(out.size, out.map { it.getValue("n").jsonPrimitive.content }.toSet().size)
        link.create()
        assertEquals(LinkPhase.OPEN, phase)
    }

    @Test
    fun oldRepeatedAndBrokenMessagesAreDropped() {
        link.create()
        page("hello", at = unix - 91)
        link.receive("not json")
        link.receive("""{"t":"hello","s":"short","n":1,"at":$unix}""")
        page("hello", n = 0)
        assertEquals(LinkPhase.OPEN, phase)
        page("hello", n = 5)
        now = LINK_ANSWER_MS
        link.tick()
        val said = out.size
        page("hello", n = 5)
        assertEquals(said, out.size)
        assertEquals(LinkPhase.OPEN, phase)
    }

    @Test
    fun duringACallThereIsNoLink() {
        calling = true
        assertNull(link.create())
        calling = false
        link.create()
        calling = true
        hello()
        assertEquals("busy", last("why"))
        assertEquals(LinkPhase.OPEN, phase)
    }

    private val did = mutableListOf<String>()
    private var guarded = false
    private val hands = object : RemoteHands {
        override fun action(a: RemoteAction) { did += a.name }
        override fun key(domCode: String, own: Boolean) { did += "key $domCode" }
        override fun text(s: String, own: Boolean): Int { did += "text $s $own"; return 0 }
        override fun move(dx: Int, dy: Int) { did += "move" }
        override fun button(i: Int, down: Boolean) { did += "button" }
        override fun scroll(dx: Int, dy: Int, own: Boolean) { did += "scroll" }
        override fun point(phase: Int, x: Int, y: Int) { did += "point $phase" }
        override fun guarded() = guarded
        override fun cancel() { did += "cancel" }
    }
    private var locked = false

    private fun session() = RemoteSession(false, { hands }, { did += "sound" }, { locked }, { now }) {}

    private fun packet(vararg bytes: Int) = ByteArray(bytes.size) { bytes[it].toByte() }

    @Test
    fun aForgedPacketEndsTheSession() {
        assertTrue(linkPacket(session(), packet(0x16, 1, 0, 1, 0, 1)))
        assertEquals(listOf("point 1"), did)
        assertFalse(linkPacket(session(), ByteArray(0)))
        assertFalse(linkPacket(session(), packet(0x11, 0, 1, 0, 1))) // a kind the page never sends
        assertFalse(linkPacket(session(), packet(0x20, 0x20, 1)))
        assertFalse(linkPacket(session(), packet(0x16, 9, 0, 1, 0, 1)))
        assertFalse(linkPacket(session(), ByteArray(1101).also { it[0] = 0x14 }))
        assertEquals(1, did.size)
    }

    @Test
    fun theBrowserCountsAsAFriend() {
        guarded = true
        assertTrue(linkPacket(session(), packet(0x16, 1, 0, 1, 0, 1)))
        assertTrue(linkPacket(session(), packet(0x14, 'a'.code)))
        assertFalse(did.any { it.startsWith("point") || it.startsWith("text") })
        guarded = false
        locked = true
        did.clear()
        assertTrue(linkPacket(session(), packet(0x16, 1, 0, 1, 0, 1)))
        assertTrue(did.isEmpty())
    }

    private fun fixture() = Json.parseToJsonElement(
        javaClass.classLoader!!.getResourceAsStream("control-link.json")!!.bufferedReader().readText()
    ).jsonObject

    private fun unhex(text: String) = ByteArray(text.length / 2) { text.substring(2 * it, 2 * it + 2).toInt(16).toByte() }
}
