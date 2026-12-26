package com.ghostdesk.android

import com.ghostdesk.android.chat.CHAT_KEEP
import com.ghostdesk.android.chat.CHAT_LINES_MAX
import com.ghostdesk.android.chat.CHAT_QUIET_MS
import com.ghostdesk.android.chat.CHAT_TEXT_MAX
import com.ghostdesk.android.chat.ChatLog
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatService
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.ChatStore
import com.ghostdesk.android.chat.ChatThread
import com.ghostdesk.android.chat.chatClean
import com.ghostdesk.android.chat.chatCut
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyService
import com.ghostdesk.android.nearby.NearbyService.Role
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.ui.chat.chatLinks
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.nio.file.Files
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

/** As test_chat.c. */
class ChatTest {
    private val here = InetAddress.getByName("127.0.0.1")
    private val folder = Files.createTempDirectory("chat").toFile()
    private val listeners = mutableListOf<ServerSocket>()
    private val all = mutableListOf<NearbyServices>()

    private fun message(i: Int) = ChatMessage("%032x".format(i), false, "line", i.toLong(), ChatState.NEW)

    @After
    fun close() {
        all.forEach { it.closeAll() }
        listeners.forEach { it.close() }
        folder.deleteRecursively()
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

    private inner class Peer(val name: String, val own: Boolean, private val quietMs: Long = CHAT_QUIET_MS) {
        val opened = LinkedBlockingQueue<NearbyChannel>()
        val identity = testIdentity()
        val listener = ServerSocket(0, 50, here).also(listeners::add)
        val notices = LinkedBlockingQueue<ChatThread>()
        val device = NearbyDevice(identity.id, name, "phone", here, listener.localPort)
        val services = NearbyServices(
            { name }, { "" }, { device, _, _ -> nearbyConnect(here, device.port, device.id, identity) },
            { id -> if (own) NearbyPaired(id, "Own", "phone", 0) else null }, { false }, { true }, { true }
        ).also(all::add)
        var chat = start()

        fun start() =
            ChatService(File(folder, name), services, { "" }, notify = { notices.add(it) }, quietMs = quietMs)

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
            services.register(object : NearbyServiceHandler {
                override val name = "chat"
                override val quietMs get() = chat.quietMs
                override fun judge(ask: NearbyServiceAsk) = chat.judge(ask)
                override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
                    opened.add(channel)
                    chat.onOpen(channel, ask)
                }
                override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) = chat.onPacket(channel, kind, data)
                override fun onClose(channel: NearbyChannel, reason: String) = chat.onClose(channel, reason)
            })
        }

        fun messages(of: Peer) = chat.threadOf(of.identity.id).messages
    }

    private fun until(what: String, check: () -> Boolean) {
        val end = System.nanoTime() + 20_000_000_000
        while (!check()) {
            check(System.nanoTime() < end) { what }
            Thread.sleep(10)
        }
    }

    private fun Peer.delivered(to: Peer, count: Int) =
        until("$count delivered") { messages(to).count { it.state == ChatState.DELIVERED } == count }

    @Test
    fun waitsThenDeliversInOrderOnceAndBlocks() {
        val a = Peer("a", true)
        val b = Peer("b", true)
        assertEquals("That device is not known.", a.chat.send(b.identity.id, "x"))
        a.chat.devicesChanged(listOf(b.device))
        assertNull(a.chat.send(b.identity.id, "one"))
        a.delivered(b, 1)
        assertNull(a.chat.send(b.identity.id, "two"))
        Thread.sleep(2) // one millisecond, one (sort, id) order: the ids are random
        assertNull(a.chat.send(b.identity.id, "three"))
        a.delivered(b, 3)
        assertEquals(listOf("one", "two", "three"), b.messages(a).map { it.text })
        assertEquals(3, b.chat.threadOf(a.identity.id).unread)
        assertEquals("at most one notice in three seconds", 1, b.notices.size)
        b.chat.show(a.identity.id)
        assertEquals(0, b.chat.threadOf(a.identity.id).unread)

        // One that B has, and A believes unsent: acknowledged again, not stored twice.
        val history = File(folder, "a/${b.identity.id}.jsonl")
        history.writeText(history.readLines().first().replace("delivered", "waiting") + "\n")
        a.chat = a.start()
        a.chat.devicesChanged(listOf(b.device))
        a.delivered(b, 1)
        assertEquals(3, b.messages(a).size)

        // Offline, then delivered when the device appears.
        a.services.closeAll()
        a.chat = a.start()
        assertNull(a.chat.send(b.identity.id, "later"))
        assertEquals(ChatState.WAITING, a.messages(b).last().state)
        a.chat.devicesChanged(listOf(b.device))
        a.delivered(b, 2)
        assertEquals("later", b.messages(a).last().text)

        // Block wins also over an own device.
        assertNull(b.chat.block(a.identity.id))
        assertNull(a.chat.send(b.identity.id, "no"))
        Thread.sleep(500)
        assertEquals(ChatState.WAITING, a.messages(b).last().state)
        assertEquals(4, b.messages(a).size)
        assertEquals("You blocked this device.", b.chat.send(a.identity.id, "x"))
        assertTrue(a.identity.id in ChatStore(File(folder, "b")).blocked)
        assertNull(b.chat.unblock(a.identity.id))
    }

    @Test
    fun aQuietChannelClosesAndAMessageGoesOverANewOne() {
        assertEquals(15_000L, CHAT_QUIET_MS)
        val a = Peer("qa", true, 200)
        val b = Peer("qb", true, 200)
        a.chat.devicesChanged(listOf(b.device))
        assertNull(a.chat.send(b.identity.id, "one"))
        a.delivered(b, 1)
        until("closed") { !a.services.busy.value && !b.services.busy.value }
        a.opened.clear()
        assertNull(a.chat.send(b.identity.id, "two"))
        a.delivered(b, 2)
        a.opened.poll(20, TimeUnit.SECONDS)!!.close("quiet")
        assertNull(a.chat.send(b.identity.id, "as it closes"))
        a.delivered(b, 3)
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

    @Test
    fun aStrangerIsAskedAboutOnce() {
        val a = Peer("sa", false)
        val b = Peer("sb", false)
        a.chat.devicesChanged(listOf(b.device))
        assertNull(a.chat.send(b.identity.id, "hello"))
        until("a request") { b.services.prompts.value.size == 1 }
        assertEquals("chat", b.services.prompts.value.single().service)
        assertTrue(b.services.answer(b.services.prompts.value.single().id, true))
        a.delivered(b, 1)
        assertTrue(a.identity.id in ChatStore(File(folder, "sb")).accepted)
        a.services.closeAll()
        a.chat = a.start()
        b.chat = b.start()
        a.chat.devicesChanged(listOf(b.device))
        assertNull(a.chat.send(b.identity.id, "me again"))
        a.delivered(b, 2)
        assertTrue(b.services.prompts.value.isEmpty())
        assertNull(b.chat.block(a.identity.id))
        assertTrue(a.identity.id !in ChatStore(File(folder, "sb")).accepted)
    }
}
