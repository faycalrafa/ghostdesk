package com.ghostdesk.android

import com.ghostdesk.android.call.CALL_AGREE_MS
import com.ghostdesk.android.call.CALL_ASK_MS
import com.ghostdesk.android.call.CALL_RING_MS
import com.ghostdesk.android.call.Way
import com.ghostdesk.android.call.OwnControl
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
import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.PersonCard
import java.net.InetAddress
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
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
        var locked = false
        /** Devices of this side's own owner. */
        var paired = setOf<String>()
        /** What every listed device is. */
        var type = "phone"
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
                NearbyDevice(
                    it, "Device", type, listOf(NearbyRoute(InetAddress.getLoopbackAddress(), 1)),
                    paired = it in paired
                )
            }

            override fun open(device: NearbyDevice, args: JsonObject, tag: Long, failed: (String) -> Unit): String? {
                events.add { ask(this@Side, sides.getValue(device.id), args, tag, failed) }
                return null
            }

            override fun card(): PersonCard? = null
            override fun bridge(device: String): CallDatagramBridge? = null
            override fun locked() = this@Side.locked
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
        assertEquals(NearbyVerdict.TurnAway("busy"), b.service.judge(asked))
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
        assertEquals("This device is not in reach.", a.service.start(id(9), screen = true))
        a.paired = setOf(b.id)
        b.relation = NearbyRelation.STRANGER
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

    private fun way(side: Side, ownControl: Boolean = true, hands: Boolean = true, sdk: Int = 34) =
        OwnControl.decide(side.state.own, ownControl, hands, sdk, projectMedia = false)

    @Test
    fun anOwnDeviceNeedsNoYesWhileThePhoneIsUnlocked() {
        val a = side(1)
        val b = side(2)
        a.paired = setOf(b.id)
        b.relation = NearbyRelation.OWN
        b.locked = true
        a.service.start(b.id, screen = true)
        pump()
        assertEquals("locked", a.state.why)
        assertEquals("Unlock Name first.", callEndWords(a.state.why, "Name", false))
        assertEquals(CallPhase.IDLE, b.state.phase)

        b.locked = false
        a.service.start(b.id, screen = true)
        pump()
        assertTrue(b.state.own)
        assertEquals(Way.PICTURES, way(b))
        assertEquals(Way.VIDEO, OwnControl.decide(true, true, true, 34, projectMedia = true))
        // Switch off, hands off, Android 10: it waits as before.
        assertEquals(Way.ASK, way(b, ownControl = false))
        assertEquals(Way.ASK, way(b, hands = false))
        assertEquals(Way.ASK, way(b, sdk = 29))
        assertEquals(CallPhase.RINGING_IN, b.state.phase)
        // Taken without Android's consent: no `share`.
        assertTrue(b.service.take())
        b.service.media(shared())
        pump()
        allow(a, b)
    }

    @Test
    fun aFriendsPhoneRingsAndNothingGoesBeforeTheYes() {
        val a = side(1)
        val b = side(2)
        assertNull(a.service.start(b.id, screen = true))
        pump()
        assertEquals(CallPhase.RINGING_OUT, a.state.phase)
        assertTrue(b.state.friendLook)
        b.service.media(shared())
        pump()
        assertFalse(a.state.theirs.screen) // no picture, no size
        assertEquals(0, a.state.theirs.w)
        b.service.hangUp() // `Not now`
        pump()
        assertEquals("declined", a.state.why)
        assertEquals("Name did not allow it.", callEndWords(a.state.why, "Name", false, screen = true))
        assertTrue(a.lines.isEmpty() && b.lines.isEmpty())

        b.blocked = true
        a.service.start(b.id, screen = true)
        pump()
        assertEquals("hidden", a.state.why)
        b.blocked = false
        b.relation = NearbyRelation.STRANGER
        a.service.start(b.id, screen = true)
        pump()
        assertEquals("unpaired", a.state.why)

        b.relation = NearbyRelation.FRIEND
        a.service.start(b.id, screen = true)
        pump()
        assertTrue(b.service.take())
        b.service.media(shared())
        pump()
        allow(a, b)
        a.service.hangUp()
        pump()
        assertFalse(b.service.controls(a.id)) // control ends with the call

        a.type = "desktop"
        assertEquals("Ask this computer with Control.", a.service.start(b.id, screen = true))
    }

    @Test
    fun aFriendNeverReachesOwnControl() {
        val a = side(1)
        val b = side(2)
        a.service.start(b.id)
        pump()
        assertEquals(CallPhase.RINGING_IN, b.state.phase)
        assertFalse(b.state.own)
        assertEquals(Way.ASK, way(b))
        assertEquals(Way.ASK, OwnControl.decide(false, true, true, 34, projectMedia = true))
    }

}
