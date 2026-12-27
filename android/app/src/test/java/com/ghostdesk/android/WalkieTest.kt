package com.ghostdesk.android

import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.walkie.JitterBuffer
import com.ghostdesk.android.walkie.WALKIE_FRAMES
import com.ghostdesk.android.walkie.WALKIE_MEMBERS_MAX
import com.ghostdesk.android.walkie.WalkieAudio
import com.ghostdesk.android.walkie.WalkieCodec
import com.ghostdesk.android.walkie.WalkieFloor
import com.ghostdesk.android.walkie.WalkieMic
import com.ghostdesk.android.walkie.WalkiePeople
import com.ghostdesk.android.walkie.WalkieReach
import com.ghostdesk.android.walkie.WalkieRoom
import com.ghostdesk.android.walkie.WalkieService
import com.ghostdesk.android.walkie.WalkieTone
import com.ghostdesk.android.walkie.opusHead
import com.ghostdesk.android.walkie.third
import com.ghostdesk.android.walkie.walkieNextTick
import com.ghostdesk.android.walkie.walkieText
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ConcurrentLinkedQueue
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** As test_walkie_room.c, test_jitter.c and test_walkie.c. */
class WalkieTest {
    private val here = InetAddress.getByName("127.0.0.1")
    private val listeners = mutableListOf<ServerSocket>()
    private val all = mutableListOf<NearbyServices>()

    @After
    fun close() {
        all.forEach { it.closeAll() }
        listeners.forEach { it.close() }
    }

    @Test
    fun room() {
        val r = WalkieRoom()
        for (i in 1..WALKIE_MEMBERS_MAX) assertEquals(i, r.join())
        assertEquals(0, r.join()) // the 17th
        assertEquals(16, r.count)

        // Two ask at once: one gets it, and only that one is heard.
        assertEquals(WalkieFloor.GRANTED, r.askFloor(2, 1000))
        assertEquals(WalkieFloor.BUSY, r.askFloor(3, 1000))
        assertFalse(r.sound(3, 1010))
        assertTrue(r.sound(2, 1010))
        assertFalse(r.sound(0, 1010) || r.sound(99, 1010))

        // 60 s, with sound all the time; then that one waits 1 s.
        var now = 1010L
        while (now + 500 < 61000) {
            assertTrue(r.sound(2, now) && r.tick(now) == 0)
            now += 500
        }
        assertEquals(2, r.tick(61000))
        assertFalse(r.sound(2, 61001))
        assertEquals(WalkieFloor.WAIT, r.askFloor(2, 61500))
        assertEquals(WalkieFloor.GRANTED, r.askFloor(3, 61500))

        // 1 s without sound.
        assertEquals(0, r.tick(62499))
        assertEquals(3, r.tick(62500))
        assertEquals(WalkieFloor.GRANTED, r.askFloor(2, 62500))

        // A release by another changes nothing; the speaker's own, and leaving, free the floor.
        r.release(3, 62600)
        assertEquals(2, r.floor)
        r.release(2, 62600)
        assertEquals(WalkieFloor.WAIT, r.askFloor(2, 63000))
        assertEquals(WalkieFloor.GRANTED, r.askFloor(4, 63000))
        r.leave(4)
        assertEquals(0, r.floor)
        assertEquals(WalkieFloor.NOBODY, r.askFloor(4, 63000))
        assertEquals(4, r.join())

        assertEquals(3 to "a b", walkieText("a\nb", 16))
        assertEquals(3 to "\u00e9\u00e9", walkieText("\u00e9\u00e9\u00e9", 2))
        assertEquals(0 to "", walkieText("", 16))
        assertEquals(0 to "", walkieText("\ud800", 16))
    }

    @Test
    fun clockOfTheSound() {
        var clock = 0L // microseconds, a test clock
        var next = 0L
        repeat(3000) {
            clock += 3000 // the work of one step
            next = walkieNextTick(next, clock)
            if (next > clock) clock = next // asleep until then
        }
        assertTrue(clock in 59_960_000L..60_040_000L)
        clock += 1_000_000 // a stop of 1 s: one step at once, then in time again
        next = walkieNextTick(next, clock)
        assertEquals(clock, next)
        assertEquals(clock + 20_000, walkieNextTick(next, clock))
    }

    @Test
    fun jitter() {
        var j = JitterBuffer(4)
        var now = 1000L
        fun reset() {
            j = JitterBuffer(4)
            now = 1000
        }
        fun push(seq: Int, value: Int) = j.push(seq, ShortArray(4) { value.toShort() }, now)
        fun pull(): Int {
            val out = ShortArray(4)
            j.pull(out, now)
            now += 20
            return out[0].toInt()
        }
        fun run(from: Int, steps: Int): Int {
            var seq = from
            repeat(steps) {
                push(seq++, 100)
                pull()
            }
            return seq
        }
        fun pulls(count: Int) = List(count) { pull() }

        push(11, 200) // overtook the first one
        assertEquals(0, pull())
        push(10, 100)
        push(12, 300)
        assertEquals(listOf(100, 200, 300), pulls(3))

        reset() // loss: half, once
        push(0, 100)
        push(1, 200)
        push(4, 500)
        assertEquals(listOf(100, 200, 100, 0, 500), pulls(5))
        assertEquals(60, j.delayMs)

        reset() // late, double and the wrap of the numbers
        for (i in 0 until 6) push(65533 + i, 100 + i)
        push(65533, 900)
        assertEquals(List(6) { 100 + it }, pulls(6))

        reset() // two gaps make the delay longer, quiet shorter again
        var seq = run(0, 10) + 1
        seq = run(seq, 20) + 1
        seq = run(seq, 20)
        assertEquals(200, j.delayMs)
        seq = run(seq, 500)
        assertEquals(180, j.delayMs)
        run(seq, 5000)
        assertEquals(60, j.delayMs)

        reset() // a burst does not pile up
        for (i in 0 until 100) push(i, i + 1)
        assertTrue(pull() >= 93)
    }

    internal class Sound : WalkieAudio {
        @Volatile var recording = false
        @Volatile var call = false
        @Volatile var permission = WalkieMic.READY
        val heard = ConcurrentLinkedQueue<Int>()
        val tones = ConcurrentLinkedQueue<WalkieTone>()

        override fun inCall() = call
        override fun mic() = permission
        override fun record(on: Boolean): Boolean {
            recording = on
            return true
        }
        override fun captured(): ShortArray? {
            if (!recording) return null
            Thread.sleep(1)
            return if (Math.random() < 0.3) ShortArray(WALKIE_FRAMES) { 1234 } else null
        }
        override fun listen(on: Boolean) = Unit
        override fun focus(on: Boolean) = Unit
        override fun fresh() = Unit
        override fun hear(seq: Int, block: ShortArray, now: Long) {
            heard.add(block[0].toInt())
        }
        override fun tone(tone: WalkieTone) {
            tones.add(tone)
        }
        override fun play(now: Long) = Unit
        override fun level() = 0
    }

    /** Stands for Opus: a short packet goes in, a block of 4321 comes out. */
    internal class Voice : WalkieCodec {
        @Volatile override var available = true
        override fun encode(seq: Int, block: ShortArray) = listOf(seq to byteArrayOf(1, 2, 3))
        override fun decode(seq: Int, data: ByteArray) =
            if (data.isEmpty()) emptyList() else listOf(seq to ShortArray(WALKIE_FRAMES) { 4321 })
        override fun fresh() = Unit
        override fun close() = Unit
    }

    private inner class Peer(val label: String, relation: String = "own") {
        val identity = testIdentity()
        val listener = ServerSocket(0, 50, here).also(listeners::add)
        val device = NearbyDevice(identity.id, label, "phone", here, listener.localPort)
        val sound = Sound()
        val voice = Voice()
        var settings = AppSettings(walkieOn = true)
        @Volatile var later = 0L // added to the clock of this one
        var others = emptyList<NearbyDevice>()

        /** Whom the chat names for a live talk, how it answers, and the contact each device belongs to. */
        @Volatile var talk = ChatTalk.ASK
        @Volatile var known = emptySet<String>()
        val contacts = ConcurrentHashMap<String, String>()
        private val people = object : WalkiePeople {
            override fun talkOf(device: String) = contacts[device]?.let { it to talk }
            override fun knows(device: String) = device in known
            override fun reach(id: String) = WalkieReach(id, contacts.filterValues { it == id }.keys.toList(), null)
        }
        val services = NearbyServices(
            { label }, { "" }, { to, _, _ -> nearbyConnect(here, to.port, to.id, identity) },
            { id -> if (relation == "own") NearbyPaired(id, "Own", "phone", 0) else null }, { false }, { true }, { true },
            friend = { relation == "friend" }
        ).also(all::add)
        val walkie = WalkieService(
            services, sound, voice, { settings }, { settings = it(settings) }, { label }, { others }, { relation != "stranger" },
            { System.nanoTime() / 1_000_000 + later }, people
        ).also { services.register(it); it.screen(true) }

        init {
            background {
                while (true) {
                    val socket = listener.accept()
                    background {
                        val visit = NearbyGuard().enter(socket.inetAddress, socket.localAddress)!!
                        receiveFiles(socket, visit, identity, { true }, MemoryStore(), Recorder(), services = services)
                    }
                }
            }
        }

        val state get() = walkie.state.value
        val channel get() = state.channel
    }

    private fun until(what: String, check: () -> Boolean) {
        val end = System.nanoTime() + 20_000_000_000
        while (!check()) {
            check(System.nanoTime() < end) { what }
            Thread.sleep(10)
        }
    }

    private fun meet(vararg peers: Peer) = peers.forEach { p -> p.others = peers.filter { it !== p }.map { it.device } }

    @Test
    fun aChannelIsFoundJoinedAndTalkedOn() {
        val a = Peer("Anna")
        val b = Peer("Ben")
        meet(a, b)
        assertEquals("A channel name is 1 to 24 characters.", a.walkie.create("x".repeat(25)))
        assertNull(a.walkie.create("Kitchen"))
        b.walkie.scan()
        until("found") { b.state.found.singleOrNull()?.name == "Kitchen" }
        val found = b.state.found.single()
        assertEquals("Anna", found.owner)
        assertNull(b.walkie.join(found.device, found.channel))
        until("joined") { b.channel?.members?.size == 2 && a.channel?.members?.size == 2 }
        assertEquals("Kitchen", b.channel?.name)
        assertTrue(b.channel!!.members.single { it.you }.callsign == "Ben")

        assertNull(b.walkie.talk(true))
        until("granted") { b.channel?.talking == true && a.channel?.floor == 2 }
        until("heard") { a.sound.heard.contains(4321) }
        assertEquals("Somebody else is speaking.", a.walkie.talk(true))
        assertFalse(a.sound.recording)
        b.walkie.talk(false)
        assertFalse(b.sound.recording)
        until("free") { a.channel?.floor == 0 && b.channel?.floor == 0 }
        // The pause, also for the one who just talked.
        b.walkie.talk(true)
        until("wait") { b.state.note == "wait" }
        assertFalse(b.sound.recording)

        // The app leaves the screen: the microphone closes, the channel stays.
        assertNull(a.walkie.talk(true))
        a.walkie.screen(false)
        assertFalse(a.sound.recording)
        assertEquals("Open Lightsout to talk.", a.walkie.talk(true))
        a.walkie.screen(true)
        a.sound.call = true
        assertEquals("Not during a call.", a.walkie.talk(true))
        a.sound.call = false
        a.sound.permission = WalkieMic.ASK
        a.walkie.talk(true)
        assertEquals("permission", a.state.note)
        assertFalse(a.sound.recording)

        assertNull(a.walkie.kick(2))
        until("kicked") { b.channel == null }
        assertEquals("kicked", b.state.note)
    }

    @Test
    fun notificationReplyWorksOffScreenAndIgnoresScreenHide() {
        val a = Peer("Anna")
        val b = Peer("Ben")
        meet(a, b)
        assertNull(a.walkie.create("Field"))
        b.walkie.scan()
        until("found") { b.state.found.singleOrNull()?.name == "Field" }
        val found = b.state.found.single()
        assertNull(b.walkie.join(found.device, found.channel))
        until("joined") { a.channel?.members?.size == 2 }

        a.walkie.screen(false)
        assertEquals("Open Lightsout to talk.", a.walkie.talk(true))
        assertNull(a.walkie.toggleNotificationReply())
        assertTrue(a.sound.recording)
        assertTrue(a.channel?.talking == true)
        a.walkie.screen(false) // leaving screen again does not cancel notification reply
        assertTrue(a.sound.recording)
        assertNull(a.walkie.toggleNotificationReply())
        assertFalse(a.sound.recording)
        assertFalse(a.channel?.talking == true)
    }

    @Test
    fun opusOnlyWhileEverybodyHasIt() {
        val a = Peer("Anna")
        val b = Peer("Ben")
        val c = Peer("Carl")
        val d = Peer("Dora").also { it.voice.available = false }
        meet(a, b, c, d)
        a.walkie.create("Kitchen")
        val room = a.channel!!.id
        fun members(count: Int, vararg peers: Peer) = until("members") { peers.all { it.channel?.members?.size == count } }
        fun talks(speaker: Peer, value: Int, vararg listeners: Peer) {
            listeners.forEach { it.sound.heard.clear() }
            speaker.walkie.talk(true)
            until("heard $value") { listeners.all { it.sound.heard.contains(value) } }
            speaker.walkie.talk(false)
            until("free") { (listeners.toList() + speaker).all { it.channel?.floor == 0 } }
        }
        b.walkie.join(a.identity.id, room)
        members(2, a, b)
        c.walkie.join(a.identity.id, room)
        members(3, a, b, c)
        talks(b, 4321, a, c) // Opus, also passed on by the owner
        assertFalse(a.sound.heard.contains(1234) || c.sound.heard.contains(1234))

        d.walkie.join(a.identity.id, room) // one without Opus: PCM for all
        members(4, a, b, c, d)
        talks(c, 1234, a, b, d)
        assertFalse(a.sound.heard.contains(4321) || b.sound.heard.contains(4321) || d.sound.heard.contains(4321))

        d.walkie.leave()
        members(3, a, b, c)
        talks(a, 4321, b, c)

        a.later += 1000 // past the pause of who just talked
        b.voice.available = false // says an empty list
        talks(c, 1234, a, b)
    }

    @Test
    fun theHeaderAndTheThird() {
        val head = byteArrayOf(
            0x4F, 0x70, 0x75, 0x73, 0x48, 0x65, 0x61, 0x64, 1, 1, 0, 0, 0x80.toByte(), 0x3E, 0, 0, 0, 0, 0
        )
        assertArrayEquals(head, opusHead())
        assertArrayEquals(shortArrayOf(20, -20), third(shortArrayOf(10, 20, 30, -10, -20, -30, 7), 1))
        assertArrayEquals(shortArrayOf(35, -35), third(shortArrayOf(10, 20, 30, 40, 50, 60, -10, -20, -30, -40, -50, -60), 2))
    }

    @Test
    fun anInvitationIsAskedAboutAndOneChannelAtATime() {
        val a = Peer("Anna", "friend")
        val b = Peer("Ben", "friend")
        meet(a, b)
        a.walkie.create("Kitchen")
        b.walkie.create("Garage")
        assertNull(a.walkie.invite(b.identity.id))
        until("asked") { b.services.prompts.value.size == 1 }
        assertTrue(b.services.answer(b.services.prompts.value.single().id, true))
        until("in") { b.channel?.name == "Kitchen" && b.channel?.members?.size == 2 }
        assertFalse(b.channel!!.owner)
        a.walkie.leave()
        until("ended") { b.channel == null }
        assertEquals("ended", b.state.note)
    }

    @Test
    fun aLiveTalkAsksTheContactsRuleAndNotTheSwitch() {
        val a = Peer("Anna", "friend")
        val b = Peer("Ben", "friend")
        val c = Peer("Computer", "friend")
        meet(a, b, c)
        listOf(a, b, c).forEach { it.settings = AppSettings(walkieOn = false) }
        listOf(a, c).forEach { b.contacts[it.identity.id] = "anna" }
        listOf(a, c).forEach { it.contacts[b.identity.id] = "ben" }
        b.others = listOf(a.device)
        assertEquals("They are not in reach.", b.walkie.direct("nobody"))
        b.contacts[c.identity.id] = "computer"

        assertNull(b.walkie.direct("anna")) // ask
        assertEquals("anna", b.channel?.direct)
        until("asked") { a.services.prompts.value.size == 1 }
        assertTrue(a.services.answer(a.services.prompts.value.single().id, true))
        until("in") { a.channel?.members?.size == 2 && b.channel?.members?.size == 2 }
        assertEquals("ben", a.channel?.direct)
        assertFalse(a.sound.recording || b.sound.recording)
        assertNull(b.walkie.direct("anna")) // the same talk
        assertEquals("You are already in a channel.", b.walkie.direct("other"))
        assertEquals("This talk is between two.", b.walkie.invite(c.identity.id))
        assertNull(c.walkie.direct("ben")) // Ben is in a talk
        until("busy") { c.channel == null && c.state.note == "busy" }
        a.walkie.leave()
        until("over for both") { b.channel == null }

        a.talk = ChatTalk.OFF
        assertNull(b.walkie.direct("anna"))
        until("off") { b.channel == null && b.state.note == "off" }
        assertTrue(a.channel == null && a.services.prompts.value.isEmpty())

        a.talk = ChatTalk.ON
        assertNull(b.walkie.direct("anna"))
        until("let in") { a.channel?.members?.size == 2 && b.channel?.members?.size == 2 }
        assertNull(b.walkie.talk(true))
        until("heard") { a.sound.heard.isNotEmpty() }
        b.walkie.leave()
        until("ended") { a.channel == null }
        assertFalse(b.sound.recording)

        // Two devices: the first that joins stays, the other invitation ends.
        a.talk = ChatTalk.ASK
        c.talk = ChatTalk.ON
        b.contacts[c.identity.id] = "anna"
        b.others = listOf(a.device, c.device)
        assertNull(b.walkie.direct("anna"))
        until("one in, one asked") { c.channel?.members?.size == 2 && a.services.prompts.value.size == 1 }
        assertTrue(a.services.answer(a.services.prompts.value.single().id, true))
        Thread.sleep(500)
        assertTrue(a.channel == null && b.channel?.members?.size == 2 && c.channel?.members?.size == 2)
        c.walkie.leave()
        until("over") { b.channel == null }
    }

    @Test
    fun anotherDeviceOfAKnownPersonMayAskForALiveTalk() {
        val a = Peer("Anna", "stranger")
        val phone = Peer("Phone", "friend")
        meet(a, phone)
        a.contacts[phone.identity.id] = "ben"
        phone.contacts[a.identity.id] = "anna"
        phone.others = listOf(a.device)
        assertNull(phone.walkie.direct("anna"))
        until("a stranger is turned away") { phone.channel == null && a.services.prompts.value.isEmpty() }
        a.known = setOf(phone.identity.id)
        assertNull(phone.walkie.direct("anna"))
        until("asked") { a.services.prompts.value.size == 1 }
        assertTrue(a.services.answer(a.services.prompts.value.single().id, true))
        until("in") { a.channel?.members?.size == 2 && phone.channel?.members?.size == 2 }
    }

    @Test
    fun offAndStrangersAreTurnedAway() {
        val a = Peer("Anna")
        val b = Peer("Ben")
        meet(a, b)
        a.walkie.create("Kitchen")
        a.walkie.setOn(false)
        assertNull(a.channel)
        b.walkie.join(a.identity.id, "0123456789abcdef")
        until("off") { b.channel == null && b.state.note == "off" }
        assertEquals("The walkie-talkie is off.", a.walkie.create("Again"))

        val c = Peer("Carl", "stranger")
        meet(c, b)
        c.walkie.create("Alone")
        c.others = listOf(b.device)
        b.others = listOf(c.device)
        b.walkie.join(c.identity.id, "0123456789abcdef")
        until("unpaired") { b.channel == null && b.state.note == "unpaired" }
        assertTrue(c.services.prompts.value.isEmpty())
    }
}
