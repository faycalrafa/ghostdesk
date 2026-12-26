package com.ghostdesk.android.cast

import android.content.Context
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.nearbyPlain

import java.io.File
import kotlin.concurrent.thread
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/*
 * The side of the device that casts: the source, its server, and what is heard from the receivers,
 * as gd_cast.c and gd_cast_link.c.
 */

private const val PAGE_WAIT_MS = 120_000L // for the player to appear
private const val PAGE_GONE_MS = 10_000L
private const val PAGE_HIDDEN_MS = 90_000L
private const val GRACE_MS = 2_000L // a receiver is told to stop before the server goes
private const val TELL_MS = 5_000L
private const val TICK_MS = 200L
private const val TITLE_BYTES = 150
private const val CACHE_DIR = "cast"
private val STATES = setOf("loading", "playing", "paused", "ended", "format", "lost")
private val ASSETS = listOf("", "cast.css", "cast.js", "ghost.js", "ghost.css", "hls.light.min.js")

/** Opens a channel for `cast`; what is wrong when nothing can be started. */
internal typealias CastDial = (NearbyDevice, JsonObject, Any, (NearbyChannel?, String) -> Unit) -> String?

/** Removes what an earlier run left in the cache. */
internal fun castSweep(context: Context) {
    File(context.cacheDir, CACHE_DIR).listFiles()?.forEach { it.delete() }
}

/** The last part of an address, or the file name, on one line and short enough for the offer. */
private fun titleOf(what: CastWhat): String {
    val name = when (what) {
        is CastWhat.Content -> what.name
        is CastWhat.Shared -> what.name
        is CastWhat.Address -> what.url.substringAfter("://").substringBefore('?').substringBefore('#')
            .trimEnd('/').substringAfterLast('/')
    }
    val out = StringBuilder()
    var bytes = 0
    for (point in name.codePoints().toArray()) {
        val c = if (point < 0x20 || point == 0x7f) '?'.code else point
        val size = String(Character.toChars(c)).toByteArray().size
        if (bytes + size > TITLE_BYTES) break
        out.appendCodePoint(c)
        bytes += size
    }
    return out.toString().ifEmpty { "Video" }
}

internal class CastSending(
    private val context: Context, private val dial: CastDial,
    /** After every change, on any thread. */
    private val publish: (CastState) -> Unit
) {
    private class Recv(val id: String, var name: String, val device: NearbyDevice) {
        var state = "opening"
        var why = ""
        var asked = false
        var closed = false
        var channel: NearbyChannel? = null
        var place = -1 // in the server
        var hidden = false
        var until = 0L
    }

    private class Session(val what: CastWhat) {
        var phase = CastPhase.OPENING
        val receivers = ArrayList<Recv>()
        var server: CastServer? = null
        var title = ""
        var kind = ""
        var mime = ""
        var live = false
        val clock = CastClock(playing = true)
        var why = ""
        var error = ""
        var copied = 0L
        var total = 0L
        var told = 0L
        var freeAt = 0L
        @Volatile var cancelled = false
    }

    private val lock = Any()
    private var session: Session? = null

    private fun running() = session?.takeIf { it.phase == CastPhase.OPENING || it.phase == CastPhase.CASTING }

    fun start(devices: List<NearbyDevice>, what: CastWhat): String? = synchronized(lock) {
        val targets = devices.distinctBy { it.id }
        if (targets.size !in 1..CAST_RECEIVERS) return "Five devices at most."
        if (running() != null) return "Something is being cast already. Stop it first."
        val next = Session(what)
        targets.forEach { next.receivers.add(Recv(it.id, it.name, it)) }
        session = next
        show(next)
        thread(name = "cast-source", isDaemon = true) { run(next) }
        null
    }

    /** Ends the cast when it came from a shared folder. */
    fun endShared() = synchronized(lock) {
        session?.takeIf { it.what is CastWhat.Shared }?.let { end(it, "", "") }
    }

    fun add(device: NearbyDevice): String? = synchronized(lock) {
        val s = session?.takeIf { it.phase == CastPhase.CASTING } ?: return "Nothing is being cast."
        if (s.receivers.any { it.id == device.id && !it.closed }) return null
        s.receivers.filter { it.id == device.id }.forEach { forget(s, it) }
        if (s.receivers.size >= CAST_RECEIVERS) {
            val gone = s.receivers.firstOrNull { it.closed && it.place < 0 } ?: return "Five devices at most."
            forget(s, gone)
        }
        s.receivers.add(Recv(device.id, device.name, device))
        show(s)
        null
    }

    fun drop(id: String) = synchronized(lock) {
        val s = session?.takeIf { it.phase == CastPhase.CASTING } ?: return
        s.receivers.filter { it.id == id }.forEach { leave(it, "", GRACE_MS) }
        show(s)
    }

    fun command(what: String, pos: Long) = synchronized(lock) {
        val s = session ?: return
        if (what == "stop") {
            end(s, "", "")
        } else if (s.phase == CastPhase.CASTING && s.clock.act(what, pos, castNow())) {
            tell(s)
            show(s)
        }
    }

    /* ---- the channels ---- */

    fun opened(channel: NearbyChannel, ask: NearbyServiceAsk) = synchronized(lock) {
        val s = session
        val r = s?.receivers?.find { it === channel.tag }
        if (s == null || r == null || s.phase != CastPhase.CASTING || r.closed || r.place < 0) {
            channel.close("ended")
            return
        }
        val address = channel.peerAddress
        if (address == null || s.server?.bind(r.place, address) != true) {
            channel.close("unavailable")
            leave(r, "unavailable", 0)
        } else {
            r.channel = channel
            r.name = ask.name
            r.state = "waiting"
            r.until = castNow() + PAGE_WAIT_MS
            channel.send(clockOf(s)) // only now does the other side open its player
        }
        show(s)
    }

    fun packet(channel: NearbyChannel, message: JsonObject) = synchronized(lock) {
        val s = session ?: return
        val r = s.receivers.find { it === channel.tag } ?: return
        if (heard(s, r, message)) show(s)
    }

    fun closed(channel: NearbyChannel, reason: String) = failed(channel.tag, if (reason == "ended") "left" else reason)

    /** A request that opened nothing, or a channel that ended. */
    private fun failed(tag: Any?, why: String) = synchronized(lock) {
        val s = session ?: return
        val r = s.receivers.find { it === tag } ?: return
        leave(r, why, 0)
        show(s)
    }

    /* ---- the cast's own thread ---- */

    private fun run(s: Session) {
        var cache: CastCache? = null
        var source: CastSource? = null
        var hls: CastHls? = null
        var server: CastServer? = null
        try {
            val dir = File(context.cacheDir, CACHE_DIR)
            val blocks = CastCache(dir, CastCache.blocksFor(dir)).also { cache = it }
            val cancelled = { s.cancelled }
            val opened = CastSource.open(context, s.what, blocks, cancelled) { copied, total ->
                synchronized(lock) {
                    s.copied = copied
                    s.total = total
                    show(s)
                }
            }.also { source = it }
            var live = false
            if (opened.playlist) {
                val text = opened.text()?.first ?: throw CastFail("connection", "This address cannot be reached.")
                if (CastHls.drm(text)) throw CastFail("drm", DRM_SENTENCE)
                live = "#EXTINF" in text && "#EXT-X-ENDLIST" !in text
            }
            val assets = ASSETS.associateWith { name ->
                context.assets.open(name.ifEmpty { "index.html" }).use { it.readBytes() }
            }
            val parts = CastHls { u, p -> CastSource.openAddress(u, p, blocks, cancelled) }.also { hls = it }
            val ops = object : CastServerOps {
                override fun asset(name: String) = assets[name]
                override fun clock(place: Int) = page(s, place)
                override fun state(place: Int, body: String) = posted(s, place, body)
            }
            server = CastServer(opened, blocks, parts, ops)
            synchronized(lock) {
                if (s.phase != CastPhase.OPENING) return@synchronized
                s.server = server
                s.title = titleOf(s.what)
                s.mime = opened.type
                s.kind = opened.type.substringBefore('/').takeIf { it == "audio" || it == "image" } ?: "video"
                s.live = live
                s.phase = CastPhase.CASTING
                s.told = castNow()
                show(s)
            }
            while (tick(s)) Thread.sleep(TICK_MS)
        } catch (e: CastFail) {
            synchronized(lock) { end(s, e.reason, e.sentence) }
        } catch (e: Exception) {
            synchronized(lock) { end(s, "unavailable", "The cast could not be started.") }
        } finally {
            val wait = synchronized(lock) { s.freeAt - castNow() }
            if (server != null && wait > 0) Thread.sleep(minOf(wait, GRACE_MS))
            server?.close() // first: its threads read all the rest
            hls?.close()
            source?.close()
            (s.what as? CastWhat.Shared)?.let { runCatching { it.stream.close() } }
            cache?.close()
        }
    }

    /** False when the cast is over. */
    private fun tick(s: Session): Boolean = synchronized(lock) {
        if (s.phase != CastPhase.CASTING) return false
        val server = s.server ?: return false
        val now = castNow()
        server.reason?.let {
            end(s, it, if (it == "drm") DRM_SENTENCE else "The connection to the video was lost.")
            return false
        }
        for (r in s.receivers.toList()) {
            if (!r.closed && !r.asked) ask(s, r)
            if (!r.closed && r.channel != null && now >= r.until) leave(r, "left", 0)
            if (r.closed && r.place >= 0 && now >= r.until) {
                server.remove(r.place)
                r.place = -1
            }
        }
        if (s.receivers.all { it.closed }) {
            end(s, "", "")
            return false
        }
        if (s.clock.playing && s.clock.dur > 0 && s.clock.pos(now) >= s.clock.dur) {
            s.clock.act("pause", 0, now)
            tell(s)
        }
        if (now - s.told >= TELL_MS) tell(s)
        show(s)
        true
    }

    private fun ask(s: Session, r: Recv) {
        r.asked = true
        // The token serves nobody until the connection says which address it goes to.
        val added = s.server?.add(null) ?: return leave(r, "full", 0)
        r.place = added.second
        val args = buildJsonObject {
            put("port", s.server?.port ?: 0)
            put("token", added.first)
            put("title", s.title)
            put("kind", s.kind)
            put("mime", s.mime)
            put("live", s.live)
        }
        val problem = dial(r.device, args, r) { channel, why -> if (channel == null) failed(r, why) }
        if (problem != null) leave(r, "connection", 0)
    }

    private fun leave(r: Recv, why: String, grace: Long) {
        if (r.closed) return
        r.closed = true
        r.state = "closed"
        r.why = why
        r.until = castNow() + grace
        val channel = r.channel ?: return
        if (grace > 0) {
            channel.send(buildJsonObject {
                put("t", "cmd")
                put("do", "stop")
            })
        }
        r.channel = null
        channel.close("ended")
    }

    /** Takes a receiver off the list, and its token off the server. */
    private fun forget(s: Session, r: Recv) {
        leave(r, "", 0)
        if (r.place >= 0) s.server?.remove(r.place)
        r.place = -1
        s.receivers.remove(r)
    }

    private fun end(s: Session, why: String, error: String) {
        if (s.phase != CastPhase.OPENING && s.phase != CastPhase.CASTING) return
        val now = castNow()
        s.clock.pos = s.clock.pos(now)
        s.clock.playing = false
        s.phase = if (s.phase == CastPhase.OPENING && why.isNotEmpty()) CastPhase.FAILED else CastPhase.ENDED
        s.cancelled = true
        s.why = why
        s.error = error
        s.receivers.forEach { leave(it, "", GRACE_MS) }
        s.freeAt = now + GRACE_MS
        show(s)
    }

    /* ---- what both sides are told ---- */

    private fun clockOf(s: Session) = buildJsonObject {
        put("t", "clock")
        put("playing", s.clock.playing)
        put("pos", s.clock.pos(castNow()))
        put("dur", s.clock.dur)
    }

    private fun tell(s: Session) {
        val message = clockOf(s)
        s.receivers.forEach { it.channel?.send(message) }
        s.told = castNow()
    }

    private fun show(s: Session) {
        if (s !== session) return
        val receivers = s.receivers.map {
            val word = if (it.state == "format") it.state else it.why
            CastReceiver(it.id, it.name, it.state, it.why, castSentence(word, nearbyPlain(it.name)))
        }
        publish(CastState(s.phase, s.title, s.kind, s.live, s.phase == CastPhase.CASTING && s.clock.playing,
            s.clock.pos(castNow()), s.clock.dur, receivers, s.why, s.error, s.copied, s.total))
    }

    /* ---- the server's callbacks ---- */

    private fun at(s: Session, place: Int) = s.receivers.find { it.place == place }

    private fun putOff(r: Recv) {
        r.until = castNow() + if (r.hidden) PAGE_HIDDEN_MS else PAGE_GONE_MS
    }

    private fun seen(r: Recv) {
        putOff(r)
        if (r.state == "waiting") r.state = "loading"
    }

    private fun page(s: Session, place: Int): String = synchronized(lock) {
        val r = at(s, place)
        if (r != null && !r.closed) seen(r)
        JsonObject(clockOf(s) + buildJsonObject {
            put("title", s.title)
            put("kind", s.kind)
            put("mime", s.mime)
            put("live", s.live)
            put("stop", r == null || r.closed || s.phase != CastPhase.CASTING)
        }).toString()
    }

    private fun posted(s: Session, place: Int, body: String) {
        val message = runCatching { Json.parseToJsonElement(body) }.getOrNull() as? JsonObject ?: return
        synchronized(lock) {
            val r = at(s, place)?.takeIf { !it.closed } ?: return
            seen(r)
            if (heard(s, r, message)) show(s)
        }
    }

    /** A state or a command of a receiver; true when what the screen shows changed. */
    private fun heard(s: Session, r: Recv, message: JsonObject): Boolean {
        if (s.phase != CastPhase.CASTING || r.closed) return false
        val now = castNow()
        val pos = message.castNumber("pos") ?: -1
        when (message.castText("t")) {
            "bye" -> {
                leave(r, "left", 0)
                return true
            }
            "cmd" -> {
                val what = message.castText("do").orEmpty()
                if (what == "stop") end(s, "", "")
                else if (s.clock.act(what, pos, now)) tell(s)
                else return false
                return true
            }
            "state" -> Unit
            else -> return false
        }
        r.hidden = message.castFlag("hidden") == true
        putOff(r)
        val at = message.castText("at")?.takeIf { it in STATES } ?: return false
        var changed = r.state != at
        var told = false
        r.state = at
        val dur = message.castNumber("dur") ?: 0
        if (dur > 0 && dur < (1L shl 50) && !s.live && s.clock.dur == 0L) {
            s.clock.dur = dur
            changed = true
            told = true
        }
        if (!s.clock.started && at == "playing") {
            s.clock.started = true
            s.clock.at = now
            told = true
        }
        if (changed && at == "ended" && s.clock.playing) {
            s.clock.act("pause", 0, now)
            told = true
        }
        if (told) tell(s)
        return changed
    }
}
