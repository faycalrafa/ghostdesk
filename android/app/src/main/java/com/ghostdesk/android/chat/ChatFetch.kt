package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.nearbyFileName
import com.ghostdesk.android.transfers.entryOf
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
private const val SAVE_GAP_MS = 5_000L

/** Wired by ChatHub to NearbyHub.net.want. */
internal var chatFetchKnock: (String) -> Unit = {}

/** One large file that is wanted: `waiting`, `running`, `paused` or `failed` with [why]. */
data class ChatFetchState(
    val message: String, val done: Long, val total: Long, val state: String, val why: String,
    val speed: Long = 0L, val by: String = "", val again: Boolean = false,
    val name: String = "", val holder: String = "", val contact: String = "", val where: String = ""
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
        var by = ""
        var again = false
        var location = ""
        /** The wall clock at the last progress. */
        var savedAt = System.currentTimeMillis()
        var saver: NearbyStore.Saver? = null
    }

    private val serve = ChatFetchServe(chat)
    private val store: ChatFetchStore? = runCatching {
        val dir = java.io.File(chat.folder, "fetches.json")
        ChatFetchStore(dir)
    }.getOrNull()

    private var savedMs = Long.MIN_VALUE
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

    private fun stateOf(it: Fetch): ChatFetchState {
        val state = when {
            it.failed.isNotEmpty() -> "failed"
            it.by.isNotEmpty() -> "paused"
            it.running -> "running"
            else -> "waiting"
        }
        return ChatFetchState(
            it.message, it.done, it.size, state, it.failed, if (state == "running") it.speed.toLong() else 0L, it.by, it.again, it.name, it.holder, it.contact
        )
    }

    private fun publish() {
        now.value = list.map(::stateOf).onEach { chatTransfer(entryOf(it)) }
    }

    /** It left the list. */
    private fun ended(f: Fetch, state: String, where: String = "") =
        chatTransfer(entryOf(stateOf(f).copy(state = state, speed = 0, by = "", done = if (where.isEmpty()) f.done else f.size, where = where)))

    /** What is wanted, now or at most every 5 s while bytes come. */
    private fun persist(force: Boolean = false) {
        val at = chat.clock()
        if (!force && savedMs != Long.MIN_VALUE && at - savedMs < SAVE_GAP_MS) return
        savedMs = at
        store?.save(list.filter { it.failed.isEmpty() }.map { SavedFetch(it.message, it.contact, it.holder, it.name, it.size, it.done, it.location, it.by, it.savedAt) })
    }

    /** After a start: each goes on, or stays paused by its owner. Parts of more than a week are gone. */
    fun loadSaved() {
        val saved = store?.load { chat.files.store.drop(it) } ?: return
        for (s in saved) {
            if (list.any { it.message == s.message }) continue
            val f = Fetch(s.message, s.contact, s.holder, s.name, s.size).apply { by = s.by; savedAt = s.at }
            if (s.done > 0L) {
                // A fetch from the end is no fetch: the last byte is asked for again.
                val at = minOf(s.done, s.size - 1)
                f.saver = runCatching { chat.files.store.reopen(s.location, at, nearbyFileName(s.name)) }.getOrNull()
                if (f.saver != null) { f.done = at; f.location = s.location } else f.again = true
            } else if (s.location.isNotEmpty()) chat.files.store.drop(s.location)
            list.add(f)
        }
        publish(); pump(); wake()
    }

    /* ---- serving ---- */

    fun refusal(ask: NearbyServiceAsk, card: PersonCard?): String? = serve.refusal(ask, card)
    fun serve(channel: NearbyChannel, ask: NearbyServiceAsk, card: PersonCard?) = serve.serve(channel, ask, card)
    fun pauseSend(message: String, on: Boolean) = serve.pause(message, on)
    fun sent(job: ChatBlobs.Job) = serve.got(job)
    fun sendClosed(channel: NearbyChannel, reason: String) = serve.closed(channel, reason)
    val sends: StateFlow<List<ChatSendState>> get() = serve.states

    /* ---- fetching ---- */

    private fun discard(f: Fetch) = synchronized(f.io) {
        f.saver?.let { runCatching { it.discard() } }
        f.saver = null; f.location = ""; f.done = 0L; f.told = 0L; f.toldMs = Long.MIN_VALUE; f.pubMs = Long.MIN_VALUE; f.speed = 0.0
    }

    private fun remove(f: Fetch) {
        f.gone = true; discard(f); list.remove(f); f.channel?.close("ended"); f.channel = null
    }

    private fun giveUp(f: Fetch, why: String) {
        discard(f); f.failed = why; f.by = ""; f.running = false; f.channel?.close("ended"); f.channel = null
        publish(); persist(true)
    }

    private fun reachable(holder: String) =
        chat.devices[holder]?.takeIf { d -> d.routes.isEmpty() || d.routes.any { !it.bluetooth } }

    /** Starts what waits: at most four, and one from each holder. */
    fun pump() {
        val now = chat.clock()
        for (f in list.toList()) {
            if (f.failed.isNotEmpty() || f.running || f.by == "me" || now < f.tryMs) continue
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
        f.location = f.saver!!.location
        persist(true)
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
                if (f in list && !f.gone) {
                    chat.files.putSaved(f.message, committed!!); ended(f, "done", committed!!); remove(f); persist(true); pump(); chat.publish()
                }
            }
            data.isNotEmpty() -> synchronized(chat) {
                if (f in list && f.channel === channel) {
                    f.tries = 0; f.tryMs = Long.MIN_VALUE; f.savedAt = System.currentTimeMillis()
                    val now = chat.clock()
                    if (f.toldMs == Long.MIN_VALUE) { f.toldMs = now; f.told = f.done }
                    else if (now - f.toldMs >= SPEED_GAP_MS) {
                        val inst = (f.done - f.told) * 1000.0 / (now - f.toldMs)
                        f.speed = if (f.speed > 0.0) 0.5 * f.speed + 0.5 * inst else inst
                        f.told = f.done; f.toldMs = now
                    }
                    if (f.pubMs == Long.MIN_VALUE || now - f.pubMs >= PUB_GAP_MS) { f.pubMs = now; publish(); persist() }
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
        f.by = "" // whoever paused it lets it go on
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
            discard(f); f.failed = "missing"; f.by = ""
        } else if (reason == "paused") {
            if (f.by.isEmpty()) f.by = "them"
            f.tryMs = chat.clock() + 60_000L; wake()
        } else {
            f.tries++
            f.tryMs = chat.clock() + minOf(60L, 1L shl minOf(f.tries, 6)) * 1000L
            wake()
        }
        persist(true)
        pump()
    }

    fun devicesChanged() = pump()

    fun tickLocked(): Pair<Boolean, List<String>> {
        pump()
        val now = chat.clock()
        val holders = LinkedHashSet<String>()
        val old = System.currentTimeMillis() - FETCH_KEEP_MS
        list.filter { it.failed.isEmpty() && it.savedAt < old }.forEach { giveUp(it, "missing") }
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
        pump(); wake(); persist(true)
        return null
    }

    /** The part stays open while it is paused; only the channel ends. */
    fun pause(message: String) {
        val f = list.find { it.message == message && it.failed.isEmpty() } ?: return
        f.by = "me"; f.running = false; f.speed = 0.0
        val channel = f.channel
        synchronized(f.io) { f.channel = null } // no packet after this is written
        channel?.close("paused")
        persist(true); publish(); pump()
    }

    fun resume(message: String) {
        val f = list.find { it.message == message && it.failed.isEmpty() } ?: return
        f.by = ""; f.tryMs = Long.MIN_VALUE; f.tries = 0
        pump(); persist(true); wake()
    }

    fun stop(message: String) {
        list.find { it.message == message }?.let { ended(it, "cancelled"); remove(it) }
        persist(true); pump()
    }

    /** A contact was blocked: nothing comes from it any more. */
    fun recheck() { list.filter { chat.book.find(it.contact)?.blocked == true }.forEach(::remove); publish() }
}

/** One second tick for retries and internet knocks; returns holders to knock. */
internal fun ChatService.fetchTick(): List<String> = synchronized(this) { fetching.tickLocked().second }
fun ChatService.pauseFetch(message: String) = synchronized(this) { fetching.pause(message) }
fun ChatService.resumeFetch(message: String) = synchronized(this) { fetching.resume(message) }
/** The holder's side. False when the file is not offered any more. */
fun ChatService.pauseSend(message: String, on: Boolean): Boolean = fetching.pauseSend(message, on)
/** After a start, once the services are there. */
internal fun ChatService.loadFetches() = synchronized(this) { fetching.loadSaved() }
val ChatService.sends: StateFlow<List<ChatSendState>> get() = fetching.sends
