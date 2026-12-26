package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyPrompt
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.nearbyPromptHint
import com.ghostdesk.android.nearby.nearbyPromptSentence
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.screen.SCREEN_BYTES_MAX
import com.ghostdesk.android.screen.SCREEN_PART
import com.ghostdesk.android.screen.SCREEN_SIDE_MAX
import com.ghostdesk.android.screen.ScreenHeader
import com.ghostdesk.android.screen.ScreenPhase
import com.ghostdesk.android.screen.ScreenPicture
import com.ghostdesk.android.screen.ScreenService
import com.ghostdesk.android.screen.ScreenSource
import com.ghostdesk.android.screen.pngSize
import java.net.InetAddress
import java.net.ServerSocket
import java.nio.ByteBuffer
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.random.Random
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** As test_screen.c: who gets a picture, and what a picture must be. Two devices over real connections. */
class ScreenServiceTest {
    private class Screen(var picture: ByteArray) : ScreenSource {
        @Volatile var why: String? = null
        @Volatile var guards = 0
        @Volatile var taken = 0
        @Volatile var hold: CountDownLatch? = null
        @Volatile var after: () -> Unit = {}
        val given = CopyOnWriteArrayList<ScreenPicture>()

        override fun problem() = why
        /** True as often as [guards] says; for ever when negative. */
        override fun guarded(): Boolean {
            if (guards > 0) return true.also { guards-- }
            return guards < 0
        }
        override fun take(waitMs: Long): ScreenPicture? {
            taken++
            hold?.await(20, TimeUnit.SECONDS)
            return ScreenPicture(picture.copyOf(), 3, 2).also(given::add).also { after() }
        }
    }

    /** A device that answers as it likes. */
    private class Liar(private val tell: (NearbyChannel) -> Unit) : NearbyServiceHandler {
        override val name = "screen"
        override fun judge(ask: NearbyServiceAsk) = NearbyVerdict.LetIn()
        override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) = tell(channel)
        override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) = Unit
        override fun onClose(channel: NearbyChannel, reason: String) = Unit
    }

    private val here = InetAddress.getByName("127.0.0.1")
    private val listener = ServerSocket(0, 50, here)
    private val askerId = testIdentity()
    private val hostId = testIdentity()
    private val guard = NearbyGuard()
    private val device = NearbyDevice(hostId.id, "Host", "phone", here, listener.localPort)
    private val screen = Screen(png(900_000))
    private val looks = CopyOnWriteArrayList<String>()

    @Volatile private var relation = NearbyRelation.OWN
    @Volatile private var host: NearbyServices = services()

    private fun known(id: String) = if (relation == NearbyRelation.OWN) NearbyPaired(id, "Karim's phone", "phone", 0) else null
    private fun friendOf(id: String) = if (relation == NearbyRelation.FRIEND) NearbyFriend(id, "Karim", "", "phone", 0, false) else null

    private fun services(paired: (String) -> NearbyPaired? = ::known, friend: (String) -> Boolean = { friendOf(it) != null }) = NearbyServices(
        { "Claims" }, { "" }, { to, _, _ -> nearbyConnect(here, to.port, to.id, askerId) }, paired, { false }, { true }, { true }, friend = friend
    )

    private fun serve(totalMs: Long = 15_000, leaveMs: Long = 10_000) = services().also { on ->
        on.register(ScreenService(screen, { known(it) != null }, ::friendOf, { null }, { _, _, _, _ -> null }, { _, name -> looks.add(name) },
            totalMs = totalMs, leaveMs = leaveMs))
        host = on
    }

    private val asking = services({ NearbyPaired(it, "Host", "phone", 0) }, { false })
    private fun asker(totalMs: Long = 15_000) = ScreenService(
        screen, { true }, { null }, { device.takeIf { d -> d.id == it } },
        { to, tag, ticket, result -> asking.open(to, "screen", tag = tag, ticket = ticket, onResult = result) }, { _, _ -> }, totalMs = totalMs
    ).also { asking.register(it) }

    init {
        background {
            while (true) {
                val socket = listener.accept()
                background {
                    val visit = guard.enter(socket.inetAddress, socket.localAddress)!!
                    receiveFiles(socket, visit, hostId, { true }, MemoryStore(), Recorder(), services = host)
                }
            }
        }
    }

    @After
    fun close() {
        asking.closeAll()
        host.closeAll()
        listener.close()
    }

    private fun <T : Any> soon(what: String, look: () -> T?): T {
        val end = System.nanoTime() + 20_000_000_000
        while (System.nanoTime() < end) {
            look()?.let { return it }
            Thread.sleep(5)
        }
        throw AssertionError("not in time: $what")
    }

    private fun ScreenService.ready() = soon("a picture, but ${state.value?.phase}") { (state.value?.phase as? ScreenPhase.Ready)?.picture }
    private fun ScreenService.failure() = soon("a failure") { (state.value?.phase as? ScreenPhase.Failed)?.why }
    private fun prompt() = soon("the question") { host.prompts.value.firstOrNull() }

    @Test
    fun anOwnDeviceGetsThePictureWhole() {
        serve()
        val asker = asker()
        asker.ask(hostId.id)
        val got = asker.ready()
        assertArrayEquals(screen.picture, got.png)
        assertEquals(3 to 2, got.width to got.height)
        assertEquals("Karim's phone", soon("the notice") { looks.singleOrNull() })
        assertTrue("nothing of it stays here", soon("wiped") { screen.given.single().png.takeIf { p -> p.all { it == 0.toByte() } } } != null)
        asker.ask(hostId.id)
        asker.ready()
        soon("a notice each time") { looks.takeIf { it.size == 2 } }
        asker.clear()
        assertNull(asker.state.value)
    }

    @Test
    fun aFriendIsAskedAboutEachTime() {
        relation = NearbyRelation.FRIEND
        serve()
        val asker = asker()
        for (round in 1..2) {
            asker.ask(hostId.id)
            val asked = prompt()
            assertEquals("wants a picture of this screen", nearbyPromptSentence(asked))
            assertEquals(ScreenPhase.Asking, asker.state.value?.phase)
            assertEquals("nothing before the answer", round - 1, screen.taken)
            host.answer(asked.id, true)
            asker.ready()
            // Under the name it was accepted with, not the one it says now.
            soon("the notice") { looks.takeIf { it.size == round } }
        }
        assertEquals(listOf("Karim", "Karim"), looks.toList())
        asker.ask(hostId.id)
        host.answer(prompt().id, false)
        assertEquals("declined", asker.failure())
        assertEquals(2, screen.taken)
    }

    @Test
    fun aFriendNeverSeesGhostDesk() {
        relation = NearbyRelation.FRIEND
        serve(leaveMs = 400)
        val asker = asker()
        screen.guards = -1
        asker.ask(hostId.id)
        host.answer(prompt().id, true)
        assertEquals("unavailable", asker.failure())
        assertEquals("not even taken", 0, screen.taken)
        // The owner leaves GhostDesk after "Allow".
        screen.guards = 1
        asker.ask(hostId.id)
        host.answer(prompt().id, true)
        asker.ready()
        assertEquals(1, screen.taken)
        // GhostDesk comes up while the picture is taken: that one is thrown away.
        screen.after = { screen.guards = -1 }
        asker.ask(hostId.id)
        host.answer(prompt().id, true)
        assertEquals("unavailable", asker.failure())
        soon("one notice only") { looks.takeIf { it.size == 1 } }
    }

    @Test
    fun strangersAndFormerFriendsGetNothing() {
        val service = ScreenService(screen, { known(it) != null }, ::friendOf, { null }, { _, _, _, _ -> null }, { _, _ -> })
        fun ask(claimed: NearbyRelation) = NearbyServiceAsk(askerId.id, "K", "", "phone", "", claimed, false, JsonObject(emptyMap()))
        relation = NearbyRelation.STRANGER
        for (claimed in NearbyRelation.entries) assertEquals(NearbyVerdict.TurnAway("unpaired"), service.judge(ask(claimed)))
        // The friendship ends while the picture is taken.
        relation = NearbyRelation.FRIEND
        serve()
        val asker = asker()
        screen.hold = CountDownLatch(1)
        asker.ask(hostId.id)
        host.answer(prompt().id, true)
        soon("the camera") { screen.taken.takeIf { it == 1 } }
        relation = NearbyRelation.STRANGER
        assertEquals("unpaired", asker.failure())
        screen.hold!!.countDown()
        soon("wiped") { screen.given.singleOrNull()?.png?.takeIf { p -> p.all { it == 0.toByte() } } }
        assertEquals(emptyList<String>(), looks.toList())
    }

    @Test
    fun saysWhyThereIsNone() {
        serve()
        val asker = asker()
        for (why in listOf("permission", "unavailable")) {
            screen.why = why
            asker.ask(hostId.id)
            assertEquals(why, asker.failure())
        }
        asker.ask("0".repeat(32))
        assertEquals("offline", asker.failure())
        assertEquals(0, screen.taken)
    }

    @Test
    fun oneAtATime() {
        serve()
        screen.hold = CountDownLatch(1)
        val asker = asker()
        asker.ask(hostId.id)
        soon("the first") { screen.taken.takeIf { it == 1 } }
        asker.ask(hostId.id) // the first is given up here, but there it still runs
        assertEquals("full", asker.failure())
        screen.hold!!.countDown()
        soon("free again") {
            asker.ask(hostId.id)
            soon("an end") { asker.state.value?.phase?.takeIf { it is ScreenPhase.Ready || it is ScreenPhase.Failed } } as? ScreenPhase.Ready
        }
    }

    @Test
    fun bothSidesLoseTheirPatience() {
        serve(totalMs = 300)
        screen.hold = CountDownLatch(1)
        val asker = asker(totalMs = 700)
        asker.ask(hostId.id)
        assertEquals("timeout", asker.failure())
        screen.hold!!.countDown()
        assertEquals(emptyList<String>(), looks.toList())
    }

    private fun answered(tell: (NearbyChannel) -> Unit): String {
        host = services().also { it.register(Liar(tell)) }
        val asker = ScreenService(
            screen, { true }, { null }, { device },
            { to, tag, ticket, result -> liarsAsker.open(to, "screen", tag = tag, ticket = ticket, onResult = result) }, { _, _ -> }, totalMs = 1_500
        )
        liarsAsker = services({ NearbyPaired(it, "Host", "phone", 0) }, { false }).also { it.register(asker) }
        asker.ask(hostId.id)
        return when (val end = soon("an end") { asker.state.value?.phase?.takeIf { it is ScreenPhase.Ready || it is ScreenPhase.Failed } }) {
            is ScreenPhase.Failed -> end.why
            else -> "ready"
        }
    }

    private var liarsAsker = services()

    @Test
    fun liesAreInvalid() {
        val good = png(5_000)
        val head = ScreenHeader(3, 2, good.size).message()
        fun NearbyChannel.part(data: ByteArray) = send(SCREEN_PART, data)
        assertEquals("ready", answered { it.send(head); it.part(good); it.close("ended") })
        assertEquals("no bye", "ready", answered { it.send(head); it.part(good) })
        assertEquals("too short", "invalid", answered { it.send(head); it.part(good.copyOf(100)); it.close("ended") })
        assertEquals("too long", "invalid", answered { it.send(head); it.part(good + 1); it.close("ended") })
        assertEquals("more after the end", "invalid", answered { it.send(head); it.part(good); it.part(byteArrayOf(1)); it.close("ended") })
        assertEquals("an empty part", "invalid", answered { it.send(head); it.part(ByteArray(0)); it.part(good); it.close("ended") })
        assertEquals("data first", "invalid", answered { it.part(good); it.close("ended") })
        assertEquals("two headers", "invalid", answered { it.send(head); it.send(head); it.part(good); it.close("ended") })
        assertEquals("another size", "invalid", answered { it.send(ScreenHeader(4, 2, good.size).message()); it.part(good); it.close("ended") })
        assertEquals("no PNG", "invalid", answered { it.send(head); it.part(ByteArray(good.size)); it.close("ended") })
        assertEquals("nothing", "invalid", answered { it.close("ended") })
        assertEquals("their reason", "permission", answered { it.close("permission") })
        assertEquals("silence", "timeout", answered { it.send(head) })
    }

    @Test
    fun limitsOfTheHeader() {
        fun read(vararg change: Pair<String, JsonPrimitive>) = ScreenHeader.of(JsonObject(ScreenHeader(3, 2, 100).message() + change))
        assertEquals(ScreenHeader(3, 2, 100), read())
        assertNotNull(read("bytes" to JsonPrimitive(SCREEN_BYTES_MAX), "width" to JsonPrimitive(SCREEN_SIDE_MAX)))
        for (bad in listOf(0, -1, SCREEN_BYTES_MAX + 1)) assertNull(read("bytes" to JsonPrimitive(bad)))
        for (bad in listOf(0, -1, SCREEN_SIDE_MAX + 1)) assertNull(read("height" to JsonPrimitive(bad)))
        assertNull(read("bytes" to JsonPrimitive("100")))
        assertNull(read("bytes" to JsonPrimitive(5_000_000_000)))
        assertNull(read("width" to JsonPrimitive(2.5)))
        assertNull(read("type" to JsonPrimitive("image/jpeg")))
        assertEquals(3 to 2, pngSize(png(200)))
        assertNull(pngSize(png(200).copyOf(32)))
    }

    @Test
    fun theOwnerReadsWhatTheyAllow() {
        val ask = NearbyServiceAsk("1".repeat(32), "Pixel 8", "", "phone", "", NearbyRelation.FRIEND, false, JsonObject(emptyMap()))
        assertEquals("wants a picture of this screen", nearbyPromptSentence(NearbyPrompt("1", "screen", ask)))
        assertTrue("10 seconds" in nearbyPromptHint("screen")!!)
        assertNull(nearbyPromptHint("chat"))
        assertFalse(ask.overBluetooth)
    }
}

/** What the services look at: the head of a PNG of 3x2, then noise. */
private fun png(size: Int): ByteArray = Random(7).nextBytes(size).also {
    ByteBuffer.wrap(it).put(byteArrayOf(0x89.toByte(), 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a)).putInt(13).put("IHDR".toByteArray()).putInt(3).putInt(2)
}
