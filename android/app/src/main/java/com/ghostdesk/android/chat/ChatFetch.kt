package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.nearbyFileName
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.longOrNull

/* Large files, as gd_chat_fetch.c: a channel of its own for each, from the reader to the device that holds the file. The
 * holder serves it from a thread (ChatBlobs) with R20 pacing and receipts; the reader saves it to Downloads and resumes. */

private const val RUNNING_MAX = 4
private const val FETCHES_MAX = 32
private const val SPARE_SPACE = 64L shl 20
private const val WANT_GAP_MS = 30_000L
private const val PUB_GAP_MS = 250L
private const val SPEED_GAP_MS = 500L

/** Wired by ChatHub to NearbyHub.net.want. */
internal var chatFetchKnock: (String) -> Unit = {}

/** One large file that is wanted: `waiting`, `running` or `failed` with [why]. */
data class ChatFetchState(
    val message: String, val done: Long, val total: Long, val state: String, val why: String, val speed: Long = 0L
)

private fun be64(v: Long) = ByteArray(8) { i -> (v ushr (56 - i * 8)).toByte() }
private fun readBe64(d: ByteArray) = d.fold(0L) { acc, b -> (acc shl 8) or (b.toLong() and 0xFFL) }

/** Guarded by the service, except [bytes] which takes [Fetch.io] without the service's lock. Order: chat -> io. */
internal class ChatFetches(private val chat: ChatService) {
    class Fetch(val message: String, val contact: String, val holder: String, val name: String, val size: Long) {
        val io = Any()
        @Volatile var done = 0L
        @Volatile var channel: NearbyChannel? = null
        @Volatile var paced = false
        @Volatile var gone = false
        var running = false
        var tryMs = Long.MIN_VALUE
        var tries = 0
        var wantMs = Long.MIN_VALUE
        var toldMs = Long.MIN_VALUE
        var told = 0L
        var pubMs = Long.MIN_VALUE
        var speed = 0.0
        var failed = ""
        var saver: NearbyStore.Saver? = null
    }

    private val list = mutableListOf<Fetch>()
    private val now = MutableStateFlow(emptyList<ChatFetchState>())
    val states: StateFlow<List<ChatFetchState>> = now.asStateFlow()
    private val armed = AtomicBoolean()
    private val timer by lazy {
        ScheduledThreadPoolExecutor(1) { Thread(it, "chat-fetch").apply { isDaemon = true } }.apply {
            setKeepAliveTime(10, TimeUnit.SECONDS); allowCoreThreadTimeOut(true)
        }
    }

    private fun wake() {
        if (armed.compareAndSet(false, true)) timer.schedule(::onTick, 1, TimeUnit.SECONDS)
    }

    private fun onTick() {
        armed.set(false)
        val (more, holders) = synchronized(chat) { tickLocked() }
        holders.forEach { chatFetchKnock(it) }
        if (more) wake()
    }

    private fun publish() {
        now.value = list.map {
            val state = if (it.failed.isNotEmpty()) "failed" else if (it.running) "running" else "waiting"
            ChatFetchState(it.message, it.done, it.size, state, it.failed, if (state == "running") it.speed.toLong() else 0L)
        }
    }

    /* ---- serving ---- */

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
        val hasFrom = "from" in ask.args
        val from = if (!hasFrom) 0L else (ask.args["from"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull
        if (found == null || source == null) return channel.close(why ?: "missing")
        if (from == null || from < 0L || from >= source.size) return channel.close("missing")
        val stream = runCatching { source.open() }.getOrNull() ?: return channel.close("missing")
        chat.blobs.send(channel, found.first, found.second.id, stream, source.size, true, from, hasFrom)
    }

    /* ---- fetching ---- */

    private fun discard(f: Fetch) = synchronized(f.io) {
        f.saver?.let { runCatching { it.discard() } }
        f.saver = null; f.done = 0L; f.told = 0L; f.toldMs = Long.MIN_VALUE; f.pubMs = Long.MIN_VALUE; f.speed = 0.0
    }

    private fun remove(f: Fetch) {
        f.gone = true; discard(f); list.remove(f); f.channel?.close("ended"); f.channel = null
    }

    private fun giveUp(f: Fetch, why: String) {
        discard(f); f.failed = why; f.running = false; f.channel?.close("ended"); f.channel = null; publish()
    }

    private fun reachable(holder: String) =
        chat.devices[holder]?.takeIf { d -> d.routes.isEmpty() || d.routes.any { !it.bluetooth } }

    /** Starts what waits: at most four, and one from each holder. */
    fun pump() {
        val now = chat.clock()
        for (f in list.toList()) {
            if (f.failed.isNotEmpty() || f.running || now < f.tryMs) continue
            val device = reachable(f.holder) ?: continue
            if (list.count { it.running } >= RUNNING_MAX || list.any { it.running && it.holder == f.holder }) continue
            val base = chat.chatArgs(f.message)
            if (base.isEmpty()) continue
            val args = JsonObject(base + ("from" to JsonPrimitive(f.done)))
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
        if (f != null && f in list && f.running) f.channel = channel else channel.close("ended")
    }

    private fun fits(size: Long) = runCatching { chat.files.store.freeBytes() > size + SPARE_SPACE }.getOrDefault(false)

    private fun createSaver(f: Fetch): Boolean {
        if (!fits(f.size)) { giveUp(f, "space"); return false }
        synchronized(f.io) { f.saver = runCatching { chat.files.store.create(nearbyFileName(f.name)) }.getOrNull() }
        if (f.saver == null) { giveUp(f, "storage"); return false }
        return true
    }

    /** Binary packets for fetches (0x70, 0x71) without the service's lock. */
    fun bytes(channel: NearbyChannel, kind: Int, data: ByteArray): Boolean {
        if (kind == CHAT_GOT) {
            if (data.size == 8) readBe64(data).takeIf { it >= 0L }?.let { chat.blobs.got(channel, it) }
            return true
        }
        if (kind != CHAT_BLOB) return false
        val f = channel.tag as? Fetch ?: return false
        if (f.channel !== channel) return true
        var bad: String? = null
        var committed: String? = null
        synchronized(f.io) {
            val saver = f.saver
            if (f.gone || f.channel !== channel || saver == null) return true
            if (data.size > f.size - f.done) {
                bad = "missing"
            } else try {
                saver.write(data, data.size)
                f.done += data.size
                if (f.paced) channel.send(CHAT_GOT, be64(f.done), owned = true)
                if (f.done >= f.size) { saver.commit(); f.saver = null; committed = saver.location }
            } catch (e: Exception) {
                bad = if ((e as? NearbyException)?.reason == "space") "space" else "storage"
            }
        }
        when {
            bad != null -> synchronized(chat) { if (f in list && f.channel === channel) giveUp(f, bad!!) }
            committed != null -> synchronized(chat) {
                if (f in list && !f.gone) { chat.files.putSaved(f.message, committed!!); remove(f); pump(); chat.publish() }
            }
            data.isNotEmpty() -> synchronized(chat) {
                if (f in list && f.channel === channel) {
                    f.tries = 0; f.tryMs = Long.MIN_VALUE
                    val now = chat.clock()
                    if (f.toldMs == Long.MIN_VALUE) { f.toldMs = now; f.told = f.done }
                    else if (now - f.toldMs >= SPEED_GAP_MS) {
                        val inst = (f.done - f.told) * 1000.0 / (now - f.toldMs)
                        f.speed = if (f.speed > 0.0) 0.5 * f.speed + 0.5 * inst else inst
                        f.told = f.done; f.toldMs = now
                    }
                    if (f.pubMs == Long.MIN_VALUE || now - f.pubMs >= PUB_GAP_MS) { f.pubMs = now; publish() }
                }
            }
        }
        return true
    }

    fun packet(channel: NearbyChannel, kind: Int, data: ByteArray, root: JsonObject?) {
        val f = channel.tag as? Fetch ?: return
        if (f.channel !== channel) return
        if (kind == CHAT_BLOB) { bytes(channel, kind, data); return }
        if (kind != NearbyPacket.JSON || (root?.get("t") as? JsonPrimitive)?.content != "blob") return
        if ((root["size"] as? JsonPrimitive)?.longOrNull != f.size) return giveUp(f, "missing")
        if ("from" in root) {
            val from = (root["from"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull
            if (from != f.done) return giveUp(f, "missing")
            f.paced = true; f.told = f.done; f.toldMs = Long.MIN_VALUE; f.speed = 0.0
            if (f.saver == null && (f.done != 0L || !createSaver(f))) {
                if (f.failed.isEmpty()) giveUp(f, "missing")
            }
        } else {
            f.paced = false; discard(f); createSaver(f)
        }
    }

    /** The channel of [f] ended, or none came to be. */
    fun closed(f: Fetch, reason: String) {
        if (f !in list || !f.running) return
        f.running = false; f.channel = null; f.speed = 0.0; f.told = f.done
        f.toldMs = Long.MIN_VALUE; f.pubMs = Long.MIN_VALUE
        if (reason == "missing" || reason == "hidden") {
            discard(f); f.failed = "missing"
        } else {
            f.tries++
            f.tryMs = chat.clock() + minOf(60L, 1L shl minOf(f.tries, 6)) * 1000L
            wake()
        }
        pump()
    }

    fun devicesChanged() = pump()

    fun tickLocked(): Pair<Boolean, List<String>> {
        pump()
        val now = chat.clock()
        val holders = LinkedHashSet<String>()
        for (f in list) {
            if (f.failed.isNotEmpty() || f.running || reachable(f.holder) != null) continue
            if (now >= f.wantMs) { f.wantMs = now + WANT_GAP_MS; holders.add(f.holder) }
        }
        return list.any { it.failed.isEmpty() } to holders.toList()
    }

    fun ask(contact: String, message: String): String? {
        val old = list.find { it.message == message }
        if (old != null && old.failed.isEmpty()) return null
        val file = chat.log(contact).messages.find { it.id == message }?.file
        if (file == null || file.holder.isEmpty() || file.holder == chat.people.ownId()) return "This file cannot be fetched."
        old?.let(::remove)
        if (list.size >= FETCHES_MAX) return "Too many files wait."
        list.add(Fetch(message, contact, file.holder, file.name, file.size))
        pump(); wake()
        return null
    }

    fun stop(message: String) { list.find { it.message == message }?.let(::remove); pump() }

    /** A contact was blocked: nothing comes from it any more. */
    fun recheck() { list.filter { chat.book.find(it.contact)?.blocked == true }.forEach(::remove); publish() }
}

/** One second tick for retries and internet knocks; returns holders to knock. */
internal fun ChatService.fetchTick(): List<String> = synchronized(this) { fetching.tickLocked().second }
