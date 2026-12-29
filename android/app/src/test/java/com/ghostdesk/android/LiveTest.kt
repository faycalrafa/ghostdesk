package com.ghostdesk.android

import com.ghostdesk.android.call.CallContact
import com.ghostdesk.android.call.CallDatagramBridge
import com.ghostdesk.android.call.CallLines
import com.ghostdesk.android.call.CallMedia
import com.ghostdesk.android.call.CallPeople
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.call.CallService
import com.ghostdesk.android.call.CallWire
import com.ghostdesk.android.call.LIVE_TAG_BASE
import com.ghostdesk.android.call.OwnControl
import com.ghostdesk.android.call.Way
import com.ghostdesk.android.call.callEndWords
import com.ghostdesk.android.call.str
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

/** R21: live screen sessions beside calls, tag routing, busy rules, want/what. */
class LiveTest {
    private var now = 0L
    private val events = ArrayDeque<() -> Unit>()
    private val sides = HashMap<String, Side>()

    private fun id(n: Int) = "%032x".format(n)

    private inner class Side(val id: String) {
        var relation = NearbyRelation.FRIEND
        var blocked = false
        var talk = ChatTalk.ASK
        var locked = false
        var paired = setOf<String>()
        var type = "phone"
        var callSharing = false
        val lines = mutableListOf<String>()
        val callTags = mutableListOf<Long>()
        val liveTags = mutableListOf<Long>()

        private val people = object : CallPeople {
            override fun talkOf(device: String) = device to talk
            override fun knows(device: String) = false
            override fun contact(id: String) = CallContact("Name", blocked, listOf(id))
            override fun line(contact: String, call: String, out: Boolean, ms: Long, why: String) {
                lines.add("$out ${ms > 0} $why")
            }
        }

        private fun makeLines(isLive: Boolean) = object : CallLines {
            override fun devices() = sides.keys.filter { it != id }.map {
                NearbyDevice(it, "Device", type, listOf(NearbyRoute(InetAddress.getLoopbackAddress(), 1)), paired = it in paired)
            }

            override fun open(device: NearbyDevice, args: JsonObject, tag: Long, failed: (String) -> Unit): String? {
                if (isLive) liveTags.add(tag) else callTags.add(tag)
                events.add { ask(this@Side, sides.getValue(device.id), args, tag, failed) }
                return null
            }

            override fun card(): PersonCard? = null
            override fun bridge(device: String): CallDatagramBridge? = null
            override fun locked() = this@Side.locked
        }

        val call = CallService(people, makeLines(false), { now }, { 1_000_000 + now }, live = false)
        val live = CallService(people, makeLines(true), { now }, { 1_000_000 + now }, live = true)

        fun session(isLive: Boolean) = if (isLive) live else call
        fun controls(device: String) = call.controls(device) || live.controls(device)

        fun judge(ask: NearbyServiceAsk): NearbyVerdict {
            if (ask.args.str("mode") == "screen") {
                if (callSharing) return NearbyVerdict.TurnAway("busy")
                return live.judge(ask)
            }
            return call.judge(ask)
        }
    }

    private inner class Wire(
        override val device: String,
        override val incoming: Boolean,
        override val tag: Any?,
        val target: CallService
    ) : CallWire {
        lateinit var far: Wire
        var closed = false

        override fun send(message: JsonObject): Boolean {
            if (closed) return false
            events.add { far.target.packet(far, message) }
            return true
        }

        override fun close(why: String) {
            if (closed) return
            closed = true
            far.closed = true
            events.add { target.closed(this, why) }
            events.add { far.target.closed(far, why) }
        }
    }

    private fun ask(from: Side, to: Side, args: JsonObject, tag: Long, failed: (String) -> Unit) {
        val ask = NearbyServiceAsk(from.id, "Device", "", from.type, "", to.relation, false, args)
        val verdict = to.judge(ask)
        if (verdict is NearbyVerdict.TurnAway) return failed(verdict.reason)
        val fromTarget = from.session(tag >= LIVE_TAG_BASE)
        val toTarget = to.session(ask.args.str("mode") == "screen")
        val near = Wire(to.id, false, tag, fromTarget)
        val there = Wire(from.id, true, null, toTarget)
        near.far = there
        there.far = near
        fromTarget.opened(near, ask)
        toTarget.opened(there, ask)
    }

    private fun side(n: Int) = Side(id(n)).also { sides[it.id] = it }
    private fun pump() {
        while (events.isNotEmpty()) events.removeFirst()()
    }

    private fun shared(what: String = "screen") = CallMedia(screen = true, w = 1920, h = 1080, what = what)

    private fun allow(a: CallService, b: CallService, aId: String) {
        assertTrue(a.ask("control"))
        pump()
        assertEquals("control", b.state.value.ask)
        assertFalse(b.controls(aId))
        if (!b.state.value.media.screen) {
            assertFalse(b.say("control", true))
            b.media(shared())
        }
        assertTrue(b.say("control", true))
        assertTrue(b.controls(aId))
        pump()
        assertTrue(a.state.value.got)
    }

    @Test
    fun callAndLiveRunAtOnceAndEndingOneLeavesTheOther() {
        val a = side(1)
        val b = side(2)

        assertNull(a.call.start(b.id))
        pump()
        assertTrue(b.call.take())
        pump()
        assertEquals(CallPhase.OPEN, a.call.state.value.phase)
        assertEquals(CallPhase.OPEN, b.call.state.value.phase)

        // Start a live screen session with the same device at the same time.
        assertNull(a.live.start(b.id, screen = true, want = "view"))
        pump()
        assertEquals(CallPhase.RINGING_IN, b.live.state.value.phase)
        assertEquals("view", b.live.state.value.want)
        assertTrue(b.live.take())
        pump()
        assertEquals(CallPhase.OPEN, a.live.state.value.phase)
        assertEquals(CallPhase.OPEN, b.live.state.value.phase)

        // Tags are disjoint.
        assertTrue(a.callTags.all { it < LIVE_TAG_BASE })
        assertTrue(a.liveTags.all { it >= LIVE_TAG_BASE })

        // Control in live is independent from call.
        allow(a.live, b.live, a.id)
        assertTrue(b.live.controls(a.id))
        assertFalse(b.call.controls(a.id))
        assertTrue(b.controls(a.id))

        // End the call: live stays open and keeps control.
        a.call.hangUp()
        pump()
        assertEquals(CallPhase.IDLE, a.call.state.value.phase)
        assertEquals(CallPhase.IDLE, b.call.state.value.phase)
        assertEquals(CallPhase.OPEN, a.live.state.value.phase)
        assertEquals(CallPhase.OPEN, b.live.state.value.phase)
        assertTrue(b.live.controls(a.id))
        assertTrue(b.controls(a.id))

        // End live: control is gone.
        a.live.hangUp()
        pump()
        assertEquals(CallPhase.IDLE, a.live.state.value.phase)
        assertFalse(b.controls(a.id))
    }

    @Test
    fun busyInBothDirectionsAndCallScreenBlocksLive() {
        val a = side(1)
        val b = side(2)
        val c = side(3)

        // Busy within live mode.
        assertNull(a.live.start(b.id, screen = true, want = "view"))
        pump()
        assertEquals("A screen is open already.", a.live.start(c.id, screen = true, want = "view"))
        c.live.start(b.id, screen = true, want = "view")
        pump()
        assertEquals("busy", c.live.state.value.why)

        // A call is still accepted while live runs.
        assertNull(c.call.start(b.id))
        pump()
        assertEquals(CallPhase.RINGING_IN, b.call.state.value.phase)

        // Second call is busy.
        a.call.start(b.id)
        pump()
        assertEquals("busy", a.call.state.value.why)

        a.live.hangUp()
        c.call.hangUp()
        pump()

        // A call sharing its screen blocks incoming live screen with busy.
        b.callSharing = true
        val screen = buildJsonObject { put("v", 1); put("call", "0".repeat(16)); put("mode", "screen") }
        val ask = NearbyServiceAsk(a.id, "Device", "", "phone", "", NearbyRelation.FRIEND, false, screen)
        assertEquals(NearbyVerdict.TurnAway("busy"), b.judge(ask))
    }

    @Test
    fun peerWithoutWantDefaultsToControlAndInvalidWantRejected() {
        val a = side(1)
        val b = side(2)

        val noWant = buildJsonObject { put("v", 1); put("call", "a".repeat(16)); put("mode", "screen") }
        val askNoWant = NearbyServiceAsk(a.id, "Device", "", "phone", "", NearbyRelation.FRIEND, false, noWant)
        assertTrue(b.judge(askNoWant) is NearbyVerdict.LetIn)
        val near = Wire(b.id, false, LIVE_TAG_BASE + 1, a.live)
        val there = Wire(a.id, true, null, b.live)
        near.far = there
        there.far = near
        b.live.opened(there, askNoWant)
        assertEquals("control", b.live.state.value.want)
        b.live.hangUp()
        pump()

        val badWant = buildJsonObject { put("v", 1); put("call", "b".repeat(16)); put("mode", "screen"); put("want", "edit") }
        assertEquals(
            NearbyVerdict.TurnAway("invalid"),
            b.judge(NearbyServiceAsk(a.id, "Device", "", "phone", "", NearbyRelation.FRIEND, false, badWant))
        )
        val numWant = buildJsonObject { put("v", 1); put("call", "c".repeat(16)); put("mode", "screen"); put("want", 1) }
        assertEquals(
            NearbyVerdict.TurnAway("invalid"),
            b.judge(NearbyServiceAsk(a.id, "Device", "", "phone", "", NearbyRelation.FRIEND, false, numWant))
        )
    }

    @Test
    fun windowRefusesControlAutomatically() {
        val a = side(1)
        val b = side(2)
        assertNull(a.live.start(b.id, screen = true, want = "view"))
        pump()
        assertTrue(b.live.take())
        b.live.media(shared(what = "window"))
        pump()
        assertEquals("window", b.live.state.value.what)
        assertEquals("window", a.live.state.value.theirs.what)

        assertTrue(a.live.ask("control"))
        pump()
        // Auto-refused: never asked owner, refused counter grew.
        assertEquals("", b.live.state.value.ask)
        assertFalse(b.live.controls(a.id))
        assertEquals(1, a.live.state.value.refused)
        assertFalse(a.live.state.value.got)
    }

    @Test
    fun aWindowNeverGivesControl() {
        val a = side(1)
        val b = side(2)
        assertNull(a.live.start(b.id, screen = true, want = "view"))
        pump()
        assertTrue(b.live.take())
        pump()
        // Asked before the window came: a yes is sent as a no.
        assertTrue(a.live.ask("control"))
        pump()
        b.live.media(shared(what = "window"))
        assertTrue(b.live.say("control", true))
        pump()
        assertFalse(b.live.controls(a.id))
        assertEquals(1, a.live.state.value.refused)
        // Given for the whole screen: a window ends it.
        b.live.media(shared(what = "screen"))
        assertTrue(a.live.ask("control"))
        pump()
        assertTrue(b.live.say("control", true))
        assertTrue(b.live.controls(a.id))
        b.live.media(shared(what = "window"))
        pump()
        assertFalse(b.live.controls(a.id))
        assertFalse(a.live.state.value.got)
    }

    @Test
    fun aLookIsAtAnOwnDeviceAndLeavesNoLine() {
        val a = side(1)
        val b = side(2)
        assertEquals("This device is not in reach.", a.live.start(id(9), screen = true))
        a.paired = setOf(b.id)
        b.relation = NearbyRelation.STRANGER
        a.live.start(b.id, screen = true)
        pump()
        assertEquals("unpaired", a.live.state.value.why)
        b.relation = NearbyRelation.OWN
        a.live.start(b.id, screen = true)
        pump()
        assertEquals(CallPhase.RINGING_IN, b.live.state.value.phase)
        assertTrue(b.live.state.value.screenMode)
        assertTrue(b.live.take())
        pump()
        allow(a.live, b.live, a.id)
        a.live.hangUp()
        pump()
        assertEquals("ended", b.live.state.value.why)
        assertTrue(a.lines.isEmpty() && b.lines.isEmpty())
    }

    private fun way(side: Side, ownControl: Boolean = true, hands: Boolean = true, sdk: Int = 34) =
        OwnControl.decide(side.live.state.value.own, ownControl, hands, sdk, projectMedia = false)

    @Test
    fun anOwnDeviceNeedsNoYesWhileThePhoneIsUnlocked() {
        val a = side(1)
        val b = side(2)
        a.paired = setOf(b.id)
        b.relation = NearbyRelation.OWN
        b.locked = true
        a.live.start(b.id, screen = true)
        pump()
        assertEquals("locked", a.live.state.value.why)
        assertEquals("Unlock Name first.", callEndWords(a.live.state.value.why, "Name", false))
        assertEquals(CallPhase.IDLE, b.live.state.value.phase)

        b.locked = false
        a.live.start(b.id, screen = true)
        pump()
        assertTrue(b.live.state.value.own)
        assertEquals(Way.PICTURES, way(b))
        assertEquals(Way.VIDEO, OwnControl.decide(true, true, true, 34, projectMedia = true))
        assertEquals(Way.ASK, way(b, ownControl = false))
        assertEquals(Way.ASK, way(b, hands = false))
        assertEquals(Way.ASK, way(b, sdk = 29))
        assertEquals(CallPhase.RINGING_IN, b.live.state.value.phase)
        assertTrue(b.live.take())
        b.live.media(shared())
        pump()
        allow(a.live, b.live, a.id)
    }

    @Test
    fun aFriendsPhoneOrComputerRingsAndNothingGoesBeforeTheYes() {
        val a = side(1)
        val b = side(2)
        assertNull(a.live.start(b.id, screen = true, want = "view"))
        pump()
        assertEquals(CallPhase.RINGING_OUT, a.live.state.value.phase)
        assertTrue(b.live.state.value.friendLook)
        b.live.media(shared())
        pump()
        assertFalse(a.live.state.value.theirs.screen)
        assertEquals(0, a.live.state.value.theirs.w)
        b.live.hangUp()
        pump()
        assertEquals("declined", a.live.state.value.why)
        assertEquals("Name did not allow it.", callEndWords(a.live.state.value.why, "Name", false, screen = true))
        assertTrue(a.lines.isEmpty() && b.lines.isEmpty())

        b.blocked = true
        a.live.start(b.id, screen = true)
        pump()
        assertEquals("hidden", a.live.state.value.why)
        b.blocked = false
        b.relation = NearbyRelation.STRANGER
        a.live.start(b.id, screen = true)
        pump()
        assertEquals("unpaired", a.live.state.value.why)

        b.relation = NearbyRelation.FRIEND
        a.live.start(b.id, screen = true)
        pump()
        assertTrue(b.live.take())
        b.live.media(shared())
        pump()
        allow(a.live, b.live, a.id)
        a.live.hangUp()
        pump()
        assertFalse(b.live.controls(a.id))

        // R21: a friend's computer is allowed too.
        a.type = "desktop"
        assertNull(a.live.start(b.id, screen = true, want = "view"))
        pump()
        assertEquals(CallPhase.RINGING_OUT, a.live.state.value.phase)
        assertEquals(CallPhase.RINGING_IN, b.live.state.value.phase)
    }
}
