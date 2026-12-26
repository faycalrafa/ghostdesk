package com.ghostdesk.android.cast

import android.content.Context
import android.net.Uri
import java.io.Closeable
import java.io.File
import java.io.FileInputStream
import java.io.IOException
import java.io.InputStream
import java.nio.ByteBuffer
import java.nio.channels.FileChannel
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.thread
import kotlin.concurrent.withLock

/* One thing that is cast, or one part of a playlist: a file of this phone or an http(s) address. */

/** What the owner named. */
sealed interface CastWhat {
    data class Content(val uri: Uri, val name: String) : CastWhat
    data class Address(val url: String) : CastWhat

    /** A file of a shared folder, open already; whoever casts it closes [stream]. */
    class Shared(val stream: InputStream, val size: Long, val name: String) : CastWhat
}

/** Why something cannot be cast: `connection`, `unavailable` or `drm`, and the sentence for it. */
class CastFail(val reason: String, val sentence: String) : Exception(sentence)

private const val PLAYLIST_MAX = 4 shl 20
private const val SPARE_SPACE = 64L shl 20
private const val PLAYLIST_TYPE = "application/vnd.apple.mpegurl"
private const val OTHER_TYPE = "application/octet-stream"
private const val MARK = "#EXTM3U"
private const val NO_SPACE = "Not enough free space on this phone."

private val TYPES = listOf(
    "video/mp4" to ".mp4", "video/mp4" to ".m4v", "video/webm" to ".webm", "video/ogg" to ".ogv",
    "video/x-matroska" to ".mkv", "video/quicktime" to ".mov", "video/mp2t" to ".ts", "audio/mpeg" to ".mp3",
    "audio/mp4" to ".m4a", "audio/aac" to ".aac", "audio/ogg" to ".ogg", "audio/ogg" to ".opus",
    "audio/wav" to ".wav", "audio/flac" to ".flac", "audio/webm" to ".weba", "image/jpeg" to ".jpg",
    "image/jpeg" to ".jpeg", "image/png" to ".png", "image/gif" to ".gif", "image/webp" to ".webp",
    "text/vtt" to ".vtt", PLAYLIST_TYPE to ".m3u8",
)

/** The type from a fixed table: nothing a server says is passed on as it is. */
internal fun castType(contentType: String?, name: String): String {
    val said = contentType?.substringBefore(';')?.trim()
    TYPES.firstOrNull { it.first.equals(said, ignoreCase = true) }?.let { return it.first }
    val path = if ("://" in name) name.substringBefore('?').substringBefore('#') else name
    return TYPES.firstOrNull { path.endsWith(it.second, ignoreCase = true) }?.first ?: OTHER_TYPE
}

private val ids = AtomicLong()

private fun startsAsPlaylist(data: ByteArray, length: Int) =
    length >= MARK.length && String(data, 0, MARK.length, Charsets.ISO_8859_1) == MARK

/** Fills [into] from [input]: the count read, less than [len] only at the end. */
private fun InputStream.fill(into: ByteArray, off: Int, len: Int): Int {
    var done = 0
    while (done < len) {
        val n = read(into, off + done, len - done)
        if (n < 0) break
        done += n
    }
    return done
}

interface CastSource : Closeable {
    val id: Long
    val size: Long // -1 while unknown
    val type: String
    val playlist: Boolean get() = false

    /** Read without blocks of the cache: a file, or a download of a server without ranges. */
    val direct: Boolean get() = true

    /** Null, or why the source ended: `connection`. */
    val reason: String? get() = null

    /** Whether [offset] can be asked for now: without ranges only what has arrived. */
    fun reaches(offset: Long): Boolean = true

    /** The count, 0 past the end, -1 on failure. A source that is not [direct] gives all of [len] or -1. */
    fun read(offset: Long, into: ByteArray, off: Int, len: Int): Int

    /** A playlist, fetched anew: its text, the address it came from and whether it may name home. */
    fun text(): Triple<String, String, Boolean>? = null

    companion object {
        fun open(context: Context, what: CastWhat, cache: CastCache, cancelled: () -> Boolean,
                 progress: (copied: Long, total: Long) -> Unit): CastSource = when (what) {
            is CastWhat.Content -> openContent(context, what, cancelled, progress)
            is CastWhat.Shared -> openShared(context, what, cancelled, progress)
            is CastWhat.Address -> {
                if (!castUrlOk(what.url)) {
                    throw CastFail("unavailable", "Only http and https addresses without a name or password can be cast.")
                }
                openAddress(what.url, castUrlPrivate(what.url), cache, cancelled)
            }
        }

        /** Also a part a playlist named, with what [text] said about home. */
        fun openAddress(url: String, allowPrivate: Boolean, cache: CastCache, cancelled: () -> Boolean,
                        classify: CastClassify = ::castAddressClass): CastSource {
            val unreachable = CastFail("connection", "This address cannot be reached.")
            val answer = castGet(url, allowPrivate, "0-${CAST_BLOCK - 1}", cancelled, classify) ?: throw unreachable
            val total = answer.header("content-range")?.takeIf { answer.status == 206 && it.startsWith("bytes 0-") }
                ?.substringAfter('/')?.trim()?.toLongOrNull()?.takeIf { it > 0 }
            if (answer.status != 200 && total == null) {
                answer.close()
                throw unreachable
            }
            val said = answer.header("content-type")
            if (said?.startsWith("text/html", ignoreCase = true) == true) {
                answer.close()
                throw CastFail("unavailable", "This is a web page, not a video. Cast it from a computer with yt-dlp.")
            }
            val type = castType(said, answer.url)
            if (total == null) {
                val length = answer.header("content-length")?.toLongOrNull() ?: -1
                return SpoolSource(answer, cache, url, allowPrivate, classify, type, length).also {
                    if (!it.started(cancelled)) {
                        it.close()
                        throw unreachable
                    }
                }
            }
            val first = ByteArray(minOf(total, CAST_BLOCK.toLong()).toInt())
            val got = answer.use { runCatching { it.body.fill(first, 0, first.size) }.getOrDefault(-1) }
            if (got != first.size) throw unreachable
            val playlist = startsAsPlaylist(first, got)
            val source = RangeSource(cache, url, allowPrivate, classify, total,
                                     if (playlist) PLAYLIST_TYPE else type, playlist)
            if (!playlist) cache.put(source.id, 0, first, got)
            return source
        }

        private fun openContent(context: Context, what: CastWhat.Content, cancelled: () -> Boolean,
                                progress: (Long, Long) -> Unit): CastSource {
            val unreadable = CastFail("unavailable", "This file cannot be opened.")
            val asset = runCatching { context.contentResolver.openAssetFileDescriptor(what.uri, "r") }.getOrNull()
                ?: throw unreadable
            var keep = false
            try {
                val type = castType(runCatching { context.contentResolver.getType(what.uri) }.getOrNull(), what.name)
                val channel = FileInputStream(asset.fileDescriptor).channel
                val length = asset.length
                val seekable = runCatching { channel.position() }.isSuccess
                val source = if (length >= 0 && seekable) {
                    keep = true
                    FileSource(channel, asset.startOffset, length, type, asset)
                } else {
                    val input = asset.createInputStream()
                    copy(input, length, File(context.cacheDir, "cast"), type, cancelled, progress)
                }
                return noPlaylist(source)
            } catch (e: IOException) {
                throw unreadable
            } finally {
                if (!keep) runCatching { asset.close() }
            }
        }

        /** A seekable file is read where it is; any other stream is copied to the cache first. */
        private fun openShared(context: Context, what: CastWhat.Shared, cancelled: () -> Boolean,
                               progress: (Long, Long) -> Unit): CastSource {
            val type = castType(null, what.name)
            val channel = (what.stream as? FileInputStream)?.channel
            val seekable = channel != null && runCatching { channel.position() }.isSuccess
            return try {
                noPlaylist(
                    if (channel != null && seekable) FileSource(channel, 0, what.size, type, what.stream)
                    else copy(what.stream, what.size, File(context.cacheDir, "cast"), type, cancelled, progress)
                )
            } catch (e: IOException) {
                throw CastFail("unavailable", "This file cannot be opened.")
            }
        }

        private fun noPlaylist(source: CastSource): CastSource {
            val mark = ByteArray(MARK.length)
            if (startsAsPlaylist(mark, source.read(0, mark, 0, mark.size))) {
                source.close()
                throw CastFail("unavailable", "A playlist file cannot be cast. Use its address.")
            }
            return source
        }

        /** A file without random access is first copied to the cache. */
        private fun copy(input: InputStream, total: Long, dir: File, type: String, cancelled: () -> Boolean,
                         progress: (Long, Long) -> Unit): CastSource {
            dir.mkdirs()
            if (total > dir.usableSpace - SPARE_SPACE) throw CastFail("unavailable", NO_SPACE)
            val file = castTempFile(dir)
            var copied = 0L
            var done = false
            try {
                val buffer = ByteArray(256 * 1024)
                while (true) {
                    if (cancelled()) throw CastFail("unavailable", "Stopped.")
                    val n = input.read(buffer)
                    if (n < 0) break
                    if (dir.usableSpace < SPARE_SPACE) throw CastFail("unavailable", NO_SPACE)
                    file.writeAll(buffer, 0, n, copied)
                    copied += n
                    progress(copied, maxOf(total, copied))
                }
                done = true
                return FileSource(file, 0, copied, type, file)
            } finally {
                if (!done) file.close()
            }
        }
    }
}

private class FileSource(private val channel: FileChannel, private val start: Long, override val size: Long,
                         override val type: String, private val owner: Closeable) : CastSource {
    override val id = ids.incrementAndGet()

    override fun read(offset: Long, into: ByteArray, off: Int, len: Int): Int {
        if (offset >= size) return 0
        val count = minOf(len.toLong(), size - offset).toInt()
        return runCatching { channel.read(ByteBuffer.wrap(into, off, count), start + offset) }
            .getOrDefault(-1).let { if (it > 0) it else -1 }
    }

    override fun close() {
        runCatching { owner.close() }
    }
}

/** A playlist is fetched anew each time, on either kind of server. */
private fun playlistText(url: String, allowPrivate: Boolean, cancelled: () -> Boolean,
                         classify: CastClassify): Triple<String, String, Boolean>? {
    val answer = castGet(url, allowPrivate, null, cancelled, classify) ?: return null
    return answer.use {
        if (it.status != 200) return null
        val data = ByteArray(PLAYLIST_MAX + 1)
        val length = runCatching { it.body.fill(data, 0, data.size) }.getOrDefault(-1)
        if (length > PLAYLIST_MAX || !startsAsPlaylist(data, length)) null
        else Triple(String(data, 0, length, Charsets.UTF_8), it.url, it.allowPrivate)
    }
}

/** A server with ranges: every block is one request. */
private class RangeSource(private val cache: CastCache, private val url: String, private val allowPrivate: Boolean,
                          private val classify: CastClassify, override val size: Long, override val type: String,
                          override val playlist: Boolean) : CastSource {
    override val id = ids.incrementAndGet()
    override val direct = false
    @Volatile private var failures = 0
    @Volatile private var closed = false

    override val reason: String? get() = if (failures >= 3) "connection" else null

    @Synchronized
    private fun note(ok: Boolean) {
        if (ok) {
            if (failures < 3) failures = 0
        } else if (!closed) {
            failures++
        }
    }

    override fun read(offset: Long, into: ByteArray, off: Int, len: Int): Int {
        val answer = castGet(url, allowPrivate, "$offset-${offset + len - 1}", { closed }, classify)
        val ok = answer?.use {
            it.status == 206 && it.header("content-range")?.startsWith("bytes $offset-") == true &&
                runCatching { it.body.fill(into, off, len) }.getOrDefault(-1) == len
        } ?: false
        note(ok)
        return if (ok) len else -1
    }

    override fun text(): Triple<String, String, Boolean>? =
        playlistText(url, allowPrivate, { closed }, classify).also { note(it != null) }

    override fun close() {
        closed = true
        cache.drop(id)
    }
}

/** A server without ranges: one download into a file, read while it arrives. */
private class SpoolSource(private val answer: CastAnswer, private val cache: CastCache, private val url: String,
                          private val allowPrivate: Boolean, private val classify: CastClassify, said: String,
                          length: Long) : CastSource {
    override val id = ids.incrementAndGet()
    private val file = castTempFile(cache.folder)
    private val lock = ReentrantLock()
    private val more = lock.newCondition()
    private var arrived = 0L
    private var done = false
    private var failed = false
    @Volatile private var closed = false
    @Volatile override var size = length
        private set
    override var type = said
        private set
    override var playlist = false
        private set

    override val reason: String? get() = lock.withLock { if (failed) "connection" else null }

    private val download = thread(name = "cast-spool", isDaemon = true) {
        var ok = false
        try {
            val buffer = ByteArray(64 * 1024)
            while (!closed) {
                val n = answer.body.read(buffer)
                if (n < 0) {
                    ok = size < 0 || size == arrived
                    break
                }
                if (!cache.reserve(n.toLong())) break
                file.writeAll(buffer, 0, n, arrived)
                lock.withLock {
                    arrived += n
                    more.signalAll()
                }
            }
        } catch (_: IOException) {
            // said by `failed`
        }
        answer.close()
        lock.withLock {
            if (ok && size < 0) size = arrived
            failed = !ok
            done = true
            more.signalAll()
        }
    }

    /** Waits for enough to know a playlist; false when nothing can be had. */
    fun started(cancelled: () -> Boolean): Boolean {
        lock.withLock {
            while (!done && arrived < MARK.length) {
                if (cancelled()) return false
                more.await(100, TimeUnit.MILLISECONDS)
            }
            if (done && failed) return false
        }
        val mark = ByteArray(MARK.length)
        if (startsAsPlaylist(mark, read(0, mark, 0, mark.size))) {
            playlist = true
            type = PLAYLIST_TYPE
        }
        return true
    }

    override fun reaches(offset: Long): Boolean = offset == 0L || lock.withLock { offset < arrived }

    override fun read(offset: Long, into: ByteArray, off: Int, len: Int): Int {
        val have = lock.withLock {
            while (offset >= arrived && !done && !closed) more.await(100, TimeUnit.MILLISECONDS)
            if (closed) return -1
            if (offset >= arrived) return if (done && !failed) 0 else -1
            arrived
        }
        val count = minOf(len.toLong(), have - offset).toInt()
        return runCatching { file.read(ByteBuffer.wrap(into, off, count), offset) }
            .getOrDefault(-1).let { if (it > 0) it else -1 }
    }

    override fun text(): Triple<String, String, Boolean>? = playlistText(url, allowPrivate, { closed }, classify)

    override fun close() {
        closed = true
        answer.close()
        download.join(2000)
        cache.release(lock.withLock { arrived })
        runCatching { file.close() }
    }
}
