package com.ghostdesk.android.av

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyPrompt
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.nearbyPlain
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

const val AV_SERVICE = "av"
internal const val AV_SOUND = 0x50
internal const val AV_PICTURE = 0x51
internal const val AV_RATE = 48_000
internal const val AV_FRAMES = 960 // 20 ms
internal const val AV_PICTURE_MAX = 262_143
internal const val AV_HOT = 450 // tenths of a degree
internal const val AV_GRANT_MS = 30_000L
private const val IN_MAX = 4
private const val TICK_MS = 5_000L

/** What one device does with another's sound or camera. */
enum class AvMode(val word: String) { SPEAKER("speaker"), MIC("mic"), CAMERA("camera") }

/** A line of the notice. [out]: this phone's sound plays on [name]; otherwise [name] uses this phone. */
data class AvShown(
    val id: String, val name: String, val mode: AvMode, val out: Boolean = false, val muted: Boolean = false,
    val hot: Boolean = false, val onlyThere: Boolean = false, val volume: Int = 100
)

/** A channel, as far as this service needs one. */
interface AvLine {
    val id: String
    val incoming: Boolean
    fun send(kind: Int, data: ByteArray)
    fun send(message: JsonObject)
    fun close(why: String)
}

/** Microphone and camera are only answered on the screen that asks for them. */
internal fun avNeedsConsent(prompt: NearbyPrompt): Boolean =
    prompt.service == AV_SERVICE && avMode(prompt.peer.args).let { it == AvMode.MIC || it == AvMode.CAMERA }

internal fun avMode(args: JsonObject): AvMode? = AvMode.entries.find { it.word == args.avText("mode") }

/** Playback capture exists from Android 10 on; before that the entry is not shown. */
fun avCanPlayThere(sdk: Int): Boolean = sdk >= 29

internal fun avSentence(shown: AvShown): String = nearbyPlain(shown.name).let { name ->
    when {
        shown.out -> "This phone's sound plays on $name"
        shown.mode == AvMode.CAMERA -> "$name uses this camera" + if (shown.hot) " (too warm: smaller picture)" else ""
        shown.mode == AvMode.MIC -> "$name uses this microphone"
        else -> "$name plays sound on this phone"
    }
}

private fun JsonObject.avText(key: String) = (get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content
private fun JsonObject.avNumber(key: String) = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull
private fun JsonObject.avFlag(key: String) = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.booleanOrNull

private fun avBytes(seq: Int, block: ShortArray) = ByteArray(2 + 2 * block.size).also {
    it[0] = (seq shr 8).toByte()
    it[1] = seq.toByte()
    for (i in block.indices) {
        it[2 + 2 * i] = block[i].toInt().toByte()
        it[3 + 2 * i] = (block[i].toInt() shr 8).toByte()
    }
}

/**
 * The service `av` (C8), as gd_av.c: this phone as speaker, microphone or camera of another device, and its sound on
 * another device. Safe from any thread. The threads of the devices never take this object's lock.
 */
class AvService(
    private val open: (NearbyDevice, JsonObject, Any, (String) -> Unit) -> String?,
    private val paired: (String) -> Boolean, private val friend: (String) -> Boolean,
    private val devices: AvDevices,
    /** Starts the foreground service for what [shown] holds. False when Android refuses. */
    private val foreground: () -> Boolean,
    private val clock: () -> Long = { System.nanoTime() / 1_000_000 }
) : NearbyServiceHandler {
    override val name = AV_SERVICE
    override val requiresFast: Boolean = true

    private class Session(val line: AvLine, val device: String, val peer: String, val mode: AvMode) {
        var share: Share? = null
        var player: AvPlayer? = null
        var mic: AutoCloseable? = null
        var lens: AvLens? = null

        @Volatile var muted = false
        @Volatile var size = AvSize(1280, 720, 30)
        var volume = 100
        var front = false
        var torch = false
        var hot = false
    }

    private class Share(val capture: AvCapture, val device: String, val peer: String) {
        var onlyThere = false
    }

    private class Grant(val peer: String, val until: Long)

    private val sessions = LinkedHashMap<String, Session>()
    private val grants = HashMap<Pair<String, AvMode>, Grant>()
    private var asking: Share? = null

    private val timer = ScheduledThreadPoolExecutor(1) { Thread(it, "av").apply { isDaemon = true } }.apply {
        setKeepAliveTime(10, TimeUnit.SECONDS)
        allowCoreThreadTimeOut(true)
        removeOnCancelPolicy = true
    }
    private var ticking: ScheduledFuture<*>? = null

    private val shownNow = MutableStateFlow(emptyList<AvShown>())

    /** What the notice says; empty when nothing of this phone is in use. */
    val shown: StateFlow<List<AvShown>> = shownNow.asStateFlow()

    /* ---- asked ---- */

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        val mode = avMode(ask.args)
        return when {
            ask.relation == NearbyRelation.STRANGER -> NearbyVerdict.TurnAway("unpaired")
            mode == null -> NearbyVerdict.TurnAway("invalid")
            mode == AvMode.MIC && !devices.has("mic") -> NearbyVerdict.TurnAway("unavailable")
            mode == AvMode.CAMERA && !devices.has("camera") -> NearbyVerdict.TurnAway("unavailable")
            full(mode) -> NearbyVerdict.TurnAway("full")
            mode == AvMode.SPEAKER && ask.relation == NearbyRelation.OWN -> NearbyVerdict.LetIn()
            else -> NearbyVerdict.AskOwner // microphone and camera: each time, also for own devices
        }
    }

    override fun answerArgs(ask: NearbyServiceAsk): JsonObject {
        if (avMode(ask.args) != AvMode.CAMERA) return JsonObject(emptyMap())
        val size = avSize(ask.args).let { if (devices.temperature() >= AV_HOT) avCooler(it) else it }
        return buildJsonObject { put("width", size.width); put("height", size.height); put("fps", size.fps) }
    }

    /** One microphone and one camera at a time; several devices can play here. */
    @Synchronized
    private fun full(mode: AvMode): Boolean {
        val used = sessions.values.count { it.share == null && it.mode == mode }
        return used >= if (mode == AvMode.SPEAKER) IN_MAX else 1
    }

    /** The owner said yes on the screen: good for one channel of this device, for a short while. */
    @Synchronized
    fun grant(device: String, peer: String, mode: AvMode) {
        grants[device to mode] = Grant(peer, clock() + AV_GRANT_MS)
        publish()
        if (!foreground()) revoke(device, mode)
    }

    @Synchronized
    fun revoke(device: String, mode: AvMode) {
        if (grants.remove(device to mode) != null) publish()
    }

    /* ---- channels ---- */

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        opened(object : AvLine {
            override val id = channel.id
            override val incoming = channel.incoming
            override fun send(kind: Int, data: ByteArray) {
                channel.send(kind, data, true)
            }
            override fun send(message: JsonObject) {
                channel.send(message)
            }
            override fun close(why: String) = channel.close(why)
        }, ask, channel.tag)
    }

    @Synchronized
    internal fun opened(line: AvLine, ask: NearbyServiceAsk, tag: Any?) {
        val why = if (line.incoming) admit(line, ask) else accepted(line, ask, tag)
        if (why != null) line.close(why)
        publish()
    }

    /** A device that asked here. Returns why the channel ends at once, or null. */
    private fun admit(line: AvLine, ask: NearbyServiceAsk): String? {
        val mode = avMode(ask.args) ?: return "invalid"
        // Checked again: the pairing or the friendship may be gone since judge().
        val known = if (ask.relation == NearbyRelation.OWN) paired(ask.id) else friend(ask.id)
        if (!known) return "permission"
        if (mode != AvMode.SPEAKER) {
            val grant = grants.remove(ask.id to mode)
            if (grant == null || clock() > grant.until) return "permission"
        }
        if (full(mode)) return "full"
        val session = Session(line, ask.id, ask.name, mode)
        sessions[line.id] = session
        // The foreground service first: Android hands out the devices only then.
        publish()
        if (!foreground() && mode != AvMode.SPEAKER) return drop(line.id, "permission")
        wake()
        val started = when (mode) {
            AvMode.SPEAKER -> devices.speaker().also { session.player = it } != null
            AvMode.MIC -> devices.microphone(sender(session)).also { session.mic = it } != null
            AvMode.CAMERA -> {
                session.size = avSize(ask.args)
                if (devices.temperature() >= AV_HOT) {
                    session.size = avCooler(session.size)
                    session.hot = true
                }
                devices.camera(session.size, false, false, pictures(session)) { line.close("unavailable") }
                    .also { session.lens = it } != null
            }
        }
        return if (started) null else drop(line.id, "unavailable")
    }

    /** The channel asked for by [playThere] was accepted. */
    private fun accepted(line: AvLine, ask: NearbyServiceAsk, tag: Any?): String? {
        val share = tag as? Share ?: return "ended"
        if (asking !== share) return "ended"
        asking = null
        val session = Session(line, ask.id, ask.name, AvMode.SPEAKER).also { it.share = share }
        sessions[line.id] = session
        if (share.onlyThere) devices.muteHere(true)
        return if (share.capture.start(sender(session))) null else drop(line.id, "unavailable")
    }

    private fun sender(session: Session): (ShortArray) -> Unit {
        var seq = 0
        return { block ->
            if (!session.muted) {
                session.line.send(AV_SOUND, avBytes(seq, block))
                seq = seq + 1 and 0xFFFF
            }
        }
    }

    private fun pictures(session: Session): (ByteArray, Int, Int) -> Unit = { jpeg, width, height ->
        if (!session.muted && jpeg.size <= AV_PICTURE_MAX) {
            // The camera may not have the size that was announced.
            val size = session.size
            if (width != size.width || height != size.height) tellSize(session, AvSize(width, height, size.fps))
            session.line.send(AV_PICTURE, jpeg)
        }
    }

    private fun tellSize(session: Session, size: AvSize) {
        session.size = size
        session.line.send(buildJsonObject {
            put("t", "size"); put("width", size.width); put("height", size.height); put("fps", size.fps)
        })
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) = packet(channel.id, kind, data)

    @Synchronized
    internal fun packet(id: String, kind: Int, data: ByteArray) {
        val session = sessions[id] ?: return
        if (session.share != null) return
        if (kind == AV_SOUND) {
            val player = session.player ?: return
            if (session.muted || data.size != 2 + 4 * AV_FRAMES) return
            val block = ShortArray(2 * AV_FRAMES) {
                ((data[2 + 2 * it].toInt() and 0xFF) or (data[3 + 2 * it].toInt() shl 8)).toShort()
            }
            player.hear((data[0].toInt() and 0xFF shl 8) or (data[1].toInt() and 0xFF), block)
        } else if (kind == NearbyPacket.JSON) {
            val root = runCatching { Json.parseToJsonElement(String(data)) as JsonObject }.getOrNull() ?: return
            if (message(session, root)) publish()
        }
    }

    /** Returns whether the notice changed. */
    private fun message(session: Session, root: JsonObject): Boolean {
        when (root.avText("t")) {
            "mute" -> session.muted = root.avFlag("on") ?: return false
            "volume" -> {
                val level = root.avNumber("level")?.takeIf { it in 0..100 }?.toInt() ?: return false
                session.volume = level
                session.player?.volume(level)
            }
            "camera" -> {
                val lens = session.lens ?: return false
                val facing = root.avText("facing")
                if (facing != "front" && facing != "back") return false
                val torch = root.avFlag("torch") ?: return false
                if (facing == "back" || devices.has("front")) session.front = facing == "front"
                session.torch = torch && devices.has("torch")
                lens.look(session.front, session.torch)
                return false
            }
            else -> return false
        }
        return true
    }

    override fun onClose(channel: NearbyChannel, reason: String) = closed(channel.id)

    @Synchronized
    internal fun closed(id: String) {
        drop(id, "")
        publish()
    }

    /** Lets go of everything of one session. Returns [why]. */
    private fun drop(id: String, why: String): String {
        val session = sessions.remove(id) ?: return why
        quietly { session.player?.close() }
        quietly { session.mic?.close() }
        quietly { session.lens?.close() }
        session.share?.let(::end)
        return why
    }

    private fun end(share: Share) {
        quietly { share.capture.stop() }
        if (share.onlyThere) devices.muteHere(false)
        share.onlyThere = false
    }

    private fun quietly(block: () -> Unit) {
        try {
            block()
        } catch (e: Exception) {
            AppLog.w("Av", "A device did not close: ${e.javaClass.simpleName}")
        }
    }

    /* ---- the owner of this phone ---- */

    /** Plays this phone's sound on [device]; one device at a time. Returns what is wrong, or null. */
    @Synchronized
    fun playThere(device: NearbyDevice, capture: AvCapture): String? {
        if (asking != null || sessions.values.any { it.share != null }) {
            capture.stop()
            return "This phone's sound already plays on another device."
        }
        val share = Share(capture, device.id, device.name)
        asking = share
        publish()
        val args = buildJsonObject { put("mode", AvMode.SPEAKER.word) }
        val problem = open(device, args, share) { failed(share) }
        if (problem != null) failed(share)
        return problem
    }

    @Synchronized
    private fun failed(share: Any) {
        val pending = asking?.takeIf { it === share } ?: return
        asking = null
        end(pending)
        publish()
    }

    /** "Stop", on a device that uses this phone or the one that plays its sound. */
    @Synchronized
    fun stop(id: String) {
        asking?.takeIf { it.device == id }?.let(::failed)
        sessions[id]?.let {
            drop(id, "")
            it.line.close("ended")
        }
        publish()
    }

    @Synchronized
    fun stopAll() {
        grants.clear()
        asking?.let(::failed)
        sessions.keys.toList().forEach(::stop)
        publish()
    }

    /** Android ended what the sound of this phone needs. */
    @Synchronized
    fun captureGone() {
        asking?.let(::failed)
        sessions.values.filter { it.share != null }.map { it.line.id }.forEach(::stop)
    }

    /** "Only there": this phone's own output stays silent while its sound plays elsewhere. */
    @Synchronized
    fun setOnlyThere(on: Boolean) {
        val session = sessions.values.find { it.share != null }
        val share = session?.share ?: asking ?: return
        if (share.onlyThere == on) return
        share.onlyThere = on
        if (session != null) devices.muteHere(on)
        publish()
    }

    @Synchronized
    fun setMuted(id: String, on: Boolean) {
        val session = sessions[id] ?: return
        session.muted = on
        if (session.share != null) session.line.send(buildJsonObject { put("t", "mute"); put("on", on) })
        publish()
    }

    /** Of the device that plays this phone's sound. */
    @Synchronized
    fun setVolume(id: String, level: Int) {
        val session = sessions[id]?.takeIf { it.share != null && level in 0..100 } ?: return
        session.volume = level
        session.line.send(buildJsonObject { put("t", "volume"); put("level", level) })
        publish()
    }

    /* ---- the clock and the notice ---- */

    private fun wake() {
        if (ticking == null) ticking = timer.scheduleWithFixedDelay(::tick, TICK_MS, TICK_MS, TimeUnit.MILLISECONDS)
    }

    @Synchronized
    internal fun tick() {
        try {
            val time = clock()
            var changed = grants.values.removeAll { time > it.until }
            val cameras = sessions.values.filter { it.lens != null && !it.hot }
            if (cameras.isNotEmpty() && devices.temperature() >= AV_HOT) cameras.forEach {
                it.hot = true
                val size = avCooler(it.size)
                it.lens?.resize(size)
                tellSize(it, size)
                changed = true
            }
            if (changed) publish()
            if (sessions.isEmpty() && grants.isEmpty()) {
                ticking?.cancel(false)
                ticking = null
            }
        } catch (e: Exception) {
            AppLog.e("Av", "A step failed: ${e.javaClass.simpleName}")
        }
    }

    private fun publish() {
        if (grants.isNotEmpty()) wake()
        val open = sessions.values.map {
            AvShown(
                it.line.id, it.peer, it.mode, it.share != null, it.muted, it.hot, it.share?.onlyThere == true, it.volume
            )
        }
        val granted = grants.map { (key, grant) -> AvShown(key.first, grant.peer, key.second) }
        val waiting = asking?.let { AvShown(it.device, it.peer, AvMode.SPEAKER, out = true, onlyThere = it.onlyThere) }
        // The camera first, then the microphone: the notice leads with the most private.
        shownNow.value = (open + granted + listOfNotNull(waiting)).sortedByDescending { if (it.out) 0 else it.mode.ordinal + 1 }
    }
}
