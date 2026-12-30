package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyPacket
import java.io.InputStream
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong
import kotlin.concurrent.thread
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* The bytes of files, as gd_chat_blob.c. On a chat channel the reader of a message with a small file asks for it (`want`)
 * before it stores and acknowledges the message; the writer answers `blob`, packets 0x70 and `end`, or `none`. The thread
 * that sends bytes is used for large files too. */

internal const val CHAT_BLOB = 0x70
private const val WAIT_MS = 20_000L // without a packet of the file
private const val BACKLOG_MAX = 1 shl 20
private const val CHUNK = 65_536
private const val BT_CHUNK = 4096
private const val LINGER_MS = 180_000L // an older reader without `from` ends the channel
private const val ACK_TIMEOUT_MS = 60_000L
private const val MIN_PART_CHUNK = 4096

private val timer = ScheduledThreadPoolExecutor(1) { Thread(it, "chat-wait").apply { isDaemon = true } }.apply {
    setKeepAliveTime(10, TimeUnit.SECONDS)
    allowCoreThreadTimeOut(true)
}

private fun say(channel: NearbyChannel, type: String, id: String, size: Long = 0, from: Long = -1L) {
    channel.send(buildJsonObject {
        put("t", type)
        put("id", id)
        if (size > 0) put("size", size)
        if (from >= 0) put("from", from)
    })
}

/** Guarded by the service. */
internal class ChatBlobs(private val chat: ChatService) {
    class Job(
        val channel: NearbyChannel, val message: String, val contact: String, val fetch: Boolean,
        val size: Long = 0L, val from: Long = 0L, val paced: Boolean = false
    ) {
        @Volatile var stop = false
        @Volatile var sent = false
        val acked = AtomicLong(from)
    }

    /** A received message that waits for its small file: one for each channel. */
    private class Want(val link: ChatLink, val message: ChatMessage) {
        var writer: ChatMedia.Writer? = null
        var tries = 0
        var deadline = 0L
    }

    val jobs = mutableListOf<Job>()
    private val wants = mutableMapOf<NearbyChannel, Want>()

    /** Takes [stream]. */
    fun send(
        channel: NearbyChannel, contact: String, id: String, stream: InputStream, size: Long, fetch: Boolean,
        from: Long = 0L, paced: Boolean = false
    ) {
        val job = Job(channel, id, contact, fetch, size, from, paced)
        jobs.add(job)
        thread(name = "chat-send", isDaemon = true) {
            try { stream.use { bytes(job, it, size) } } catch (_: Exception) { channel.close("ended") }
            synchronized(chat) { jobs.remove(job) }
        }
    }

    /** A receipt (0x71) from the reader of a paced fetch. */
    fun got(channel: NearbyChannel, total: Long) {
        synchronized(chat) {
            val job = jobs.find { it.channel === channel && it.fetch && it.paced } ?: return
            job.acked.updateAndGet { if (total > it && total <= job.size) total else it }
            chat.fetching.sent(job)
        }
    }

    /** Holder pauses sending [message]: closes its channel with `paused`. */
    fun pause(message: String) {
        jobs.filter { it.fetch && it.message == message }.forEach {
            it.stop = true
            it.channel.close("paused")
        }
    }

    private fun skipTo(stream: InputStream, from: Long): Boolean {
        var skipped = 0L
        while (skipped < from) {
            val n = stream.skip(from - skipped)
            if (n > 0) skipped += n else if (stream.read() < 0) return false else skipped++
        }
        return true
    }

    private fun sendPaced(job: Job, stream: InputStream, size: Long, limit: Int) {
        val channel = job.channel
        if (job.from < 0 || job.from >= size || !skipTo(stream, job.from)) return channel.close("missing")
        val buffer = ByteArray(CHUNK)
        val pace = ChatPace(job.from)
        var lastAcked = job.from
        var lastAckAt = chat.clock()
        var sent = job.from
        say(channel, "blob", job.message, size, job.from)
        while ((sent < size || job.acked.get() < size) && !job.stop && channel.open.value) {
            val now = chat.clock()
            val ack = job.acked.get()
            if (ack > lastAcked) { pace.got(ack, now); lastAcked = ack; lastAckAt = now }
            if (now - lastAckAt >= ACK_TIMEOUT_MS) break
            val room = pace.room()
            var want = pace.packet()
            if (room < want && room >= MIN_PART_CHUNK) want = room // Addendum 5d
            if (sent >= size || room < want || channel.backlog >= limit) { Thread.sleep(5); continue }
            val n = stream.read(buffer, 0, minOf(want.toLong(), size - sent).toInt())
            if (n <= 0 || !channel.send(CHAT_BLOB, buffer.copyOf(n), owned = true)) break
            sent += n
            pace.sent(n, now)
        }
        job.sent = true
        channel.close("ended")
    }

    private fun bytes(job: Job, stream: InputStream, size: Long) {
        val channel = job.channel
        val limit = minOf(BACKLOG_MAX, channel.queueBytes / 2)
        if (job.fetch && job.paced) return sendPaced(job, stream, size, limit)
        val chunk = if (channel.overBluetooth) BT_CHUNK else if (job.fetch) NearbyPacket.MAX - 1 else CHUNK
        val buffer = ByteArray(chunk)
        say(channel, "blob", job.message, size)
        var left = size
        while (left > 0 && !job.stop && channel.open.value) {
            if (channel.backlog >= limit) { Thread.sleep(20); continue }
            val n = stream.read(buffer, 0, minOf(left, chunk.toLong()).toInt())
            if (n <= 0 || !channel.send(CHAT_BLOB, buffer.copyOf(n), owned = true)) break
            left -= n
        }
        job.sent = true // before `end`: the reader may ask again right after it
        if (!job.fetch) return say(channel, "end", job.message)
        var waited = 0L
        while (left == 0L && waited < LINGER_MS && !job.stop && channel.open.value) { Thread.sleep(20); waited += 20 }
        channel.close("ended")
    }

    /** `want`: only a small file of a message that was written to this contact. */
    private fun serve(link: ChatLink, id: String) {
        if (jobs.any { it.channel === link.channel && !it.sent }) return // one at a time
        val m = chat.log(link.contact).messages.find { it.id == id && it.out && !it.gone }.takeIf { link.v2 }
        val file = m?.file?.takeIf { it.sha.isNotEmpty() }
        val source = file?.let { chat.files.media.file(it.sha) }?.takeIf { it.length() == file.size }
        val stream = source?.let { runCatching { it.inputStream() }.getOrNull() }
        if (file == null || stream == null) return say(link.channel, "none", id)
        send(link.channel, link.contact, id, stream, file.size, false)
    }

    private fun ask(want: Want) {
        want.tries++
        want.deadline = System.nanoTime() / 1_000_000 + WAIT_MS
        say(want.link.channel, "want", want.message.id)
        watch(want, WAIT_MS)
    }

    private fun watch(want: Want, delay: Long) {
        timer.schedule({
            synchronized(chat) {
                if (wants[want.link.channel] !== want) return@synchronized
                val left = want.deadline - System.nanoTime() / 1_000_000
                if (left > 0) watch(want, left) else finish(want, lost = true, answer = true)
            }
            chat.tell()
        }, delay, TimeUnit.MILLISECONDS)
    }

    /** The message is stored, with its bytes or as `lost`, and then acknowledged. [answer]: the channel still takes it. */
    private fun finish(want: Want, lost: Boolean, answer: Boolean) {
        want.writer?.drop()
        want.writer = null
        wants.remove(want.link.channel)
        if (chat.keep(want.link.contact, want.message.copy(lost = lost)) && answer) {
            say(want.link.channel, "ack", want.message.id)
        }
        chat.mediaLimit()
    }

    fun want(link: ChatLink, m: ChatMessage) {
        val file = m.file ?: return
        if (chat.files.media.file(file.sha)?.length() == file.size) {
            if (chat.keep(link.contact, m)) say(link.channel, "ack", m.id)
            return
        }
        if (link.channel in wants) return // one is on its way: this one comes again
        val want = Want(link, m)
        wants[link.channel] = want
        ask(want)
    }

    /** `want`, `blob`, `end`, `none` and 0x70; false for another packet. */
    fun packet(link: ChatLink, kind: Int, data: ByteArray, root: JsonObject?): Boolean {
        val want = wants[link.channel]
        if (kind == CHAT_BLOB) {
            want?.writer?.let {
                it.write(data) // finish() tells
                want.deadline = System.nanoTime() / 1_000_000 + WAIT_MS
            }
            return true
        }
        fun string(key: String) = (root?.get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()
        val type = string("t")
        val id = string("id")
        if (type == "want") {
            if (chatIdOk(id)) serve(link, id)
            return true
        }
        if (type != "blob" && type != "end" && type != "none") return false
        if (want == null || want.message.id != id) return true
        val file = want.message.file ?: return true
        want.deadline = System.nanoTime() / 1_000_000 + WAIT_MS
        when (type) {
            "none" -> finish(want, lost = true, answer = true)
            "blob" -> {
                want.writer?.drop()
                want.writer = null
                if ((root?.get("size") as? JsonPrimitive)?.longOrNull != file.size) finish(want, lost = true, answer = true)
                else want.writer = chat.files.media.begin(file.sha, file.size)
            }
            else -> {
                val right = want.writer?.finish() == true
                want.writer = null
                if (right || want.tries > 1) finish(want, lost = !right, answer = true) else ask(want)
            }
        }
        return true
    }

    fun closed(channel: NearbyChannel, reason: String) {
        jobs.filter { it.channel === channel }.forEach { it.stop = true }
        chat.fetching.sendClosed(channel, reason)
        val want = wants[channel] ?: return
        // Closed for being quiet: nothing came for as long as a channel lives without packets.
        if (reason == "quiet") return finish(want, lost = true, answer = false)
        want.writer?.drop()
        wants.remove(channel) // the message comes again
    }
}
