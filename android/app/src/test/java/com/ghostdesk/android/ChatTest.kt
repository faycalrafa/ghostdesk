package com.ghostdesk.android

import com.ghostdesk.android.chat.CHAT_KEEP
import com.ghostdesk.android.chat.CHAT_LINES_MAX
import com.ghostdesk.android.chat.CHAT_QUIET_MS
import com.ghostdesk.android.chat.CHAT_TEXT_MAX
import com.ghostdesk.android.chat.ChatLog
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.chat.ChatKind
import com.ghostdesk.android.chat.chatClean
import com.ghostdesk.android.chat.chatCut
import com.ghostdesk.android.chat.chatPreview
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyPairer
import com.ghostdesk.android.nearby.NearbyParted
import com.ghostdesk.android.nearby.NearbyTrust
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.NearbyService
import com.ghostdesk.android.nearby.NearbyService.Role
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.nearbyUnpairLeft
import com.ghostdesk.android.nearby.nearbyUnpairMessage
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.sendUnpair
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.ui.chat.chatLinks
import com.ghostdesk.android.ui.chat.newPeople
import com.ghostdesk.android.ui.chat.askDevices
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.chat.ChatThread
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.nio.file.Files
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

/** As test_chat.c. */
class ChatTest {
    private val here = InetAddress.getByName("127.0.0.1")
    private val folder = Files.createTempDirectory("chat").toFile()
    private val net = ChatNet(folder)

    private fun message(i: Int) = ChatMessage("%032x".format(i), false, "line", i.toLong(), ChatState.NEW)

    @After
    fun close() {
        net.close()
    }

    @Test
    fun an_offline_device_on_a_contacts_card_is_nobody_new() {
        val away = "e".repeat(32)
        val friends = listOf(NearbyFriend(away, "Karim's old tablet", "", "phone", 1, false))
        val person = ChatThread("9".repeat(32), "karim", false, emptyList(), ids = setOf("9".repeat(32), away))
        assertEquals(listOf(away), newPeople(emptyList(), emptyList(), emptySet(), friends).map { it.id })
        assertEquals(emptyList<String>(), newPeople(listOf(person), emptyList(), emptySet(), friends).map { it.id })
    }

    @Test
    fun somebody_not_written_to_yet_is_one_entry_with_the_username() {
        val (phone, laptop) = listOf("a".repeat(32), "b".repeat(32))
        val person = "9".repeat(32)
        val friends = listOf(phone, laptop).map { NearbyFriend(it, "device", "karim", "phone", 1, false, person) }
        val near = listOf(NearbyDevice(laptop, "Laptop", "desktop", emptyList(), user = "karim"))
        assertEquals(listOf(laptop to "karim"), newPeople(emptyList(), near, emptySet(), friends).map { it.id to it.name })
        assertEquals(listOf("karim"), newPeople(emptyList(), emptyList(), emptySet(), friends).map { it.name })
        val nameless = near.map { it.copy(user = "") }
        assertEquals("a device is nobody", emptyList<String>(), newPeople(emptyList(), nameless, emptySet(), emptyList()).map { it.name })
    }

    @Test
    fun an_ask_says_who_asked_for_what_and_is_offered_only_where_it_can_be_done() {
        val ask = ChatMessage("%032x".format(1), true, "screen", 1, ChatState.WAITING, ChatKind.ASK)
        assertEquals("You asked to see Samira's screen", chatPreview(ask, "Samira"))
        assertEquals("Samira asked to see your screen", chatPreview(ask.copy(out = false), "Samira"))
        val phone = NearbyDevice("a".repeat(32), "phone", "phone", emptyList())
        val friends = setOf(phone.id)
        assertEquals(emptyList<NearbyDevice>(), askDevices("control", listOf(phone), friends))
        assertEquals(listOf(phone), askDevices("screen", listOf(phone), friends))
        assertEquals(emptyList<NearbyDevice>(), askDevices("folders", listOf(phone), emptySet()))
    }

    @Test
    fun history() {
        val peer = "0123456789abcdef".repeat(2)
        assertThrows(IllegalArgumentException::class.java) { ChatLog(folder, "../x") }
        assertThrows(IllegalArgumentException::class.java) { ChatLog(folder, "../456789abcdef0123456789abcdef") }
        assertThrows(IllegalArgumentException::class.java) { ChatLog(folder, peer.uppercase()) }
        var log = ChatLog(folder, peer)
        repeat(CHAT_LINES_MAX) { assertTrue(log.add(message(it))) }
        assertEquals(CHAT_LINES_MAX, log.messages.size)
        log.add(message(CHAT_LINES_MAX))
        assertEquals(CHAT_KEEP, log.messages.size)
        assertEquals(201L, log.messages.first().at)
        File(folder, "$peer.jsonl").appendText("{broken\n{\"id\":\"x\"}\n{\"id\":\"cut")
        log = ChatLog(folder, peer)
        assertEquals(CHAT_KEEP, log.messages.size)
        log.add(message(5000)) // not glued to the cut line
        assertEquals(5000L, ChatLog(folder, peer).messages.last().at)
        assertTrue(log.delete() && !File(folder, "$peer.jsonl").exists())
    }

    @Test
    fun aSeenMessageIsKept() {
        val peer = "0123456789abcdef".repeat(2)
        assertTrue(ChatLog(folder, peer).add(ChatMessage("%032x".format(1), true, "line", 1, ChatState.SEEN)))
        assertEquals(ChatState.SEEN, ChatLog(folder, peer).messages.single().state)
    }

    @Test
    fun texts() {
        assertEquals("a \tb\n  ", chatClean("a\u0001\tb\n\u007f\u0085"))
        assertNull(chatClean(""))
        assertNull(chatClean("\ud800"))
        val ghost = "\ud83d\udc7b"
        assertNotNull(chatClean(ghost.repeat(CHAT_TEXT_MAX)))
        assertNull(chatClean(ghost.repeat(CHAT_TEXT_MAX + 1)))
        assertEquals(ghost.repeat(2), chatCut(ghost.repeat(5), 2))
        val text = "see https://a.example/x). and https://b.example\u202Egpj"
        assertEquals(listOf("https://a.example/x", "https://b.example"), chatLinks(text).map { text.substring(it) })
    }

    private fun peer(name: String, quietMs: Long = CHAT_QUIET_MS, old: Boolean = false) = net.peer(name, quietMs, old)

    private fun friends(a: ChatPeer, b: ChatPeer) {
        a.friendIds.add(b.id)
        b.friendIds.add(a.id)
    }

    private fun ChatPeer.delivered(to: ChatPeer, count: Int) =
        net.until("$count delivered to ${to.name}") { said(to).count { it.out && it.state >= ChatState.DELIVERED } == count }

    @Test
    fun nothingIsReadBeforeTheFirstUse() {
        val a = peer("lazy")
        assertFalse(File(folder, "lazy/chat").exists())
        assertTrue(a.chat.threads.value.isEmpty())
        assertTrue(a.chat.load())
        assertTrue(File(folder, "lazy/chat/contacts.json").isFile)
    }

    @Test
    fun deliversSeesAnswersAndRemoves() {
        val a = peer("a")
        val b = peer("b")
        friends(a, b)
        assertEquals("That device is not known.", a.chat.send(b.id, "x"))
        a.chat.devicesChanged(listOf(b.device))
        assertNull(a.chat.send(b.id, "one"))
        Thread.sleep(2) // one millisecond, one (sort, id) order: the ids are random
        assertNull(a.chat.send(b.id, "two"))
        a.delivered(b, 2)
        assertEquals(listOf("one", "two"), b.said(a).map { it.text })
        assertEquals(2, b.thread(a).unread)
        assertEquals("at most one notice in three seconds", 1, b.notices.size)
        assertEquals("from the device's conversation to the person's", a.person.card.value.id, b.thread(a).id)
        b.chat.show(a.id)
        assertEquals(0, b.thread(a).unread)
        net.until("seen comes back") { a.said(b).all { it.state == ChatState.SEEN } }

        val first = b.said(a).first().id
        assertNull(b.chat.react(a.id, first, "\u2764"))
        assertNull(b.chat.send(a.id, "answer", reply = first))
        net.until("the reaction") { a.thread(b).reactions[first] == ("" to "\u2764") }
        net.until("the reply") { a.said(b).any { it.reply == first && it.text == "answer" } }
        assertNull(a.chat.remove(b.id, first))
        assertTrue(a.said(b).first().gone && a.said(b).first().text.isEmpty())
        assertNull(a.chat.setTalk(b.id, ChatTalk.ON))
        assertEquals(ChatTalk.ON, a.thread(b).talk)
        a.chat.show(b.id)
        assertNull(a.chat.clear(b.id))
        assertEquals("a cleared one keeps its name on screen", b.person.card.value.id, a.chat.threads.value.single().id)
        a.chat.leave(b.id)
        assertTrue(a.said(b).isEmpty())

        // Offline, then delivered when the device appears, also after a restart.
        a.services.closeAll()
        a.chat = a.start()
        assertNull(a.chat.send(b.id, "later"))
        assertEquals(ChatState.WAITING, a.said(b).last().state)
        a.chat.devicesChanged(listOf(b.device))
        a.delivered(b, 1)

        assertNull(b.chat.block(a.id))
        assertEquals("You blocked this device.", b.chat.send(a.id, "x"))
        assertNull(a.chat.send(b.id, "no"))
        Thread.sleep(500)
        assertEquals(ChatState.WAITING, a.said(b).last().state)
        b.chat = b.start()
        assertTrue(b.thread(a).blocked)
        assertNull(b.chat.unblock(a.id))
    }

    @Test
    fun aQuietChannelClosesAndAMessageGoesOverANewOne() {
        assertEquals(15_000L, CHAT_QUIET_MS)
        val a = peer("qa", 200)
        val b = peer("qb", 200)
        friends(a, b)
        a.chat.devicesChanged(listOf(b.device))
        assertNull(a.chat.send(b.id, "one"))
        a.delivered(b, 1)
        net.until("closed") { !a.services.busy.value && !b.services.busy.value }
        a.opened.clear()
        assertNull(a.chat.send(b.id, "two"))
        a.delivered(b, 2)
        a.opened.poll(20, TimeUnit.SECONDS)!!.close("quiet")
        assertNull(a.chat.send(b.id, "as it closes"))
        a.delivered(b, 3)
    }

    @Test
    fun aPeerOfVersionOneGetsOnlyText() {
        val a = peer("va")
        val b = peer("vb", old = true)
        friends(a, b)
        a.chat.devicesChanged(listOf(b.device))
        assertNull(a.chat.send(b.id, "to the old one"))
        a.delivered(b, 1)
        assertEquals(b.id, a.thread(b).id)
        assertEquals("Update the app on vb's device.", a.chat.send(b.id, "x", reply = a.said(b).single().id))
        assertEquals("Update the app on vb's device.", a.chat.react(b.id, a.said(b).single().id, "+"))
    }

    @Test
    fun twoDevicesOfOnePersonAreOneConversation() {
        val a = peer("phone")
        val b = peer("other")
        val c = peer("computer")
        net.samePerson(a, c)
        friends(a, b)
        c.friendIds.add(b.id)
        assertEquals("That is one of your own devices.", a.chat.send(c.id, "me"))
        a.chat.devicesChanged(listOf(b.device))
        assertNull(a.chat.send(b.id, "from the phone"))
        a.delivered(b, 1)
        assertTrue("a friend's computer may ask when only paired devices may", b.chat.welcomed(c.id))
        assertFalse(b.chat.welcomed("f".repeat(32)))
        c.chat.devicesChanged(listOf(b.device))
        assertNull(c.chat.send(b.id, "from the computer"))
        net.until("both") { b.said(a).size == 2 }
        assertEquals(1, b.chat.threads.value.size)
        assertTrue(b.services.prompts.value.isEmpty())
        assertNull(b.chat.block(b.thread(a).id))
        assertFalse(b.chat.welcomed(c.id))
        assertNull(c.chat.send(b.id, "let me in"))
        Thread.sleep(500)
        assertEquals(ChatState.WAITING, c.said(b).last().state)
    }

    @Test
    fun aStrangerIsAskedAboutOnceWhateverCardItShows() {
        val a = peer("sa")
        val b = peer("sb")
        a.chat.devicesChanged(listOf(b.device))
        assertNull(a.chat.send(b.id, "hello"))
        net.until("a request") { b.services.prompts.value.size == 1 }
        assertEquals("chat", b.services.prompts.value.single().service)
        assertTrue(b.services.answer(b.services.prompts.value.single().id, true))
        a.delivered(b, 1)
        a.services.closeAll()
        a.chat = a.start()
        b.chat = b.start()
        // Who was written to answers over a channel of its own, and is not asked about.
        b.chat.devicesChanged(listOf(a.device))
        assertNull(b.chat.send(a.id, "my answer"))
        b.delivered(a, 1)
        assertTrue(a.services.prompts.value.isEmpty())
        a.chat.devicesChanged(listOf(b.device))
        assertNull(a.chat.send(b.id, "me again"))
        a.delivered(b, 2)
        assertTrue(b.services.prompts.value.isEmpty())

        // "Block" on the request of a stranger blocks the person it showed.
        val e = peer("se")
        e.chat.devicesChanged(listOf(b.device))
        assertNull(e.chat.send(b.id, "and me"))
        net.until("a request") { b.services.prompts.value.size == 1 }
        val prompt = b.services.prompts.value.single()
        assertTrue(b.services.answer(prompt.id, false))
        assertNull(b.chat.block(prompt.peer.id, prompt.peer.name))
        assertEquals(e.person.card.value.id, b.thread(e).id)
        assertTrue(b.thread(e).blocked)
    }

    @Test
    fun unpairSaysWhetherTheDeviceLeft() {
        assertFalse(nearbyUnpairLeft(nearbyUnpairMessage()))
        assertTrue(nearbyUnpairLeft(nearbyUnpairMessage(left = true)))
        val a = peer("ua")
        val b = peer("ub")
        val trust = NearbyTrust(File(folder, "trust"))
        val parted = CopyOnWriteArrayList<Boolean>()
        val pairer = NearbyPairer(
            { b.identity }, trust, { NearbyWho.EVERYONE }, { "ub" }, { _, _ -> throw AssertionError() },
            waits = NearbyWaits(), onParted = { _, left -> parted.add(left) }
        ) {}
        val listener = java.net.ServerSocket(0, 50, java.net.InetAddress.getByName("127.0.0.1")).also(net.listeners::add)
        background {
            while (true) listener.accept().let {
                val visit = NearbyGuard().enter(it.inetAddress, it.localAddress)!!
                receiveFiles(it, visit, b.identity, { true }, MemoryStore(), Recorder(), pairing = pairer)
            }
        }
        val there = NearbyDevice(b.id, "ub", "phone", listener.inetAddress, listener.localPort)
        for (left in listOf(true, false)) {
            assertTrue(trust.add(NearbyPaired(a.id, "ua", "phone", 0)))
            sendUnpair(there, { null }, a.identity, left = left)
        }
        net.until("both") { parted.size == 2 }
        assertEquals(listOf(true, false), parted.toList())

        // A removed phone drops nobody: it becomes another person.
        val person = Person(File(folder, "removed"), a.id)
        person.refresh("ua", listOf(b.id))
        val before = person.card.value.id
        assertTrue(person.parted(b.id, NearbyParted.THERE))
        assertTrue(person.card.value.id != before && !person.dropped(b.id))
    }

    @Test
    fun whatTheServiceIsFor() {
        val transfer = NearbyTransfer("1", false, "p", "Peer")
        val done = transfer.copy(state = NearbyState.DONE)
        assertEquals(Role.WALKIE, NearbyService.role(true, listOf(transfer), true, "one"))
        assertEquals(Role.READY, NearbyService.role(true, listOf(transfer), true, null))
        assertEquals(Role.TRANSFER, NearbyService.role(false, listOf(transfer), true, null))
        assertEquals(Role.LINK, NearbyService.role(false, listOf(done), true, null))
        assertEquals(Role.NONE, NearbyService.role(false, listOf(done), false, null))
        assertEquals(Role.NONE, NearbyService.role(false, emptyList(), false, null))
    }
}
