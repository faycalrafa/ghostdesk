package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.transfers.TransferEntry
import com.ghostdesk.android.transfers.entryOf
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.longOrNull

/** Tells the list of transfers; wired by ChatHub. */
internal var chatTransfer: (TransferEntry) -> Unit = {}

/** One large file that another device fetches from here: `running`, `waiting`, `paused` by [by], or `done`. */
data class ChatSendState(
    val message: String, val contact: String, val device: String, val name: String, val done: Long, val total: Long,
    val speed: Long, val state: String, val by: String
)

/** Serves large chat files to readers (extracted from ChatFetch.kt) with holder-side pause (R27). */
internal class ChatFetchServe(private val chat: ChatService) {
    /** One file that another device fetches from here. */
    private class Send(val message: String, val contact: String, val device: String, val name: String, val size: Long, var channel: NearbyChannel) {
        var done = 0L
        var running = true
        var by = ""
        var told = 0L
        var toldMs = 0L
        var speed = 0.0
    }

    private val sends = LinkedHashMap<String, Send>()
    private val now = MutableStateFlow(emptyList<ChatSendState>())
    val states: StateFlow<List<ChatSendState>> = now.asStateFlow()

    private fun state(s: Send, done: Boolean = false) = ChatSendState(
        s.message, s.contact, s.device, s.name, s.done, s.size, if (s.running) s.speed.toLong() else 0,
        if (done) "done" else if (s.running) "running" else if (s.by.isNotEmpty()) "paused" else "waiting", s.by
    )

    private fun publish(s: Send, done: Boolean = false) {
        chatTransfer(entryOf(state(s, done)))
        now.value = sends.values.map { state(it) }
    }

    /** A receipt arrived. With the service's lock. */
    fun got(job: ChatBlobs.Job) {
        val s = sends[job.message]?.takeIf { it.channel === job.channel } ?: return
        s.done = job.acked.get()
        val at = chat.clock()
        if (at - s.toldMs < 500) return
        val step = (s.done - s.told) * 1000.0 / (at - s.toldMs)
        s.speed = if (s.speed > 0) 0.5 * s.speed + 0.5 * step else step
        s.told = s.done
        s.toldMs = at
        publish(s)
    }

    /** Its channel ended. */
    fun closed(channel: NearbyChannel, reason: String) {
        val s = sends.values.find { it.running && it.channel === channel } ?: return
        s.running = false
        if (s.by.isEmpty() && reason == "paused") s.by = "them"
        val done = s.done >= s.size
        if (done) sends.remove(s.message)
        publish(s, done)
    }

    /** Kept in offers.json. False when the file is not offered any more. */
    fun pause(message: String, on: Boolean): Boolean = synchronized(chat) {
        if (!chat.files.pauseOffer(message, on)) return@synchronized false
        sends[message]?.let { it.by = if (on) "me" else ""; publish(it) }
        if (on) chat.blobs.pause(message)
        true
    }

    private fun held(device: String, card: PersonCard?, id: String): Pair<String, ChatMessage>? {
        if (card == null || !chatIdOk(id) || chat.book.find(card.id) == null) return null
        val contact = chat.resolve(card.id) ?: return null
        val k = chat.book.find(contact)
        if (k == null || k.blocked || contact != card.id && k.card?.names(device) != true) return null
        val m = chat.log(contact).messages.find { it.id == id } ?: return null
        val file = m.file
        return (contact to m).takeIf {
            m.out && !m.gone && file != null && file.size > CHAT_SMALL && file.holder == chat.people.ownId()
        }
    }

    private fun offered(m: ChatMessage): ChatSource? {
        val offer = chat.files.offer(m.id) ?: return null
        val source = chat.files.sources.source(offer.uri) ?: return null
        return source.takeIf { it.size == m.file?.size && offer.size == it.size && offer.mtime == it.modified }
    }

    private fun wanted(args: JsonObject) = (args["fetch"] as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()

    fun refusal(ask: NearbyServiceAsk, card: PersonCard?): String? {
        if (ask.overBluetooth) return "slow"
        if (chat.blobs.jobs.any { it.fetch && !it.sent && it.channel.peer == ask.id }) return "busy"
        val id = wanted(ask.args)
        val m = held(ask.id, card, id)?.second ?: return "missing"
        return if (offered(m) == null) "missing" else if (chat.files.offer(id)?.paused == true) "paused" else null
    }

    fun serve(channel: NearbyChannel, ask: NearbyServiceAsk, card: PersonCard?) {
        val why = refusal(ask, card)
        val found = if (why == null) held(ask.id, card, wanted(ask.args)) else null
        val source = found?.let { offered(it.second) }
        val hasFrom = "from" in ask.args
        val from = if (!hasFrom) 0L else (ask.args["from"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull
        if (found == null || source == null) return channel.close(why ?: "missing")
        if (from == null || from < 0L || from >= source.size) return channel.close("missing")
        val stream = runCatching { source.open() }.getOrNull() ?: return channel.close("missing")
        val m = found.second
        val s = Send(m.id, found.first, ask.id, m.file!!.name, source.size, channel).apply { done = from; told = from; toldMs = chat.clock() }
        sends[m.id] = s
        publish(s)
        chat.blobs.send(channel, found.first, m.id, stream, source.size, true, from, hasFrom)
    }
}
