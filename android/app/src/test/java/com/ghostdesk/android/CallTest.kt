package com.ghostdesk.android

import com.ghostdesk.android.call.CALL_AGREE_MS
import com.ghostdesk.android.call.CALL_ASK_MS
import com.ghostdesk.android.call.CALL_RING_MS
import com.ghostdesk.android.call.captureSize
import com.ghostdesk.android.call.CallBridge
import com.ghostdesk.android.call.CallContact
import com.ghostdesk.android.call.CallDatagramBridge
import com.ghostdesk.android.call.CallLines
import com.ghostdesk.android.call.CallMedia
import com.ghostdesk.android.call.CallPeople
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.call.CallService
import com.ghostdesk.android.call.CallSignal
import com.ghostdesk.android.call.CallWire
import com.ghostdesk.android.call.callEndWords
import com.ghostdesk.android.call.candidateOf
import com.ghostdesk.android.call.preferredCodecs
import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.reach.ReachService
import com.ghostdesk.android.reach.ReachWire
import com.ghostdesk.android.ui.call.pictureAt
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.util.concurrent.Executors
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** As test_call.c: calls between services with channels in memory. */
class CallTest {
    private var now = 0L
    private val events = ArrayDeque<() -> Unit>()
    private val sides = HashMap<String, Side>()

    private fun id(n: Int) = "%032x".format(n)

    /** One device. Its person is its own id; everybody else is a friend unless said otherwise. */
    private inner class Side(val id: String) {
        var relation = NearbyRelation.FRIEND
        var blocked = false
        var talk = ChatTalk.ASK
        var old = false
        /** Devices of this side's own owner. */
        var paired = setOf<String>()
        var contacts = HashMap<String, List<String>>()
        val lines = mutableListOf<String>()
        val taken = mutableListOf<CallDatagramBridge>()

        val service = CallService(object : CallPeople {
            override fun talkOf(device: String) = device to talk
            override fun knows(device: String) = false
            override fun contact(id: String) = CallContact("Name", blocked, contacts[id] ?: listOf(id))
            override fun line(contact: String, call: String, out: Boolean, ms: Long, why: String) {
                lines.add("$out ${ms > 0} $why")
            }
        }, object : CallLines {
            override fun devices() = sides.keys.filter { it != id }.map {
                NearbyDevice(it, "Device", "phone", listOf(NearbyRoute(InetAddress.getLoopbackAddress(), 1)), paired = it in paired)
            }

            override fun open(device: NearbyDevice, args: JsonObject, tag: Long, failed: (String) -> Unit): String? {
                events.add { ask(this@Side, sides.getValue(device.id), args, tag, failed) }
                return null
            }

            override fun card(): PersonCard? = null
            override fun bridge(device: String): CallDatagramBridge? = null
        }, { now }, { 1_000_000 + now })

        val state get() = service.state.value
    }

    private inner class Wire(override val device: String, override val incoming: Boolean, override val tag: Any?) : CallWire {
        lateinit var far: Wire
        lateinit var owner: Side
        var closed = false

        override fun send(message: JsonObject): Boolean {
            if (closed) return false
            events.add { far.owner.service.packet(far, message) }
            return true
        }

        override fun close(why: String) {
            if (closed) return
            closed = true
            far.closed = true
            events.add { owner.service.closed(this, why) }
            events.add { far.owner.service.closed(far, why) }
        }
    }

    private fun ask(from: Side, to: Side, args: JsonObject, tag: Long, failed: (String) -> Unit) {
        if (to.old) return failed("unavailable")
        val ask = NearbyServiceAsk(from.id, "Device", "", "phone", "", to.relation, false, args)
        val verdict = to.service.judge(ask)
        if (verdict is NearbyVerdict.TurnAway) return failed(verdict.reason)
        val near = Wire(to.id, false, tag)
        val there = Wire(from.id, true, null)
        near.far = there
        there.far = near
        near.owner = from
        there.owner = to
        from.service.opened(near, ask)
        to.service.opened(there, ask)
    }

    private fun side(n: Int) = Side(id(n)).also { sides[it.id] = it }

    private fun pump() {
        while (events.isNotEmpty()) events.removeFirst()()
    }

    @Test
    fun oneDeviceTakesAndTheOtherIsTold() {
        val a = side(1)
        val b = side(2)
        val c = side(3)
        a.contacts[b.id] = listOf(b.id, c.id)
        assertEquals(null, a.service.start(b.id))
        pump()
        assertEquals(CallPhase.RINGING_OUT, a.state.phase)
        assertEquals(CallPhase.RINGING_IN, b.state.phase)
        assertEquals(CallPhase.RINGING_IN, c.state.phase)
        a.service.media(CallMedia(mic = true))
        assertTrue(b.service.take())
        pump()
        assertEquals(CallPhase.OPEN, a.state.phase)
        assertEquals(b.id, a.state.device)
        assertEquals(CallPhase.IDLE, c.state.phase)
        assertEquals("taken", c.state.why)
        assertTrue(c.lines.isEmpty())
        assertTrue(b.state.theirs.mic)

        // Signals keep their order; only the last 64 stay.
        for (i in 1..70) assertTrue(a.service.signal(CallSignal.Ice("candidate $i", "0", 0)))
        pump()
        assertEquals(64, b.state.signals.size)
        assertEquals((7L..70L).toList(), b.state.signals.map { it.first })
        assertEquals("candidate 70", (b.state.signals.last().second as CallSignal.Ice).c)
        assertTrue(b.service.signal(CallSignal.Sdp("answer", "v=0")))
        pump()
        assertEquals(CallSignal.Sdp("answer", "v=0"), a.state.signals.last().second)

        now += 120_000
        a.service.hangUp()
        pump()
        assertEquals(CallPhase.IDLE, b.state.phase)
        assertEquals("ended", b.state.why)
        assertEquals(listOf("true true ended"), a.lines)
        assertEquals(listOf("false true ended"), b.lines)
        assertTrue(b.state.signals.isEmpty())
    }

    @Test
    fun declinedAndUnanswered() {
        val a = side(1)
        val b = side(2)
        a.service.start(b.id)
        pump()
        b.service.hangUp()
        pump()
        assertEquals("declined", a.state.why)
        assertEquals(CallPhase.IDLE, b.state.phase)
        assertEquals(listOf("false false declined"), b.lines)

        a.service.start(b.id)
        pump()
        now += CALL_RING_MS - 1
        a.service.tick()
        assertEquals(CallPhase.RINGING_OUT, a.state.phase)
        now += 1
        a.service.tick()
        pump()
        assertEquals("timeout", a.state.why)
        assertEquals("timeout", b.state.why)
    }

    @Test
    fun whoIsNotLetIn() {
        val a = side(1)
        val b = side(2)
        fun why(): String {
            a.service.start(b.id)
            pump()
            return a.state.why
        }
        b.relation = NearbyRelation.STRANGER
        assertEquals("unpaired", why())
        b.relation = NearbyRelation.OWN
        assertEquals("old", why()) // `invalid`
        b.relation = NearbyRelation.FRIEND
        b.blocked = true
        assertEquals("hidden", why())
        b.blocked = false
        b.talk = ChatTalk.OFF
        assertEquals("off", why())
        b.talk = ChatTalk.ASK
        b.old = true
        assertEquals("old", why())
        assertTrue(a.lines.isEmpty()) // none of these rang
        b.old = false
        val c = side(3)
        c.service.start(b.id)
        pump()
        assertEquals("busy", why())
        assertEquals("You are in a call already.", c.service.start(a.id))

        val screen = buildJsonObject { put("v", 1); put("call", "0".repeat(16)); put("mode", "screen") }
        val asked = NearbyServiceAsk(a.id, "Device", "", "phone", "", NearbyRelation.FRIEND, false, screen)
        assertEquals(NearbyVerdict.TurnAway("unpaired"), a.service.judge(asked))
    }

    private fun shared() = CallMedia(screen = true, w = 1920, h = 1080)

    /** [a] asks to control [b], which shares its screen and says yes. */
    private fun allow(a: Side, b: Side) {
        assertTrue(a.service.ask("control"))
        pump()
        assertEquals("control", b.state.ask)
        assertFalse(b.service.controls(a.id))
        if (!b.state.media.screen) {
            assertFalse(b.service.say("control", true)) // nothing shared
            b.service.media(shared())
        }
        assertTrue(b.service.say("control", true))
        assertTrue(b.service.controls(a.id))
        pump()
        assertTrue(a.state.got)
    }

    @Test
    fun controlOnlyAfterAYesAndOnlyWhileShared() {
        val a = side(1)
        val b = side(2)
        a.service.start(b.id)
        pump()
        assertFalse(a.service.ask("control"))
        b.service.take()
        pump()
        assertFalse(b.service.say("control", true)) // not asked
        assertTrue(a.service.ask("screen"))
        pump()
        assertTrue(b.service.say("screen", false))
        pump()
        assertEquals(1, a.state.refused)

        allow(a, b)
        assertFalse(b.service.controls(id(3)))
        assertFalse(a.service.controls(b.id))
        assertTrue(b.service.stopWhat("control"))
        assertFalse(b.service.controls(a.id))
        pump()
        assertFalse(a.state.got)

        allow(a, b)
        assertTrue(a.service.stopWhat("control"))
        pump()
        assertFalse(b.service.controls(a.id))

        allow(a, b)
        b.service.media(CallMedia())
        assertFalse(b.service.controls(a.id))
        pump()
        assertFalse(a.state.got)
        b.service.media(shared())
        assertFalse(b.service.controls(a.id)) // sharing again gives nothing back

        a.service.ask("control") // nobody answers: no
        pump()
        now += CALL_ASK_MS
        b.service.tick()
        pump()
        assertEquals("", b.state.ask)
        assertEquals(2, a.state.refused)

        a.service.ask("control") // agreed to, while Android still asks: the question waits
        pump()
        b.service.agreeing("control")
        now += CALL_ASK_MS
        b.service.tick()
        assertEquals("control", b.state.ask)
        now += CALL_AGREE_MS
        b.service.tick()
        pump()
        assertEquals("", b.state.ask)

        allow(a, b)
        a.service.hangUp()
        pump()
        assertFalse(b.service.controls(a.id))
    }

    @Test
    fun aLookIsAtAnOwnDeviceAndLeavesNoLine() {
        val a = side(1)
        val b = side(2)
        assertEquals("This device is not in reach.", a.service.start(b.id, screen = true))
        a.paired = setOf(b.id)
        b.relation = NearbyRelation.FRIEND
        a.service.start(b.id, screen = true)
        pump()
        assertEquals("unpaired", a.state.why)
        b.relation = NearbyRelation.OWN
        a.service.start(b.id, screen = true)
        pump()
        assertEquals(CallPhase.RINGING_IN, b.state.phase)
        assertTrue(b.state.screenMode)
        assertTrue(b.service.take())
        pump()
        allow(a, b)
        a.service.hangUp()
        pump()
        assertEquals("ended", b.state.why)
        assertTrue(a.lines.isEmpty() && b.lines.isEmpty())
    }

    @Test
    fun letterBoxes() {
        fun at(picW: Int, picH: Int, x: Float, y: Float) = pictureAt(800f, 800f, picW, picH, x, y)
        assertEquals(0 to 0, at(1920, 1080, 0f, 175f)) // bars of 175 above and below
        assertEquals(32768 to 32768, at(1920, 1080, 400f, 400f))
        assertEquals(65535 to 65535, at(1920, 1080, 800f, 625f))
        assertNull(at(1920, 1080, 400f, 170f))
        assertNull(at(1920, 1080, 400f, 630f))
        assertEquals(0 to 0, at(720, 1600, 220f, 0f)) // bars of 220 left and right
        assertEquals(65535 to 65535, at(720, 1600, 580f, 800f))
        assertNull(at(720, 1600, 100f, 400f))
        assertNull(at(720, 1600, 700f, 400f))
        assertNull(at(0, 0, 1f, 1f))
        assertEquals(1280 to 720, captureSize(1920, 1080))
        assertEquals(576 to 1280, captureSize(1080, 2400))
        assertEquals(720 to 1280, captureSize(720, 1280))
    }

    @Test
    fun wordsAndCandidates() {
        assertEquals("candidate:lo 1 udp 1 192.168.1.2 5000 typ host", candidateOf("192.168.1.2", 5000))
        assertEquals("Ada did not answer.", callEndWords("timeout", "Ada", false))
        assertEquals("Ada declined.", callEndWords("declined", "Ada", false))
        assertEquals("Ada is in another call.", callEndWords("busy", "Ada", false))
        assertEquals("No direct way to Ada. A computer in node mode would help.", callEndWords("unreachable", "Ada", false))
        assertEquals("The connection was lost.", callEndWords("connection", "Ada", true))
        for (why in listOf("off", "hidden", "unpaired", "old")) assertEquals("Ada cannot be called.", callEndWords(why, "Ada", false))
        for (why in listOf("ended", "taken")) assertEquals("", callEndWords(why, "Ada", false))
        assertEquals("", callEndWords("timeout", "Ada", true))
        val codecs = listOf("video/VP9" to "", "video/rtx" to "", "video/VP8" to "", "video/H264" to "640c1f", "video/H264" to "42e01f")
        assertEquals(
            listOf("video/H264" to "42e01f", "video/VP8" to "", "video/rtx" to ""),
            preferredCodecs(codecs, { it.first }, { it.second })
        )
    }

    /** The datagrams of a call through two `reach` services over a channel in memory, between real sockets. */
    @Test
    fun datagramsPassThroughReach() {
        class Node(val id: String) {
            lateinit var service: ReachService
        }
        val near = Node(id(1))
        val far = Node(id(2))
        for (node in listOf(near, far)) node.service = ReachService(
            { node.id }, { true }, { false }, { false }, { true }, { emptyList() }, { emptyList() }, { _, _, _ -> false },
            { _, _ -> }, { _, _ -> null }
        ) {}
        class Pipe(private val to: Node) : ReachWire {
            lateinit var back: Pipe
            val inbox = Executors.newSingleThreadExecutor()
            override val backlog = 0
            override fun send(kind: Int, data: ByteArray): Boolean {
                val copy = data.copyOf()
                inbox.execute { to.service.packet(back, kind, copy) }
                return true
            }

            override fun close(why: String) = Unit
        }
        val toFar = Pipe(far)
        val toNear = Pipe(near)
        toFar.back = toNear
        toNear.back = toFar
        val args = buildJsonObject { put("v", 1); put("node", false); put("all", true) }
        near.service.attach(toFar, far.id, "Far", "", "phone", false, args)
        far.service.attach(toNear, near.id, "Near", "", "phone", true, args)

        val a = CallBridge(near.service, far.id)
        val b = CallBridge(far.service, near.id)
        near.service.onDatagram = { from, data -> if (from == far.id) a.give(data) }
        far.service.onDatagram = { from, data -> if (from == near.id) b.give(data) }
        fun target(bridge: CallBridge) = bridge.candidate.split(" ").let { InetAddress.getByName(it[4]) to it[5].toInt() }
        val one = DatagramSocket().apply { soTimeout = 5_000 }
        val two = DatagramSocket().apply { soTimeout = 5_000 }
        try {
            fun send(from: DatagramSocket, to: CallBridge, data: ByteArray) =
                target(to).let { (host, port) -> from.send(DatagramPacket(data, data.size, host, port)) }
            val buffer = DatagramPacket(ByteArray(2048), 2048)
            send(two, b, "here".toByteArray()) // the bridge learns where its side is
            Thread.sleep(200)
            repeat(1000) { n ->
                val data = ByteArray(100) { (n + it).toByte() }
                send(one, a, data)
                two.receive(buffer)
                assertArrayEquals(data, buffer.data.copyOf(buffer.length))
            }
            send(two, b, "back".toByteArray())
            one.receive(buffer)
            assertEquals("back", String(buffer.data, 0, buffer.length))
        } finally {
            a.stop()
            b.stop()
            one.close()
            two.close()
            toFar.inbox.shutdownNow()
            toNear.inbox.shutdownNow()
        }
    }
}
