package com.ghostdesk.android

import com.ghostdesk.android.chat.CHAT_VOICE_MIME
import com.ghostdesk.android.chat.ChatKind
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.ChatVoice
import com.ghostdesk.android.chat.SYNC_QUIET_MS
import com.ghostdesk.android.chat.here
import com.ghostdesk.android.chat.sendFile
import com.ghostdesk.android.chat.sendVoice
import com.ghostdesk.android.chat.syncMerge
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyRequests
import com.ghostdesk.android.nearby.sendUnpair
import com.ghostdesk.android.walkie.WalkieCodec
import com.ghostdesk.android.walkie.WalkieMic
import java.io.File
import java.nio.file.Files
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** As test_sync.c, and the voice messages of test_chat_page.h. */
class SyncTest {
    private val folder = Files.createTempDirectory("sync").toFile()
    private val net = ChatNet(folder)

    @After
    fun close() = net.close()

    private fun friends(a: ChatPeer, b: ChatPeer) {
        a.friendIds.add(b.id)
        b.friendIds.add(a.id)
    }

    private fun meet(a: ChatPeer, b: ChatPeer) {
        a.sees(b)
        b.sees(a)
    }

    private val ChatPeer.key get() = person.card.value.id

    private fun oneKey(a: ChatPeer, b: ChatPeer) = a.key == b.key

    private fun names(a: ChatPeer, b: ChatPeer) = a.person.card.value.names(b.id)

    private fun paired(a: ChatPeer, b: ChatPeer) = a.trust.find(b.id) != null

    /** What [this] has in the conversation with [of]. */
    private fun ChatPeer.has(of: ChatPeer, text: String) = said(of).count { it.text == text } == 1

    private fun ChatPeer.state(of: ChatPeer, text: String) = said(of).single { it.text == text }.state

    private fun settle() = Thread.sleep(700)

    /** Friends and requests are the same on every own device; who may control one of them is not. */
    @Test
    fun friendsAndRequestsGoToTheOtherOwnDevices() {
        val a = net.peer("fa")
        val c = net.peer("fc")
        val friend = NearbyFriend("1".repeat(32), "Karim", "karim", "phone", 7, true)
        assertTrue(a.friends.add(friend))
        net.pair(a, c)
        meet(a, c)
        net.until("the friend") { c.friends.find(friend.id) != null }
        assertFalse(c.friends.find(friend.id)!!.remote)
        assertTrue(c.friends.requestAdd(NearbyRequests.ASKED, friend.copy(id = "2".repeat(32), name = "Mum", user = "mum", remote = false, since = System.currentTimeMillis() / 1000)))
        net.until("the request") { a.friends.asked.value.size == 1 }
        assertTrue(a.friends.requestEnd(NearbyRequests.ASKED, "2".repeat(32)))
        net.until("answered there too") { c.friends.asked.value.isEmpty() }
        assertTrue(c.friends.remove(friend.id))
        net.until("ended") { a.friends.find(friend.id) == null }
    }

    @Test
    fun twoBecomeOnePersonWithOneHistory() {
        assertEquals(15_000L, SYNC_QUIET_MS)
        val a = net.peer("ma")
        val b = net.peer("mb")
        val c = net.peer("mc")
        friends(a, b)
        friends(c, b)
        a.sees(b)
        c.sees(b)
        assertNull(a.chat.send(b.id, "from ma"))
        assertNull(c.chat.send(b.id, "from mc"))
        net.until("two conversations") { b.has(a, "from ma") && b.has(c, "from mc") }
        assertEquals(2, b.chat.threads.value.size)
        net.pair(a, c)
        meet(a, c)
        net.until("one key") { oneKey(a, c) }
        net.until("one history") { a.has(b, "from mc") && c.has(b, "from ma") }
        assertTrue(names(a, c) && names(c, a))

        // The card that the friend holds follows, and with it the conversations.
        b.restart()
        listOf(a, c).forEach { it.restart(); it.sees(b) }
        assertNull(a.chat.send(b.id, "one"))
        assertNull(c.chat.send(b.id, "two"))
        net.until("one conversation") { b.chat.threads.value.size == 1 && b.has(a, "one") && b.has(a, "two") }
        assertTrue(b.has(a, "from ma") && b.has(a, "from mc"))
        meet(a, c)
        net.until("the rest") { a.has(b, "two") && c.has(b, "one") }
        settle()

        // Again: they meet and nothing is sent.
        a.restart()
        c.restart()
        a.heard.clear()
        c.heard.clear()
        meet(a, c)
        net.until("met") { "have" in a.heard && "have" in c.heard }
        settle()
        assertFalse("rec" in a.heard || "rec" in c.heard || "secret" in a.heard || "secret" in c.heard)

        // Another store on one side: all of it is sent again.
        a.restart()
        val contacts = File(folder, "ma/chat/contacts.json")
        contacts.writeText(contacts.readText().replace(Regex("\"epoch\":\"[0-9a-f]*\""), "\"epoch\":\"00000000000000aa\""))
        File(folder, "mc/chat").listFiles()!!.filter { it.name.endsWith(".jsonl") }.forEach { it.delete() }
        a.restart()
        c.restart()
        assertFalse(c.has(b, "one"))
        meet(a, c)
        net.until("all again") { listOf("from ma", "from mc", "one", "two").all { c.has(b, it) } }
    }

    @Test
    fun whatOneHasComesToTheOtherThroughAThird() {
        val a = net.peer("ca")
        val b = net.peer("cb")
        val c = net.peer("cc")
        val d = net.peer("cd")
        net.pair(a, c)
        net.pair(c, d)
        net.pair(a, d)
        friends(a, b)
        friends(d, b)
        a.sees(b)
        d.sees(b)
        assertNull(a.chat.send(b.id, "hello"))
        assertNull(d.chat.send(b.id, "hello too"))
        net.until("delivered") { a.state(b, "hello") >= ChatState.DELIVERED && d.state(b, "hello too") >= ChatState.DELIVERED }
        a.restart()
        d.restart()
        assertNull(a.chat.send(b.id, "at one end"))
        assertNull(d.chat.send(b.id, "at the other"))
        a.sees(c)
        d.sees(c)
        c.sees(a, d)
        net.until("one key") { oneKey(a, c) && oneKey(c, d) }
        net.until("through the middle") { a.has(b, "at the other") && d.has(b, "at one end") }
        assertEquals(ChatState.WAITING, a.state(b, "at one end"))
        assertNull(a.chat.send(b.id, "live"))
        net.until("live") { d.has(b, "live") }
    }

    @Test
    fun theComputerDeliversWhileThePhoneIsAway() {
        val a = net.peer("aa")
        val b = net.peer("ab")
        val c = net.peer("ac", type = "desktop")
        friends(a, b)
        c.friendIds.add(b.id)
        net.pair(a, c)
        a.sees(c) // only this way round: the phone opens the channel and knows a computer
        net.until("one key") { oneKey(a, c) }
        a.sees(b, c)
        assertNull(a.chat.send(b.id, "hello"))
        net.until("delivered") { a.state(b, "hello") >= ChatState.DELIVERED }
        a.restart()
        a.sees(c)
        net.until("synced") { c.has(b, "hello") }

        // Written while the friend is away, then the phone leaves: the computer delivers, with the file.
        val photo = File(folder, "photo.png").apply { writeBytes(ByteArray(700_000) { (it * 31 + (it shr 9)).toByte() }) }
        assertNull(a.chat.send(b.id, "later"))
        assertNull(a.chat.sendFile(b.id, photo.path, "look"))
        net.until("handed on") { c.has(b, "look") && c.chat.here(c.said(b).single { it.text == "look" }) }
        net.until("held") { a.said(b).filter { it.text != "hello" }.all { it.held } }
        a.restart()
        b.restart()
        meet(c, b)
        net.until("delivered") { b.has(c, "later") && b.has(c, "look") }
        val got = b.said(c).single { it.text == "look" }
        assertTrue(b.chat.here(got) && !got.lost)
        net.until("known") { c.said(b).all { it.state >= ChatState.DELIVERED } }

        // An answer while it is away is there when it is back, and so is `delivered`.
        assertNull(b.chat.send(c.id, "thank you"))
        assertNull(b.chat.send(c.id, "so much"))
        net.until("answered") { c.thread(b).unread == 2 }
        assertEquals(ChatState.WAITING, a.state(b, "later"))
        c.restart()
        a.notices.clear()
        meet(a, c)
        net.until("back") { a.has(b, "so much") && a.has(b, "thank you") && a.state(b, "look") >= ChatState.DELIVERED }
        assertEquals("held stays out of what is shared", ChatState.DELIVERED, a.state(b, "later"))
        settle()
        assertEquals("one notice for both", 1, a.notices.size)

        // Read here, clear and block hold on both.
        a.chat.read(b.id)
        net.until("read") { c.thread(b).unread == 0 }
        assertNull(c.chat.clear(b.id))
        net.until("cleared") { a.said(b).isEmpty() }
        assertNull(a.chat.block(b.id))
        net.until("blocked") { c.chat.send(b.id, "no") == "You blocked this device." }
        assertNull(c.chat.unblock(b.id))
        net.until("unblocked") { a.chat.send(b.id, "yes") == null }
        net.until("yes") { c.has(b, "yes") }

        // Records that break the rules are skipped, and the good one among them is kept.
        val id = "0123456789abcdef".repeat(2)
        val with = a.thread(b).id
        val merged = a.chat.syncMerge(Json.parseToJsonElement("""[7,{},{"r":"x"},{"r":"c","id":"../../etc"},
            {"r":"m","p":"../x","id":"$id","out":true,"state":"seen","at":1,"text":"x"},
            {"r":"m","p":"$with","id":"$id","out":true,"state":"new","at":1,"text":"x"},
            {"r":"m","p":"$with","id":"$id","out":false,"state":"read","at":9000000000000,"sort":9000000000000,
            "text":"the good one"}]""") as JsonArray)
        assertTrue(merged.saved)
        assertEquals(6, merged.skipped)
        assertTrue(a.has(b, "the good one") && a.said(b).none { it.text == "x" })
    }

    @Test
    fun aFriendIsRefused() {
        val a = net.peer("ra")
        val b = net.peer("rb")
        friends(a, b)
        val why = LinkedBlockingQueue<String>()
        assertNull(b.services.open(a.device, "sync") { channel, reason -> why.add(if (channel == null) reason else "open") })
        assertEquals("unpaired", why.poll(20, TimeUnit.SECONDS))
    }

    /** E is there when A removes it, and C is away. [first]: C meets E before A. */
    private fun told(first: Boolean) {
        val a = net.peer("ta$first")
        val c = net.peer("tc$first")
        val e = net.peer("te$first")
        net.pair(a, c)
        net.pair(a, e)
        net.pair(c, e)
        a.sees(c, e)
        net.until("one key") { oneKey(a, c) && oneKey(a, e) }
        settle()
        val old = a.key
        c.restart()
        a.sees(e)
        a.unpair(e.id)
        net.until("told") { !paired(e, a) && e.key != old && a.key != old }
        val kept = a.key
        assertFalse("a removed device drops nobody", e.person.dropped(a.id) || oneKey(a, e))
        if (first) {
            meet(c, e)
            net.until("C is with E") { oneKey(c, e) }
            settle()
            assertTrue(paired(c, a) && !c.person.dropped(a.id))
        }
        c.sees(a, e)
        net.until("removed on C too") { oneKey(a, c) && !paired(c, e) }
        net.until("C tells it too") { !paired(e, c) }
        e.sees(a, c)
        settle()
        assertEquals(kept to kept, a.key to c.key)
        assertTrue(e.key != kept && paired(a, c) && paired(c, a))
        assertTrue(names(a, c) && names(c, a) && !names(a, e) && !names(c, e))
        assertTrue(a.person.dropped(e.id) && c.person.dropped(e.id) && c.trust.removed(e.id))
    }

    @Test
    fun aRemovedDeviceThatHeardOfItNeverWins() = told(first = false)

    @Test
    fun aRemovedDeviceThatHeardOfItNeverWinsAlsoWhenItComesFirst() = told(first = true)

    /** Whom C meets first after the removal. */
    private enum class First { REMOVER, REMOVED, BOTH_AT_ONCE }

    /** C still has the old key and is paired with E, which A removed while both were away. */
    private fun removal(first: First) {
        val a = net.peer("xa")
        val b = net.peer("xb")
        val c = net.peer("xc")
        val e = net.peer("xe")
        net.pair(a, c)
        net.pair(a, e)
        net.pair(c, e)
        listOf(a, c, e).forEach { friends(it, b) }
        a.sees(b)
        assertNull(a.chat.send(b.id, "to all"))
        net.until("delivered") { a.state(b, "to all") >= ChatState.DELIVERED }
        a.sees(c, e)
        net.until("one history") { oneKey(a, c) && oneKey(a, e) && c.has(b, "to all") && e.has(b, "to all") }
        settle()
        listOf(a, c, e).forEach { it.restart() } // nobody hears of it
        val old = a.key
        a.unpair(e.id)
        net.until("a new key") { a.key != old }
        val kept = a.key
        assertNull(a.chat.send(b.id, "without it"))
        if (first == First.REMOVED) {
            meet(c, e)
            assertNull(c.chat.send(b.id, "not known yet"))
            net.until("not known yet") { e.has(b, "not known yet") }
        }
        e.heard.clear()
        if (first == First.REMOVER) c.sees(a) else c.sees(a, e)
        net.until("A's key stays") { oneKey(a, c) && c.has(b, "without it") && !paired(c, e) }
        c.sees(a, e)
        e.sees(a, c)
        assertNull(e.chat.send(b.id, "let me in"))
        assertNull(c.chat.send(b.id, "nor this"))
        net.until("between the two") { a.has(b, "nor this") }
        settle()
        assertEquals(kept, a.key)
        assertTrue(!oneKey(a, e) && c.person.dropped(e.id) && !names(c, e))
        assertFalse(a.has(b, "let me in") || e.has(b, "without it") || e.has(b, "nor this"))
        assertFalse("the new key stays from it: ${e.heard}", "secret" in e.heard)
        // Until C has heard of the removal, E is an own device and gets what C had before.
        if (first == First.REMOVER) assertFalse("nothing at all: ${e.heard}", "rec" in e.heard)

        // `Pair again` on A.
        // C tells E once, and only when E was in reach as C heard of the removal.
        if (first != First.REMOVER) net.until("told") { !paired(e, c) }
        assertTrue(a.trust.allow(e.id))
        net.pair(a, e)
        a.owner.allow(e.id)
        meet(a, e)
        net.until("back") { oneKey(a, e) && e.has(b, "without it") && a.has(b, "let me in") }
        assertTrue(a.key == kept && names(a, e) && paired(a, c))
    }

    @Test
    fun aRemovalReachesTheThirdDevice() = removal(First.REMOVER)

    @Test
    fun aRemovalReachesTheThirdDeviceAlsoWhenItMetTheRemovedOneFirst() = removal(First.REMOVED)

    @Test
    fun aRemovalReachesTheThirdDeviceAlsoWhenItMeetsBothAtOnce() = removal(First.BOTH_AT_ONCE)

    @Test
    fun theOthersStayThePersonWhenOneLeaves() {
        val a = net.peer("la")
        val c = net.peer("lc")
        val e = net.peer("le")
        net.pair(a, c)
        net.pair(a, e)
        net.pair(c, e)
        a.sees(c, e)
        c.sees(e)
        net.until("one key") { oneKey(a, c) && oneKey(a, e) }
        settle()
        val before = c.person.card.value
        assertTrue(a.trust.setAccount(null))
        a.owner.renew()
        listOf(c, e).forEach { sendUnpair(it.device, { null }, a.identity, left = true) }
        net.until("without it") { c.person.dropped(a.id) && e.person.dropped(a.id) && oneKey(c, e) && c.key != before.id }
        assertTrue(c.person.card.value.replaces(before))
        assertTrue(paired(c, e) && !names(c, a) && names(c, e) && a.key != c.key)
    }

    @Test
    fun voiceMessages() {
        val a = net.peer("va")
        val b = net.peer("vb")
        friends(a, b)
        meet(a, b)
        assertNull(a.chat.send(b.id, "hi"))
        net.until("hi") { b.has(a, "hi") }
        val sound = WalkieTest.Sound()
        val codecs = LinkedBlockingQueue<WalkieTest.Voice>()
        fun codec(): WalkieCodec = WalkieTest.Voice().also(codecs::add)

        assertFalse(ChatVoice(a.chat, sound, { WalkieTest.Voice().also { it.available = false } }).canRecord)
        val voice = ChatVoice(a.chat, sound, ::codec)
        assertEquals("Open Lightsout to talk.", voice.record(b.id))
        voice.screen(true)
        assertTrue(voice.canRecord)
        assertEquals("That device is not known.", voice.record("0".repeat(32)))
        sound.permission = WalkieMic.ASK
        assertEquals("The microphone is not allowed.", voice.record(b.id))
        sound.permission = WalkieMic.READY

        assertNull(voice.record(b.id))
        assertTrue(sound.recording && voice.state.value.contact == b.id)
        assertNull(voice.finish(true)) // under half a second
        assertFalse(sound.recording)
        assertNull(voice.record(b.id))
        net.until("a second") { voice.state.value.ms >= 1000 }
        assertNull(voice.finish(false)) // thrown away
        assertTrue(a.said(b).none { it.kind == ChatKind.VOICE } && voice.state.value.contact.isEmpty())

        assertNull(voice.record(b.id))
        net.until("a second") { voice.state.value.ms >= 1000 }
        voice.screen(false) // the microphone closes, what was recorded stays
        assertFalse(sound.recording || voice.state.value.recording)
        voice.screen(true)
        assertNull(voice.finish(true))
        fun message(): ChatMessage? = b.said(a).find { it.kind == ChatKind.VOICE }
        net.until("arrived") { message() != null }
        val file = message()!!.file!!
        assertEquals(CHAT_VOICE_MIME, file.mime)
        assertEquals("[length][packet] of three bytes", file.ms / 20 * 5, file.size)

        val there = WalkieTest.Sound()
        val player = ChatVoice(b.chat, there, ::codec).also { it.screen(true) }
        assertNull(player.play(message()!!))
        assertEquals(message()!!.id, player.state.value.message)
        net.until("heard to its end") { player.state.value.message.isEmpty() }
        assertEquals(file.ms / 20, there.heard.size.toLong())

        // Cut short, with a packet that is too long: the good one is heard.
        val bent = byteArrayOf(1, 0x91.toByte()) + ByteArray(401) + byteArrayOf(0, 1, 5, 0, 9, 1)
        assertNull(b.chat.sendVoice(a.id, bent, 60))
        there.heard.clear()
        assertNull(player.play(b.said(a).last { it.kind == ChatKind.VOICE }))
        net.until("over") { player.state.value.message.isEmpty() }
        assertEquals(1, there.heard.size)
        assertEquals("This file is not here.", player.play(b.said(a).first { it.text == "hi" }))
    }
}
