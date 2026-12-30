package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteEvent
import com.ghostdesk.android.remote.RemoteHands
import com.ghostdesk.android.remote.RemoteNotice
import com.ghostdesk.android.remote.RemotePacket
import com.ghostdesk.android.remote.RemoteSession
import com.ghostdesk.android.remote.RemoteSound
import com.ghostdesk.android.remote.RemoteTarget
import com.ghostdesk.android.remote.RemoteWire
import com.ghostdesk.android.remote.SeenWindow
import com.ghostdesk.android.remote.guardsGhostDesk
import com.ghostdesk.android.remote.remoteEvent
import com.ghostdesk.android.remote.remoteMayDo
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class RemoteTargetTest {
    private val did = mutableListOf<String>()
    private val told = mutableListOf<String>()
    private var on = true
    private var locked = false
    private var guarded = false
    private var consent = false
    private var now = 0L

    private val hands = object : RemoteHands {
        override fun action(a: RemoteAction) { did += a.name }
        override fun key(domCode: String, own: Boolean) { did += "key $domCode" }
        override fun text(s: String, own: Boolean): Int {
            did += "text $s $own"
            return if (own) 0 else s.length
        }
        override fun move(dx: Int, dy: Int) { did += "move $dx $dy" }
        override fun button(i: Int, down: Boolean) { did += "button $i $down" }
        override fun scroll(dx: Int, dy: Int, own: Boolean) { did += "scroll $dx $dy" }
        override fun point(phase: Int, x: Int, y: Int) { did += "point $phase $x $y" }
        override fun guarded() = guarded
        override fun consenting() = consent
        override fun cancel() { did += "cancel" }
    }
    private val sound = RemoteSound { did += "sound ${it.name}" }

    private fun session(own: Boolean) =
        RemoteSession(own, { hands.takeIf { on } }, sound, { locked }, { now }) { told += it.toString() }

    private fun RemoteSession.send(p: RemotePacket?) = packet(p!!.kind, p.data)

    private fun friend(id: String, remote: Boolean) = NearbyFriend(id, id, "", "phone", 0, remote)

    private val friends = mapOf("open" to friend("open", true), "ask" to friend("ask", false))

    private val target = RemoteTarget(
        { it == "mine" }, friends::get, { hands }, sound, { false }, { "" },
        object : RemoteNotice {
            override fun show(id: String, name: String) = Unit
            override fun hide(id: String) = Unit
        }
    )

    private fun ask(id: String, relation: NearbyRelation, use: String = "remote") = NearbyServiceAsk(
        id, id, "", "phone", "", relation, false, buildJsonObject { put("use", use) }
    )

    @Test
    fun whoMayControl() {
        assertEquals(NearbyVerdict.TurnAway("unpaired"), target.judge(ask("x", NearbyRelation.STRANGER)))
        assertEquals(NearbyVerdict.TurnAway("invalid"), target.judge(ask("mine", NearbyRelation.OWN, "files")))
        assertTrue(target.judge(ask("mine", NearbyRelation.OWN)) is NearbyVerdict.LetIn)
        assertTrue(target.judge(ask("open", NearbyRelation.FRIEND, "gamepad")) is NearbyVerdict.LetIn)
        assertEquals(NearbyVerdict.AskOwner, target.judge(ask("ask", NearbyRelation.FRIEND)))
        // Asked again, it still asks: a yes is never remembered.
        assertEquals(NearbyVerdict.AskOwner, target.judge(ask("ask", NearbyRelation.FRIEND)))
        assertEquals("true", target.answerArgs(ask("ask", NearbyRelation.FRIEND))["text"].toString())
        assertEquals("true", target.answerArgs(ask("ask", NearbyRelation.FRIEND))["point"].toString())
        assertFalse(target.admits(ask("gone", NearbyRelation.FRIEND)))
        assertFalse(target.admits(ask("gone", NearbyRelation.OWN)))
        assertTrue(target.admits(ask("ask", NearbyRelation.FRIEND)))
    }

    @Test
    fun withoutTheServiceOnlySoundWorksAndItIsSaidOnce() {
        on = false
        val s = session(true)
        s.send(RemoteWire.action(RemoteAction.VOLUME_UP, true))
        s.send(RemoteWire.action(RemoteAction.PLAY_PAUSE, true))
        s.send(RemoteWire.action(RemoteAction.BACK, true))
        s.send(RemoteWire.move(1, 2))
        s.send(RemoteWire.text("a").first())
        assertEquals(listOf("sound VOLUME_UP", "sound PLAY_PAUSE"), did)
        assertEquals(listOf("""{"t":"need","what":"accessibility"}"""), told)
    }

    @Test
    fun gamepadNeedsBluetoothOnce() {
        val s = session(true)
        s.send(RemoteWire.padConnect(1))
        s.send(RemoteWire.padDisconnect())
        assertEquals(listOf("""{"t":"need","what":"bluetooth"}"""), told)
        assertTrue(did.isEmpty())
    }

    @Test
    fun heldKeysActOnceUntilReleasedOrSilent() {
        val s = session(true)
        val down = RemoteWire.action(RemoteAction.UP, true)
        s.send(down)
        now += 250
        s.send(down)
        s.send(RemoteWire.action(RemoteAction.UP, false))
        s.send(down)
        now += 1000
        s.send(down)
        assertEquals(listOf("UP", "UP", "UP"), did)
    }

    @Test
    fun aSilentButtonEndsWithoutAGesture() {
        val s = session(true)
        s.send(RemoteWire.button(0, true))
        now += 1000
        s.send(RemoteWire.button(0, false))
        assertEquals(listOf("button 0 true", "cancel"), did)
    }

    @Test
    fun aFingerStaysDownWhileItIsRepeated() {
        val s = session(true)
        s.send(RemoteWire.point(0, 1, 2)) // a move alone presses nothing, and there is nothing to release
        s.send(RemoteWire.point(2, 1, 2))
        s.send(RemoteWire.point(1, 3, 4))
        now += 900
        s.send(RemoteWire.point(0, 5, 6))
        now += 900
        s.send(RemoteWire.point(2, 7, 8))
        s.send(RemoteWire.point(1, 9, 10))
        now += 1000
        s.send(RemoteWire.point(2, 9, 10))
        assertEquals(listOf("point 0 1 2", "point 1 3 4", "point 0 5 6", "point 2 7 8", "point 1 9 10", "cancel"), did)
    }

    @Test
    fun aFriendCannotPointAtGhostDesk() {
        guarded = true
        session(false).send(RemoteWire.point(1, 1, 1))
        assertEquals(listOf("cancel"), did)
    }

    @Test
    fun aFriendsPressThatSlidesOntoGhostDeskIsLiftedWithin250Ms() {
        val s = session(false)
        s.send(RemoteWire.point(1, 1, 1))
        guarded = true // the finger is over our own window now
        now += 249
        s.send(RemoteWire.point(0, 2, 2))
        now += 1
        s.send(RemoteWire.point(0, 3, 3))
        assertEquals(listOf("point 1 1 1", "point 0 2 2", "cancel"), did)
        now += 10
        s.send(RemoteWire.point(0, 4, 4)) // and it stays so
        guarded = false
        s.send(RemoteWire.point(1, 5, 5)) // a press is always looked at
        assertEquals(listOf("cancel", "point 1 5 5"), did.takeLast(2))
    }

    @Test
    fun aLockedPhoneObeysOnlyItsOwnersDevices() {
        locked = true
        session(false).send(RemoteWire.action(RemoteAction.OK, true))
        assertTrue(did.isEmpty())
        session(true).send(RemoteWire.action(RemoteAction.OK, true))
        assertEquals(listOf("OK"), did)
    }

    @Test
    fun ghostDeskIsSeenInItsWindowsAndWhereAndroidNamesIt() {
        val own = "com.ghostdesk.android"
        fun sees(vararg w: SeenWindow) = guardsGhostDesk(w.toList(), own)
        assertTrue(sees())
        assertTrue(sees(SeenWindow("other"), SeenWindow(own)))
        assertTrue(sees(SeenWindow(null, active = true)))
        assertTrue(sees(SeenWindow("com.android.settings", namesUs = true)))
        assertTrue(sees(SeenWindow("com.android.systemui", namesUs = true)))
        assertFalse(sees(SeenWindow("com.android.systemui", tall = false, namesUs = true))) // status bar icon
        assertFalse(sees(SeenWindow("com.android.settings"), SeenWindow(null)))
        assertFalse(sees(SeenWindow("com.launcher", namesUs = true), SeenWindow(own, overlay = true)))
    }

    @Test
    fun aFriendCannotWorkGhostDeskItself() {
        guarded = true
        val s = session(false)
        s.send(RemoteWire.button(0, true))
        s.send(RemoteWire.button(2, true))
        s.send(RemoteWire.scroll(0, 120))
        s.send(RemoteWire.text("hi").first())
        for (code in listOf("Enter", "Tab", "Backspace", "ArrowDown")) s.send(RemoteWire.key(code, 0, true))
        for (a in listOf(RemoteAction.OK, RemoteAction.UP, RemoteAction.RECENT)) s.send(RemoteWire.action(a, true))
        assertTrue(did.isEmpty())
        assertEquals(listOf("""{"t":"untyped","count":2}"""), told)
        s.send(RemoteWire.move(1, 1))
        s.send(RemoteWire.action(RemoteAction.BACK, true))
        s.send(RemoteWire.action(RemoteAction.HOME, true))
        s.send(RemoteWire.action(RemoteAction.VOLUME_DOWN, true))
        s.send(RemoteWire.action(RemoteAction.NEXT, true))
        s.send(RemoteWire.key("Escape", 0, true))
        s.send(RemoteWire.button(0, false))
        assertEquals(listOf("move 1 1", "BACK", "HOME", "sound VOLUME_DOWN", "sound NEXT", "key Escape", "cancel"), did)
        did.clear()
        session(true).send(RemoteWire.action(RemoteAction.OK, true))
        assertEquals(listOf("OK"), did)
    }

    @Test
    fun noControllerAnswersForTheMicrophoneOrCamera() {
        val ok = RemoteEvent.Action(RemoteAction.OK.code, true)
        for (own in listOf(true, false)) {
            assertFalse(remoteMayDo(ok, own, consent = true) { false })
            assertFalse(remoteMayDo(RemoteEvent.Button(0, false), own, consent = true) { false })
            assertTrue(remoteMayDo(RemoteEvent.Action(RemoteAction.BACK.code, true), own, consent = true) { true })
        }
        assertTrue(remoteMayDo(ok, own = true, consent = false) { true })
        assertFalse(remoteMayDo(ok, own = false, consent = false) { true })
        assertTrue(remoteMayDo(ok, own = false, consent = false) { false })

        consent = true
        val s = session(true)
        s.send(RemoteWire.button(0, true))
        s.send(RemoteWire.scroll(0, 120))
        s.send(RemoteWire.key("Enter", 0, true))
        s.send(RemoteWire.action(RemoteAction.OK, true))
        s.send(RemoteWire.button(0, false))
        s.send(RemoteWire.action(RemoteAction.HOME, true))
        s.send(RemoteWire.action(RemoteAction.VOLUME_UP, true))
        assertEquals(listOf("cancel", "HOME", "sound VOLUME_UP"), did)
    }

    @Test
    fun textSaysWhoSentItAndWhatWasNotTyped() {
        session(false).send(RemoteWire.text("hi").first())
        assertEquals(listOf("text hi false"), did)
        assertEquals(listOf("""{"t":"untyped","count":2}"""), told)
    }

    @Test
    fun nothingHappensAfterTheEnd() {
        val s = session(true)
        s.end()
        did.clear()
        s.send(RemoteWire.action(RemoteAction.VOLUME_UP, true))
        s.send(RemoteWire.move(1, 1))
        assertTrue(did.isEmpty())
    }

    @Test
    fun packetsAreReadAsOnLinux() {
        val fixture = Json.parseToJsonElement(javaClass.classLoader!!.getResource("remote-packets.json")!!.readText())
        for (entry in fixture.jsonObject.getValue("packets").jsonArray.map { it.jsonObject }) {
            fun field(name: String) = entry.getValue(name).jsonPrimitive.content
            val data = field("hex").chunked(2).map { it.toInt(16).toByte() }.toByteArray()
            val result = when (remoteEvent(field("kind").toInt(), data)) {
                null -> "invalid"
                RemoteEvent.Ignored -> "ignore"
                else -> "ok"
            }
            assertEquals(field("name"), field("result"), result)
        }
    }

    @Test
    fun aCallLetsOneDeviceInWhileItAllowsIt() {
        var allowed = "nobody"
        val inCall = RemoteTarget(
            { false }, friends::get, { hands }, sound, { false }, { "" },
            object : RemoteNotice {
                override fun show(id: String, name: String) = Unit
                override fun hide(id: String) = Unit
            }, granted = { it == allowed }
        )
        assertEquals(NearbyVerdict.TurnAway("unpaired"), inCall.judge(ask("x", NearbyRelation.STRANGER)))
        allowed = "x"
        assertTrue(inCall.judge(ask("x", NearbyRelation.STRANGER)) is NearbyVerdict.LetIn)
        assertTrue(inCall.admits(ask("x", NearbyRelation.STRANGER)))
        assertEquals(NearbyVerdict.TurnAway("unpaired"), inCall.judge(ask("y", NearbyRelation.STRANGER)))
        allowed = "nobody"
        assertFalse(inCall.admits(ask("x", NearbyRelation.STRANGER)))
    }
}
