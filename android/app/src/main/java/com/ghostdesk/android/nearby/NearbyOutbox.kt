package com.ghostdesk.android.nearby

import java.io.File
import java.security.SecureRandom
import kotlinx.serialization.Serializable

private const val OUTBOX_MAX = 32
private const val PAUSED_MS = 60_000L

@Serializable
internal data class OutboxFile(val name: String, val size: Long, val mtime: Long, val uri: String)

/** What this phone sends and has not finished. [over]: for good, with [why]; it stays for a week, to be tried again. */
@Serializable
internal data class OutboxEntry(
    val tid: String, val peer: String, val peerName: String = "", val files: List<OutboxFile> = emptyList(),
    val done: Long = 0, /** "me" or "them": who paused. */ val by: String = "", val why: String = "",
    /** The other device cannot go on: no `tid` was sent. */
    val plain: Boolean = false, val over: Boolean = false,
    /** The links can be opened after a restart too. */
    val kept: Boolean = true, val atMs: Long = 0
) {
    val total: Long get() = files.sumOf { it.size }
}

/** The sender's side of R27, as tr_nearby_outbox.c. [clock] is the wall clock, [steady] never jumps. Safe from any thread. */
internal class NearbyOutbox(
    private val file: File?, private val clock: () -> Long = System::currentTimeMillis, private val steady: () -> Long = ::nearbyClock
) {
    private class Try(var tries: Int = 0, var atMs: Long = Long.MIN_VALUE, var running: Boolean = false)

    private val list = LinkedHashMap<String, OutboxEntry>()
    private val tries = HashMap<String, Try>()

    init {
        val saved = runCatching { partsJson.decodeFromString<List<OutboxEntry>>(file!!.readText()) }.getOrDefault(emptyList())
        saved.filter { it.files.isNotEmpty() && clock() - it.atMs <= PARTS_KEEP_MS }.take(OUTBOX_MAX).forEach {
            // What the process held alone ended with it.
            list[it.tid] = if (it.over || it.kept && !it.plain) it else it.copy(over = true, why = if (it.kept) "connection" else "again")
        }
    }

    private fun save() = file?.let { replaceFile(it, partsJson.encodeToString(list.values.toList())) }
    private fun put(entry: OutboxEntry) {
        list[entry.tid] = entry
        save()
    }

    fun newTid(): String = ByteArray(8).also(SecureRandom()::nextBytes).joinToString("") { "%02x".format(it) }

    /** It is running from now on. False without room. */
    @Synchronized
    fun add(entry: OutboxEntry): Boolean {
        if (list.size >= OUTBOX_MAX) list.remove(list.values.filter { it.over }.minByOrNull { it.atMs }?.tid ?: return false)
        tries[entry.tid] = Try(running = true)
        put(entry.copy(atMs = clock()))
        return true
    }

    @Synchronized
    fun get(tid: String): OutboxEntry? = list[tid]

    /** An attempt ended with [done] bytes there. [why] null: it goes on after 2 to 60 s, or 60 s when [by] is "them". Returns how it is now. */
    @Synchronized
    fun ended(tid: String, done: Long, by: String, why: String?): OutboxEntry? {
        val old = list[tid] ?: return null
        val now = clock()
        val attempt = tries.getOrPut(tid) { Try() }
        attempt.running = false
        val moved = done > old.done
        if (moved) attempt.tries = 0
        val end = why ?: if (!moved && now - old.atMs > PARTS_KEEP_MS) "connection" else null
        if (end == null) {
            attempt.tries = minOf(6, attempt.tries + 1)
            attempt.atMs = steady() + if (attempt.tries >= 6 || by == "them") PAUSED_MS else 1000L shl attempt.tries
        }
        put(old.copy(
            done = done, by = if (old.by == BY_ME) BY_ME else by, over = end != null, why = end.orEmpty(),
            atMs = if (moved || end != null) now else old.atMs
        ))
        return list[tid]
    }

    @Synchronized
    fun plain(tid: String) { list[tid]?.let { put(it.copy(plain = true)) } }

    /** [by] "me" pauses, "" goes on now. False when it is unknown, over or cannot. */
    @Synchronized
    fun pause(tid: String, by: String): Boolean {
        val old = list[tid]?.takeIf { !it.over && !it.plain } ?: return false
        tries.getOrPut(tid) { Try() }.let { it.tries = 0; it.atMs = Long.MIN_VALUE }
        put(old.copy(by = by, atMs = clock()))
        return true
    }

    @Synchronized
    fun running(tid: String): Boolean = tries[tid]?.running == true

    @Synchronized
    fun remove(tid: String) {
        tries.remove(tid)
        if (list.remove(tid) != null) save()
    }

    /** The next one that is due, marked as running. One for each device. */
    @Synchronized
    fun next(ready: (peer: String) -> Boolean): OutboxEntry? {
        val busy = list.values.filter { running(it.tid) }.map { it.peer }.toSet()
        val found = list.values.find {
            !it.over && it.by != BY_ME && !running(it.tid) && it.peer !in busy && steady() >= (tries[it.tid]?.atMs ?: Long.MIN_VALUE) && ready(it.peer)
        } ?: return null
        tries.getOrPut(found.tid) { Try() }.running = true
        return found
    }

    /** Those that may go on. */
    @Synchronized
    fun waiting(): List<OutboxEntry> = list.values.filter { !it.over }
}
