package com.ghostdesk.android.cast

import java.io.Closeable
import java.util.concurrent.TimeUnit
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

/*
 * Playlists for a receiver: every address becomes a number in a table kept here, so a receiver can
 * ask for numbers only (as gd_cast_hls.c). Safe from any thread.
 */

private const val ENTRIES = 4096
private const val OUTPUT_MAX = 16 shl 20
private const val SPOOLED_MAX = 8 // parts of a server without ranges kept at once

private val DRM_MARKS = listOf("METHOD=SAMPLE-AES", "edef8ba9-79d6-4ace-a3c8-27dcd51d21ed", "com.widevine",
                               "com.apple.streamingkeydelivery", "com.microsoft.playready", "skd://")
private val URI = Regex("URI=\"([^\"]*)")

class CastHls(private val open: (url: String, allowPrivate: Boolean) -> CastSource) : Closeable {
    private class Entry(val n: Long, val url: String, val allowPrivate: Boolean) {
        var used = 0L
        var pins = 0
        var opening = false
        var source: CastSource? = null
        var broken = false // closed once nobody reads it
    }

    private val lock = ReentrantLock()
    private val opened = lock.newCondition()
    private val entries = HashMap<Long, Entry>()
    private val numbers = HashMap<Pair<String, Boolean>, Long>()
    private var last = 0L
    private var clock = 0L
    private var failures = 0
    private var closed = false

    /** Three failures in a row. */
    @Volatile var dead = false
        private set

    /** The number of an address, a new one when it has none; 0 for one that is never fetched. */
    private fun number(base: String, ref: String, allowPrivate: Boolean): Long {
        if (ref.isEmpty()) return 0
        val url = castResolve(base, ref) ?: return 0
        var gone: CastSource? = null
        val n = lock.withLock {
            val key = url to allowPrivate
            numbers[key]?.let {
                entries.getValue(it).used = ++clock
                return it
            }
            if (entries.size >= ENTRIES) {
                val old = entries.values.filter { !it.opening && it.pins == 0 }.minByOrNull { it.used } ?: return 0
                entries.remove(old.n)
                numbers.remove(old.url to old.allowPrivate)
                gone = old.source
            }
            val entry = Entry(++last, url, allowPrivate).also { it.used = ++clock }
            entries[entry.n] = entry
            numbers[key] = entry.n
            entry.n
        }
        gone?.close()
        return n
    }

    /** [base] and [allowPrivate] as `text()` gave them; [prefix] goes before each number. Null past the size limit. */
    fun rewrite(text: String, base: String, allowPrivate: Boolean, prefix: String): String? {
        val out = StringBuilder()
        for (raw in text.lineSequence()) {
            val line = raw.trim { it == ' ' || it == '\t' || it == '\r' }
            // These name addresses in other ways and nothing needs them to play.
            if (line.startsWith("#EXT-X-DATERANGE:") || line.startsWith("#EXT-X-CONTENT-STEERING:")) continue
            if (line.isEmpty()) continue
            if (line[0] == '#') {
                out.append(URI.replace(line) { "URI=\"" + prefix + number(base, it.groupValues[1], allowPrivate) })
            } else {
                out.append(prefix).append(number(base, line, allowPrivate))
            }
            out.append('\n')
            if (out.length >= OUTPUT_MAX) return null
        }
        return out.toString()
    }

    fun known(n: Long): Boolean = lock.withLock { n in entries }

    private fun count(ok: Boolean) {
        if (ok) failures = 0 else if (++failures >= 3) dead = true
    }

    /** The part behind a number, opened once; say [done] after reading it. Null when it cannot be had. */
    fun part(n: Long): CastSource? {
        val gone: CastSource?
        val got: CastSource?
        lock.lock()
        try {
            val entry = entries[n] ?: return null
            entry.pins++ // an entry being opened or read is never given to another address
            while (entry.opening && !closed) opened.await(1, TimeUnit.SECONDS)
            entry.used = ++clock
            if (entry.source == null && !dead && !closed) {
                entry.opening = true
                lock.unlock()
                var source: CastSource? = null
                try {
                    source = runCatching { open(entry.url, entry.allowPrivate) }.getOrNull()
                } finally {
                    lock.lock()
                    entry.opening = false
                    opened.signalAll()
                }
                if (closed) {
                    source?.close()
                } else {
                    entry.source = source
                    count(source != null)
                }
            }
            got = entry.source
            if (got == null) entry.pins--
            gone = spare(entry)
        } finally {
            lock.unlock()
        }
        gone?.close()
        return got
    }

    /** The oldest download file to let go of when there are too many. */
    private fun spare(keep: Entry): CastSource? {
        val spooled = entries.values.filter { it.source?.let { s -> s.direct } == true }
        if (spooled.size <= SPOOLED_MAX) return null
        val old = spooled.filter { it !== keep && it.pins == 0 }.minByOrNull { it.used } ?: return null
        return old.source.also { old.source = null }
    }

    /** How reading a part went. A failed download without ranges is begun again next time. */
    fun done(n: Long, ok: Boolean) {
        val gone = lock.withLock {
            count(ok)
            val entry = entries[n] ?: return
            entry.pins--
            if (!ok && entry.source?.direct == true) entry.broken = true
            if (entry.broken && entry.pins <= 0) {
                entry.broken = false
                entry.source.also { entry.source = null }
            } else null
        }
        gone?.close()
    }

    override fun close() {
        val all = lock.withLock {
            closed = true
            opened.signalAll()
            entries.values.mapNotNull { it.source }.also {
                entries.clear()
                numbers.clear()
            }
        }
        all.forEach { it.close() }
    }

    companion object {
        /** Protected by SAMPLE-AES, Widevine and their like: cannot be cast. */
        fun drm(text: String): Boolean = text.lineSequence().any { line ->
            (line.startsWith("#EXT-X-KEY:") || line.startsWith("#EXT-X-SESSION-KEY:")) &&
                DRM_MARKS.any { line.contains(it, ignoreCase = true) }
        }
    }
}
