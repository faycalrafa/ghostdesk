package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import java.io.File
import java.security.SecureRandom
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

internal const val CHAT_SERVICE = "chat"
private const val NOTICE_GAP_MS = 3_000L

/** A channel nobody writes over closes. */
internal const val CHAT_QUIET_MS = 15_000L

data class ChatThread(
    val id: String, val name: String, val blocked: Boolean, val messages: List<ChatMessage>
) {
    val unread: Int get() = messages.count { it.state == ChatState.NEW }
}

/** The service `chat`, as gd_chat.c. Every function is safe from any thread and may write files. */
class ChatService(
    folder: File, private val services: NearbyServices,
    /** What the lists call a device; empty when nobody knows it. */
    private val known: (String) -> String,
    private val notify: (ChatThread) -> Unit = {},
    /** The thread was seen or is gone. */
    private val unnotify: (String) -> Unit = {},
    private val clock: () -> Long = { System.nanoTime() / 1_000_000 },
    override val quietMs: Long = CHAT_QUIET_MS
) : NearbyServiceHandler {
    override val name = CHAT_SERVICE

    private val store = ChatStore(folder)
    private val channels = mutableListOf<NearbyChannel>()

    /** Asked for, not yet answered. */
    private val pending = mutableSetOf<String>()
    private var devices = emptyMap<String, NearbyDevice>()
    private val noticed = mutableMapOf<String, Long>()

    /** The thread on screen. */
    private var open = ""

    private val now = MutableStateFlow(snapshot())
    val threads: StateFlow<List<ChatThread>> = now.asStateFlow()

    private fun thread(id: String) = ChatThread(id, store.names[id].orEmpty(), id in store.blocked, store.logs[id]?.messages?.toList().orEmpty())

    private fun snapshot() = store.logs.keys.map(::thread).filter { it.messages.isNotEmpty() || it.blocked }

    private fun publish() {
        now.value = snapshot()
    }

    private fun name(id: String) = devices[id]?.name ?: known(id)

    private fun rename(id: String, next: String): Boolean {
        if (next.isEmpty() || store.names[id] == next) return false
        store.names[id] = next
        return true
    }

    /* ---- the service ---- */

    @Synchronized
    override fun judge(ask: NearbyServiceAsk): NearbyVerdict = when {
        ask.id in store.blocked -> NearbyVerdict.TurnAway("hidden")
        ask.relation != NearbyRelation.STRANGER || ask.id in store.accepted -> NearbyVerdict.LetIn()
        else -> NearbyVerdict.AskOwner
    }

    @Synchronized
    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        pending.remove(ask.id)
        if (ask.id in store.blocked) return channel.close("ended")
        channels.add(channel)
        var changed = false
        // A stranger comes this far only after the owner said yes, now or before.
        if (channel.incoming && ask.relation == NearbyRelation.STRANGER && ask.id !in store.accepted) {
            if (store.accepted.size >= CHAT_PEERS_MAX) store.accepted.removeAt(0) // asked again later
            store.accepted.add(ask.id)
            changed = true
        }
        if (ask.id in store.logs && rename(ask.id, ask.name)) changed = true
        if (changed) store.save()
        flush(ask.id, channel)
        publish()
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (kind != NearbyPacket.JSON) return
        val root = runCatching { Json.parseToJsonElement(String(data)) as JsonObject }.getOrNull() ?: return
        fun string(key: String) = (root[key] as? JsonPrimitive)?.takeIf { it.isString }?.content
        val id = string("id")?.takeIf(::chatIdOk) ?: return
        val notice = synchronized(this) {
            when (string("t")) {
                "msg" -> {
                    val at = (root["at"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull
                    val text = string("text")?.let(::chatClean)
                    if (at == null || text == null) null else receive(channel, id, text, at)
                }
                "ack" -> null.also { acknowledged(channel, id) }
                else -> null
            }
        }
        notice?.let(notify)
    }

    @Synchronized
    override fun onClose(channel: NearbyChannel, reason: String) {
        if (!channel.incoming) pending.remove(channel.peer)
        // A message written while it closed for being quiet goes at once. After any other end it waits until the
        // device appears or a channel opens, or two devices could reconnect without end.
        if (channels.remove(channel) && reason == "quiet") deliver(channel.peer)
    }

    /** A text received; returns the thread when the owner is to be told. */
    private fun receive(channel: NearbyChannel, id: String, text: String, at: Long): ChatThread? {
        val device = channel.peer
        if (device in store.blocked || !chatIdOk(device)) return null
        val log = store.log(device)
        var notice = false
        if (log.messages.none { !it.out && it.id == id }) {
            if (device !in store.names && rename(device, name(device))) store.save()
            val seen = open == device
            if (!log.add(ChatMessage(id, false, text, at, if (seen) ChatState.READ else ChatState.NEW))) return null
            val last = noticed[device]
            if (!seen && (last == null || clock() - last >= NOTICE_GAP_MS)) {
                noticed[device] = clock()
                notice = true
            }
            publish()
        }
        channel.send(buildJsonObject { put("t", "ack"); put("id", id) })
        return if (notice) thread(device) else null
    }

    private fun acknowledged(channel: NearbyChannel, id: String) {
        val log = store.logs[channel.peer] ?: return
        val at = log.messages.indexOfFirst { it.out && it.state == ChatState.WAITING && it.id == id }
        if (at < 0) return
        log.set(at, log.messages[at].copy(state = ChatState.DELIVERED))
        log.save()
        flush(channel.peer, channel)
        publish()
    }

    /** Sends the oldest message that waits; its acknowledgement brings the next one. */
    private fun flush(id: String, channel: NearbyChannel) {
        if (id in store.blocked) return
        val m = store.logs[id]?.messages?.firstOrNull { it.out && it.state == ChatState.WAITING } ?: return
        channel.send(buildJsonObject { put("t", "msg"); put("id", m.id); put("text", m.text); put("at", m.at) })
    }

    /** Over the open channel, or else asks for one, once. */
    private fun deliver(id: String) {
        if (id in store.blocked || store.logs[id]?.messages?.none { it.out && it.state == ChatState.WAITING } != false) return
        val channel = channels.find { it.peer == id && it.open.value }
        if (channel != null) return flush(id, channel)
        val device = devices[id] ?: return
        if (!pending.add(id)) return
        val problem = services.open(device, CHAT_SERVICE) { opened, _ ->
            if (opened == null) synchronized(this) { pending.remove(id) }
        }
        if (problem != null) pending.remove(id)
    }

    /** The device list may have changed: what waits for a device that appeared is sent. */
    @Synchronized
    fun devicesChanged(list: List<NearbyDevice>) {
        val before = devices.keys
        devices = list.associateBy { it.id }
        store.logs.keys.filter { it in devices && it !in before }.forEach(::deliver)
    }

    /* ---- the owner ---- */

    /** Returns what is wrong, or null. */
    @Synchronized
    fun send(id: String, text: String): String? {
        val clean = chatClean(text) ?: return "A message is 1 to $CHAT_TEXT_MAX characters."
        if (!chatIdOk(id)) return "That device is not known."
        if (id in store.blocked) return "You blocked this device."
        val current = name(id)
        if (current.isEmpty() && id !in store.logs) return "That device is not known."
        val log = store.log(id)
        if (rename(id, current)) store.save()
        val bytes = ByteArray(16).also(SecureRandom()::nextBytes)
        val message = bytes.joinToString("") { "%02x".format(it.toInt() and 0xFF) }
        if (!log.add(ChatMessage(message, true, clean, System.currentTimeMillis(), ChatState.WAITING))) {
            return "This message could not be saved."
        }
        deliver(id)
        publish()
        return null
    }

    /** The screen shows the thread of [id]: it is read, and brings no notification. */
    @Synchronized
    fun show(id: String) {
        open = id
        read(id)
    }

    @Synchronized
    fun leave(id: String) {
        if (open == id) open = ""
    }

    @Synchronized
    fun read(id: String) {
        unnotify(id)
        val log = store.logs[id] ?: return
        var any = false
        log.messages.forEachIndexed { i, m ->
            if (m.state == ChatState.NEW) {
                log.set(i, m.copy(state = ChatState.READ))
                any = true
            }
        }
        if (!any) return
        log.save()
        publish()
    }

    @Synchronized
    fun clear(id: String): String? {
        unnotify(id)
        if (store.logs[id]?.delete() == false) return "The history could not be removed."
        publish()
        return null
    }

    /** Wins over every relation. [claimed] names a device that no list knows. */
    @Synchronized
    fun block(id: String, claimed: String = ""): String? {
        if (!chatIdOk(id) || id in store.blocked) return null
        if (store.blocked.size >= CHAT_PEERS_MAX) return "Too many devices are blocked."
        val accepted = store.accepted.toList()
        store.blocked.add(id)
        store.accepted.remove(id)
        store.log(id) // so that it can be unblocked from the list
        rename(id, name(id).ifEmpty { claimed })
        if (!store.save()) {
            store.blocked.remove(id)
            store.accepted.clear()
            store.accepted.addAll(accepted)
            return "This setting could not be saved."
        }
        channels.filter { it.peer == id }.forEach { it.close("ended") }
        unnotify(id)
        publish()
        return null
    }

    @Synchronized
    fun unblock(id: String): String? {
        val at = store.blocked.indexOf(id)
        if (at < 0) return null
        store.blocked.removeAt(at)
        if (!store.save()) {
            store.blocked.add(at, id)
            return "This setting could not be saved."
        }
        publish()
        return null
    }

    /** For a notification. */
    @Synchronized
    fun threadOf(id: String): ChatThread = thread(id)
}
