package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.nearbyFileName
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.longOrNull

/* Large files, as gd_chat_fetch.c: a channel of its own for each, from the reader to the device that holds the file. The
 * holder serves it from a thread (ChatBlobs); the reader saves it to Downloads. */

private const val RUNNING_MAX = 4
private const val FETCHES_MAX = 32
private const val SPARE_SPACE = 64L shl 20

/** One large file that is wanted: `waiting`, `running` or `failed` with [why]. */
data class ChatFetchState(val message: String, val done: Long, val total: Long, val state: String, val why: String)

/** Guarded by the service. */
internal class ChatFetches(private val chat: ChatService) {
    class Fetch(val message: String, val contact: String, val holder: String, val name: String, val size: Long) {
        var done = 0L

        /** Asked for, or open. */
        var running = false
        var channel: NearbyChannel? = null

        /** Until the devices change. */
        var parked = false
        var failed = ""
        var saver: NearbyStore.Saver? = null
    }

    private val list = mutableListOf<Fetch>()
    private val now = MutableStateFlow(emptyList<ChatFetchState>())
    val states: StateFlow<List<ChatFetchState>> = now.asStateFlow()

    private fun publish() {
        now.value = list.map {
            val state = if (it.failed.isNotEmpty()) "failed" else if (it.running) "running" else "waiting"
            ChatFetchState(it.message, it.done, it.size, state, it.failed)
        }
    }

    /* ---- serving ---- */

    /** The message this device holds for the asker, whose card was checked. */
    private fun held(device: String, card: PersonCard?, id: String): Pair<String, ChatMessage>? {
        if (card == null || !chatIdOk(id) || chat.book.find(card.id) == null) return null
        val contact = chat.resolve(card.id) ?: return null
        val k = chat.book.find(contact)
        // A key that was given up counts only if its successor names the device too.
        if (k == null || k.blocked || contact != card.id && k.card?.names(device) != true) return null
        val m = chat.log(contact).messages.find { it.id == id } ?: return null
        val file = m.file
        return (contact to m).takeIf {
            m.out && !m.gone && file != null && file.size > CHAT_SMALL && file.holder == chat.people.ownId()
        }
    }

    /** The offered file, if it is still the same. */
    private fun offered(m: ChatMessage): ChatSource? {
        val offer = chat.files.offer(m.id) ?: return null
        val source = chat.files.sources.source(offer.uri) ?: return null
        return source.takeIf { it.size == m.file?.size && offer.size == it.size && offer.mtime == it.modified }
    }

    private fun wanted(args: JsonObject) = (args["fetch"] as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()

    /** Null to let the asker in, else why not. */
    fun refusal(ask: NearbyServiceAsk, card: PersonCard?): String? {
        if (ask.overBluetooth) return "slow"
        if (chat.blobs.jobs.any { it.fetch && !it.sent && it.channel.peer == ask.id }) return "busy"
        val m = held(ask.id, card, wanted(ask.args))?.second ?: return "missing"
        return if (offered(m) == null) "missing" else null
    }

    fun serve(channel: NearbyChannel, ask: NearbyServiceAsk, card: PersonCard?) {
        val why = refusal(ask, card)
        val found = if (why == null) held(ask.id, card, wanted(ask.args)) else null
        val source = found?.let { offered(it.second) }
        val stream = source?.let { runCatching { it.open() }.getOrNull() }
        if (found == null || stream == null) return channel.close(why ?: "missing")
        chat.blobs.send(channel, found.first, found.second.id, stream, source.size, true)
    }

    /* ---- fetching ---- */

    private fun discard(f: Fetch) {
        f.saver?.let { runCatching { it.discard() } }
        f.saver = null
        f.done = 0
    }

    private fun remove(f: Fetch) {
        discard(f)
        list.remove(f)
        f.channel?.close("ended")
    }

    private fun giveUp(f: Fetch, why: String) {
        discard(f)
        f.failed = why
        f.running = false
        f.channel?.close("ended")
        f.channel = null
        publish()
    }

    /** Starts what waits: at most four, and one from each holder. */
    fun pump() {
        for (f in list.toList()) {
            if (f.failed.isNotEmpty() || f.running || f.parked) continue
            val device = chat.devices[f.holder]?.takeIf { d -> d.routes.isEmpty() || d.routes.any { !it.bluetooth } } ?: continue
            if (list.count { it.running } >= RUNNING_MAX || list.any { it.running && it.holder == f.holder }) continue
            val args = chat.chatArgs(f.message)
            if (args.isEmpty()) continue
            f.running = true
            val problem = chat.services.open(device, CHAT_SERVICE, args, f) { opened, why ->
                if (opened == null) synchronized(chat) { closed(f, why) }
            }
            if (problem != null) f.running = false
        }
        publish()
    }

    fun opened(channel: NearbyChannel) {
        val f = channel.tag as? Fetch
        if (f != null && f in list && f.running) f.channel = channel else channel.close("ended") // stopped meanwhile
    }

    private fun fits(size: Long) = runCatching { chat.files.store.freeBytes() > size + SPARE_SPACE }.getOrDefault(false)

    fun packet(channel: NearbyChannel, kind: Int, data: ByteArray, root: JsonObject?) {
        val f = channel.tag as? Fetch ?: return
        if (f.channel !== channel) return
        val saver = f.saver
        if (kind == NearbyPacket.JSON && saver == null && (root?.get("t") as? JsonPrimitive)?.content == "blob") {
            if ((root["size"] as? JsonPrimitive)?.longOrNull != f.size) return giveUp(f, "missing")
            if (!fits(f.size)) return giveUp(f, "space")
            f.saver = runCatching { chat.files.store.create(nearbyFileName(f.name)) }.getOrNull()
                ?: return giveUp(f, "storage")
        } else if (kind == CHAT_BLOB && saver != null) {
            if (data.size > f.size - f.done) return giveUp(f, "missing")
            try {
                saver.write(data, data.size)
                f.done += data.size
                if (f.done < f.size) return publish()
                saver.commit()
            } catch (e: Exception) {
                return giveUp(f, if ((e as? com.ghostdesk.android.nearby.NearbyException)?.reason == "space") "space" else "storage")
            }
            f.saver = null
            chat.files.putSaved(f.message, saver.location)
            remove(f)
            pump()
            chat.publish()
        }
    }

    /** The channel of [f] ended, or none came to be. */
    fun closed(f: Fetch, reason: String) {
        if (f !in list || !f.running) return
        discard(f)
        f.running = false
        f.channel = null
        if (reason == "missing" || reason == "hidden") f.failed = "missing" else f.parked = true
        pump()
    }

    fun devicesChanged() {
        list.forEach { it.parked = false }
        pump()
    }

    fun ask(contact: String, message: String): String? {
        val old = list.find { it.message == message }
        if (old != null && old.failed.isEmpty()) return null
        val file = chat.log(contact).messages.find { it.id == message }?.file
        if (file == null || file.holder.isEmpty() || file.holder == chat.people.ownId()) return "This file cannot be fetched."
        old?.let(::remove)
        if (list.size >= FETCHES_MAX) return "Too many files wait."
        list.add(Fetch(message, contact, file.holder, file.name, file.size))
        pump()
        return null
    }

    fun stop(message: String) {
        list.find { it.message == message }?.let(::remove)
        pump()
    }

    /** A contact was blocked: nothing comes from it any more. */
    fun recheck() {
        list.filter { chat.book.find(it.contact)?.blocked == true }.forEach(::remove)
        publish()
    }
}
