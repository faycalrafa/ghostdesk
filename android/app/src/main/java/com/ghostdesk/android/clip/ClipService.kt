package com.ghostdesk.android.clip

import android.content.ClipData
import android.content.ClipDescription
import android.content.ClipboardManager
import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.PersistableBundle
import android.widget.Toast
import androidx.core.content.FileProvider
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.nearbyPlain
import java.io.File
import java.nio.ByteBuffer
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

private const val SERVICE = "clip"
private const val DATA = 0xA0
private const val PART_MAX = 65_536
private const val BT_PART_MAX = 4096
private const val ACTIVE_MAX = 4
private const val QUIET_MS = 15_000L

internal const val CLIP_TEXT_MAX = 256 * 1024
internal const val CLIP_PICTURE_MAX = 12 * 1024 * 1024

/** The clipboard, as far as what arrives needs it. */
fun interface ClipBoard {
    /** Puts [data] of [type] there, sent by [from]. False when it was not taken. */
    fun write(type: String, data: ByteArray, from: String): Boolean
}

/**
 * The service `clip`: a text or a picture into the clipboard of an own device, both ways. Content stays in memory and
 * is never logged.
 */
class ClipService(
    private val services: NearbyServices,
    private val board: ClipBoard,
    private val paired: (String) -> Boolean,
    override val quietMs: Long = QUIET_MS
) : NearbyServiceHandler {
    override val name = SERVICE

    private class Incoming(val device: String, val from: String, val type: String, size: Int) {
        val data = ByteArray(size)
        var got = 0
    }

    private class Outgoing(val data: ByteArray, private val done: (String) -> Unit) {
        private val told = AtomicBoolean()

        @Volatile
        var ended = false

        fun finish(why: String) {
            if (told.compareAndSet(false, true)) done(why)
        }
    }

    /** By channel; guarded by itself. */
    private val incoming = HashMap<String, Incoming>()

    /**
     * Sends [data] of [type] to [device]. [done] gets "" once it is in that clipboard, else why not; `unsupported` for a
     * version before the service. It may run on any thread, this one too.
     */
    fun send(device: NearbyDevice, type: String, data: ByteArray, done: (String) -> Unit) {
        if (data.isEmpty()) return done("empty")
        if (data.size > limitOf(type)) return done("limit")
        val out = Outgoing(data, done)
        val args = buildJsonObject {
            put("v", 1)
            put("type", type)
            put("size", data.size)
        }
        val problem = services.open(device, SERVICE, args, out) { channel, why ->
            if (channel == null) out.finish(if (why == "unavailable") "unsupported" else why)
        }
        if (problem != null) out.finish("limit")
    }

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        val why = when {
            ask.relation != NearbyRelation.OWN -> "unpaired"
            else -> refusal(ask.args, ask.overBluetooth) ?: synchronized(incoming) { if (full(ask.id)) "busy" else null }
        }
        return if (why != null) NearbyVerdict.TurnAway(why) else NearbyVerdict.LetIn(buildJsonObject { put("v", 1) })
    }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        if (channel.incoming) {
            admit(channel, ask)?.let(channel::close)
            return
        }
        val out = channel.tag as? Outgoing ?: return channel.close("ended")
        thread(name = "clip-send", isDaemon = true) { feed(channel, out) }
    }

    /** Takes a device that was let in. Returns why not, or null. */
    private fun admit(channel: NearbyChannel, ask: NearbyServiceAsk): String? {
        if (!paired(ask.id)) return "unpaired"
        refusal(ask.args, channel.overBluetooth)?.let { return it }
        synchronized(incoming) {
            if (full(ask.id)) return "busy"
            val type = text(ask.args, "type")!!
            incoming[channel.id] = Incoming(ask.id, nearbyPlain(ask.name), type, number(ask.args, "size")!!.toInt())
        }
        return null
    }

    private fun full(device: String) = incoming.size >= ACTIVE_MAX || incoming.values.any { it.device == device }

    /** Never more in the queue than it takes. */
    private fun feed(channel: NearbyChannel, out: Outgoing) {
        val part = if (channel.overBluetooth) BT_PART_MAX else PART_MAX
        var at = 0
        while (at < out.data.size && channel.open.value) {
            if (channel.backlog > channel.queueBytes / 2) {
                Thread.sleep(5)
                continue
            }
            val end = minOf(out.data.size, at + part)
            if (!channel.send(DATA, out.data.copyOfRange(at, end))) return
            at = end
        }
        out.ended = true
        channel.send(buildJsonObject { put("t", "end") })
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        val message = if (kind == NearbyPacket.JSON) {
            runCatching { Json.parseToJsonElement(String(data)) as? JsonObject }.getOrNull() ?: return
        } else null
        if (channel.incoming) take(channel, kind, data, message?.let { text(it, "t") })
        else if (message != null) told(channel, message)
    }

    private fun take(channel: NearbyChannel, kind: Int, data: ByteArray, word: String?) {
        val end = word == "end"
        if (kind == NearbyPacket.JSON && !end || kind != NearbyPacket.JSON && kind != DATA) return
        val got = synchronized(incoming) {
            val s = incoming[channel.id] ?: return // answered already
            val max = if (channel.overBluetooth) BT_PART_MAX else PART_MAX
            if (!end && data.isNotEmpty() && data.size <= max && data.size <= s.data.size - s.got) {
                data.copyInto(s.data, s.got)
                s.got += data.size
                return
            }
            incoming.remove(channel.id) // free before the asker hears of the end and may ask again
            s
        }
        val why = try {
            when {
                !end || !right(got) -> "invalid"
                !board.write(got.type, got.data, got.from) -> "unavailable"
                else -> null
            }
        } finally {
            got.data.fill(0)
        }
        channel.send(buildJsonObject {
            put("t", if (why == null) "set" else "no")
            why?.let { put("why", it) }
        })
    }

    /** The answer to what this phone sends. */
    private fun told(channel: NearbyChannel, message: JsonObject) {
        val out = channel.tag as? Outgoing ?: return
        val word = text(message, "t")
        if (word != "set" && word != "no") return
        out.finish(
            if (word == "set" && out.ended) "" else if (text(message, "why") == "unavailable") "unavailable" else "invalid"
        )
        channel.close("ended")
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        if (channel.incoming) synchronized(incoming) { incoming.remove(channel.id)?.data?.fill(0) }
        else (channel.tag as? Outgoing)?.finish(if (reason == "ended") "connection" else reason)
    }

    private fun limitOf(type: String) = if (type.startsWith("text/")) CLIP_TEXT_MAX else CLIP_PICTURE_MAX

    private fun text(o: JsonObject, key: String) = (o[key] as? JsonPrimitive)?.takeIf { it.isString }?.content
    private fun number(o: JsonObject, key: String) = (o[key] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull

    /** Why a request with these [args] is not taken, or null. */
    private fun refusal(args: JsonObject, bluetooth: Boolean): String? {
        val v = (args["v"] as? JsonPrimitive)?.takeIf { !it.isString }?.intOrNull
        val type = text(args, "type")
        val size = number(args, "size")
        return when {
            v != 1 || type !in listOf("text/plain", "image/png", "image/jpeg") || size == null || size < 1 -> "invalid"
            size > limitOf(type!!) || bluetooth && !type.startsWith("text/") -> "limit"
            else -> null
        }
    }

    private fun right(s: Incoming): Boolean {
        if (s.got != s.data.size) return false
        fun begins(vararg bytes: Int) = s.data.size >= bytes.size && bytes.indices.all { s.data[it] == bytes[it].toByte() }
        return when (s.type) {
            "image/png" -> begins(0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a)
            "image/jpeg" -> begins(0xff, 0xd8, 0xff)
            // A new decoder reports what is malformed.
            else -> 0.toByte() !in s.data && runCatching { Charsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(s.data)) }.isSuccess
        }
    }
}

/** The phone's clipboard. A picture goes through the one file of `cacheDir/clip`, replaced each time. */
class AndroidClipBoard(private val context: Context, private val onScreen: () -> Boolean) : ClipBoard {
    private val main = Handler(Looper.getMainLooper())

    override fun write(type: String, data: ByteArray, from: String): Boolean = try {
        val clip = if (type.startsWith("text/")) ClipData.newPlainText("Lightsout", String(data)) else picture(type, data)
        if (Build.VERSION.SDK_INT >= 33) {
            clip.description.extras = PersistableBundle().apply { putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true) }
        }
        var taken = false
        val done = CountDownLatch(1)
        main.post {
            try {
                (context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).setPrimaryClip(clip)
                taken = true
                if (onScreen()) Toast.makeText(context, "Pasted from $from", Toast.LENGTH_SHORT).show()
            } catch (e: Exception) {
                AppLog.w("Clip", "The clipboard cannot be set: ${e.javaClass.simpleName}")
            } finally {
                done.countDown()
            }
        }
        done.await(5, TimeUnit.SECONDS) && taken
    } catch (e: Exception) {
        AppLog.w("Clip", "The clipboard cannot be set: ${e.javaClass.simpleName}")
        false
    }

    private fun picture(type: String, data: ByteArray): ClipData {
        val dir = File(context.cacheDir, "clip").apply { mkdirs() }
        dir.listFiles()?.forEach { it.delete() }
        val file = File(dir, if (type == "image/png") "clip.png" else "clip.jpg").apply { writeBytes(data) }
        val uri = FileProvider.getUriForFile(context, "${context.packageName}.fileprovider", file)
        return ClipData.newUri(context.contentResolver, "Lightsout", uri)
    }
}
