package com.ghostdesk.android

import com.ghostdesk.android.chat.CHAT_QUIET_MS
import com.ghostdesk.android.chat.ChatFiles
import com.ghostdesk.android.chat.ChatPeople
import com.ghostdesk.android.chat.ChatService
import com.ghostdesk.android.chat.ChatSource
import com.ghostdesk.android.chat.ChatSources
import com.ghostdesk.android.chat.ChatThread
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.receiveFiles
import java.io.ByteArrayOutputStream
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.LinkedBlockingQueue

/** Downloads of a test peer: files in [folder], under the names they were saved with. */
class ChatDownloads(private val folder: File) : NearbyStore {
    override fun freeBytes() = Long.MAX_VALUE
    override fun create(name: String) = object : NearbyStore.Saver {
        private val bytes = ByteArrayOutputStream()
        private val target = File(folder.apply { mkdirs() }, name)
        override fun write(buffer: ByteArray, count: Int) = bytes.write(buffer, 0, count)
        override fun commit() = target.writeBytes(bytes.toByteArray())
        override fun discard() {}
        override val location: String get() = target.path
    }
}

/** A link is the path of a file. */
private object FileSources : ChatSources {
    override fun source(uri: String): ChatSource? = File(uri).takeIf { it.isFile }?.let {
        ChatSource(it.name, "application/octet-stream", it.length(), it.lastModified()) { it.inputStream() }
    }
}

/** A phone of the test, listening on this computer. */
class ChatPeer(private val net: ChatNet, val name: String, private val quietMs: Long, private val old: Boolean) {
    val identity = testIdentity()
    val id: String = identity.id
    val friendIds: MutableSet<String> = java.util.concurrent.ConcurrentHashMap.newKeySet()
    val pairedIds: MutableSet<String> = java.util.concurrent.ConcurrentHashMap.newKeySet()
    val person = Person(File(net.folder, "$name/nearby"), id).also { it.refresh(name, emptyList()) }
    val opened = LinkedBlockingQueue<NearbyChannel>()
    val notices = LinkedBlockingQueue<ChatThread>()
    val downloads = File(net.folder, "$name/downloads")
    private val listener = ServerSocket(0, 50, net.here).also(net.listeners::add)
    val device = NearbyDevice(id, name, "phone", net.here, listener.localPort)
    val services = NearbyServices(
        { name }, { "" }, { device, _, _ -> nearbyConnect(net.here, device.port, device.id, identity) },
        { other -> if (other in pairedIds) NearbyPaired(other, "Own", "phone", 0) else null }, { false }, { true },
        { true }, friend = { it in friendIds }
    ).also(net.all::add)

    private val people = object : ChatPeople {
        override fun ownId() = id
        override fun card(): PersonCard? = if (old) null else person.card.value
        override fun dropped(id: String) = person.dropped(id)
        override fun paired() = pairedIds.toList()
        override fun friend(id: String) = id in friendIds
        override fun friends() = friendIds.toList()
    }

    var chat = start()

    fun start() = ChatService(
        File(net.folder, "$name/chat"), services, { "" }, people,
        ChatFiles(File(net.folder, "$name/chat"), FileSources, ChatDownloads(downloads)),
        notify = { notices.add(it) }, quietMs = quietMs
    )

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
            override fun answerArgs(ask: NearbyServiceAsk) = chat.answerArgs(ask)
            override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
                opened.add(channel)
                chat.onOpen(channel, ask)
            }
            override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) = chat.onPacket(channel, kind, data)
            override fun onClose(channel: NearbyChannel, reason: String) = chat.onClose(channel, reason)
        })
    }

    fun thread(of: ChatPeer): ChatThread = chat.threadOf(of.id)

    fun said(of: ChatPeer) = thread(of).messages
}

/** The peers of one test, in [folder]. */
class ChatNet(val folder: File) {
    val here: InetAddress = InetAddress.getByName("127.0.0.1")
    val listeners = mutableListOf<ServerSocket>()
    val all = mutableListOf<NearbyServices>()

    fun peer(name: String, quietMs: Long = CHAT_QUIET_MS, old: Boolean = false) = ChatPeer(this, name, quietMs, old)

    /** [a] and [b] are paired and share one person key. */
    fun samePerson(a: ChatPeer, b: ChatPeer) {
        a.pairedIds.add(b.id)
        b.pairedIds.add(a.id)
        val ours = a.person.share()
        val theirs = b.person.share()
        if (ours.stays(theirs.id, theirs.since, theirs.gen)) check(b.person.adopt(ours))
        else check(a.person.adopt(theirs))
        a.person.refresh(a.name, a.pairedIds)
        b.person.refresh(a.name, b.pairedIds)
    }

    fun until(what: String, check: () -> Boolean) {
        val end = System.nanoTime() + 20_000_000_000
        while (!check()) {
            check(System.nanoTime() < end) { what }
            Thread.sleep(10)
        }
    }

    fun close() {
        all.forEach { it.closeAll() }
        listeners.forEach { it.close() }
        folder.deleteRecursively()
    }
}
