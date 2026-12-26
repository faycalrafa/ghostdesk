package com.ghostdesk.android.chat

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.walkie.LEVEL_MS
import com.ghostdesk.android.walkie.WalkieAudio
import com.ghostdesk.android.walkie.WalkieCodec
import com.ghostdesk.android.walkie.WalkieMic
import com.ghostdesk.android.walkie.WalkieState
import com.ghostdesk.android.walkie.walkieNextTick
import java.io.ByteArrayOutputStream
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

private const val PACKET_MS = 20L
private const val PACKET_MAX = 400
internal const val VOICE_PACKETS_MAX = 15_000 // 5 minutes
private const val PACKETS_MIN = 25 // half a second
private const val TAIL = 15 // blocks: what the jitter buffer still holds
private const val DRAIN_STEPS = 15 // of 10 ms: what the encoder still holds
private const val NO_CODEC = "Voice messages do not work on this phone."

/** [contact] is empty without a recording, [message] when nothing plays. */
data class VoiceState(
    val contact: String = "",
    /** The microphone is open; false for a recording that ended by itself and can still be sent. */
    val recording: Boolean = false, val ms: Long = 0, val level: Int = 0,
    val message: String = "", val playedMs: Long = 0
)

/**
 * Voice messages, as gd_chat_voice.c: one is recorded or one plays, and only while the app is on screen. The content is
 * packets of [16-bit length][Opus], 20 ms each. Every function is safe from any thread; [finish] and [play] use files.
 */
class ChatVoice(
    private val chat: ChatService, private val audio: WalkieAudio,
    /** A new one each time: a message that breaks it breaks no other. */
    private val newCodec: () -> WalkieCodec,
    private val walkie: () -> WalkieState = { WalkieState() }
) {
    private class Recording(val contact: String, val codec: WalkieCodec) {
        val data = ByteArrayOutputStream()
        var packets = 0
        var blocks = 0
        var began = 0L
        var open = true
        val full: Boolean get() = packets >= VOICE_PACKETS_MAX || data.size() + 2 + PACKET_MAX > CHAT_SMALL
    }

    private class Playing(val message: String, val data: ByteArray, val codec: WalkieCodec) {
        var at = 0
        var seq = 0
        var tail = TAIL
    }

    private val timer = ScheduledThreadPoolExecutor(1) { Thread(it, "chat-voice").apply { isDaemon = true } }.apply {
        setKeepAliveTime(10, TimeUnit.SECONDS)
        allowCoreThreadTimeOut(true)
        removeOnCancelPolicy = true
    }
    private var ticking: ScheduledFuture<*>? = null
    private var tickAt = 0L // microseconds
    private var toldAt = 0L
    private var onScreen = false
    private var recording: Recording? = null
    private var playing: Playing? = null
    private val now = MutableStateFlow(VoiceState())
    val state: StateFlow<VoiceState> = now.asStateFlow()

    /** Whether this phone can record and play voice messages at all. */
    val canRecord: Boolean by lazy { newCodec().available }

    private fun clock() = System.nanoTime() / 1_000_000

    /* ---- all that follows until the owner: with the lock held ---- */

    private fun publish() {
        val r = recording
        val p = playing
        now.value = VoiceState(
            r?.contact.orEmpty(), r?.open == true, (r?.packets ?: 0) * PACKET_MS, if (r?.open == true) audio.level() else 0,
            p?.message.orEmpty(), (p?.seq ?: 0) * PACKET_MS
        )
    }

    private fun keep(r: Recording, made: List<Pair<Int, ByteArray>>) = made.forEach { (_, packet) ->
        if (packet.size !in 1..PACKET_MAX || r.full) return@forEach
        r.data.write(packet.size shr 8)
        r.data.write(packet.size and 0xFF)
        r.data.write(packet)
        r.packets++
    }

    /** What was recorded so far, while there is room. */
    private fun drain(r: Recording) {
        while (!r.full) keep(r, r.codec.encode(r.blocks and 0xFFFF, audio.captured() ?: break).also { r.blocks++ })
        keep(r, r.codec.encode(0, ShortArray(0))) // what was not ready before
    }

    /** The microphone closes; what was recorded stays. With [wait] also the last blocks, which the encoder gives late. */
    private fun closeMic(r: Recording, wait: Boolean = false) {
        if (!r.open) return
        drain(r)
        r.open = false
        audio.record(false)
        for (i in 1..DRAIN_STEPS) {
            if (!wait || r.packets >= r.blocks || r.full || !r.codec.available) break
            Thread.sleep(10)
            keep(r, r.codec.encode(0, ShortArray(0)))
        }
        r.codec.close()
    }

    private fun forgetRecording() {
        val r = recording ?: return
        recording = null
        if (r.open) audio.record(false)
        r.codec.close()
    }

    private fun forgetPlaying() {
        val p = playing ?: return
        playing = null
        audio.listen(false)
        p.codec.close()
    }

    /** The next block to the speaker; false when all was heard. */
    private fun playStep(p: Playing, time: Long): Boolean {
        fun hear(blocks: List<Pair<Int, ShortArray>>) = blocks.forEach { (seq, block) -> audio.hear(seq, block, time) }
        while (p.at + 2 <= p.data.size) {
            val size = (p.data[p.at].toInt() and 0xFF shl 8) or (p.data[p.at + 1].toInt() and 0xFF)
            val from = p.at + 2
            if (size > p.data.size - from) {
                p.at = p.data.size // cut short
                break
            }
            p.at = from + size
            if (size !in 1..PACKET_MAX) continue
            hear(p.codec.decode(p.seq++ and 0xFFFF, p.data.copyOfRange(from, from + size)))
            p.tail = TAIL
            break
        }
        hear(p.codec.decode(0, ByteArray(0)))
        audio.play(time)
        return p.codec.available && (p.at + 2 <= p.data.size || p.tail-- > 0)
    }

    private fun wake() {
        if (ticking != null) return
        tickAt = System.nanoTime() / 1000
        plan()
    }

    private fun plan() {
        tickAt = walkieNextTick(tickAt, System.nanoTime() / 1000)
        ticking = timer.schedule(::tick, tickAt * 1000 - System.nanoTime(), TimeUnit.NANOSECONDS)
    }

    @Synchronized
    private fun tick() {
        try {
            val time = clock()
            var changed = time - toldAt >= LEVEL_MS
            val call = audio.inCall()
            recording?.takeIf { it.open }?.let { r ->
                drain(r)
                if (r.full || call || !r.codec.available || time - r.began >= VOICE_PACKETS_MAX * PACKET_MS) {
                    closeMic(r) // it stays ready to be sent
                    changed = true
                }
            }
            playing?.let { p ->
                val waits = walkie().channel.let { it != null && it.floor != 0 } // a talk comes first
                if (call || !waits && !playStep(p, time)) {
                    forgetPlaying()
                    changed = true
                }
            }
            if (changed) {
                toldAt = time
                publish()
            }
        } catch (e: Exception) { // without a clock the microphone must not stay open
            forgetRecording()
            forgetPlaying()
            publish()
            AppLog.e("Chat", "A voice message failed: ${e.javaClass.simpleName}")
        } finally {
            if (recording?.open == true || playing != null) plan() else ticking = null
        }
    }

    /* ---- the owner ---- */

    /** Starts a voice message to [contact]. Returns what is wrong, or null. The screen asks for the permission before. */
    fun record(contact: String): String? {
        chat.voiceProblem(contact)?.let { return it } // before the lock: it takes the chat's
        return synchronized(this) { open(contact).also { publish() } }
    }

    private fun open(contact: String): String? {
        recording?.let { return if (it.contact == contact) null else "Another voice message is being recorded." }
        if (!canRecord) return NO_CODEC
        if (!onScreen) return "Open Lightsout to talk."
        if (audio.inCall()) return "Not during a call."
        if (walkie().channel?.talking == true) return "The walkie-talkie is using the microphone."
        when (audio.mic()) {
            WalkieMic.ASK -> return "The microphone is not allowed."
            WalkieMic.NONE -> return "No microphone is available."
            WalkieMic.READY -> Unit
        }
        forgetPlaying()
        if (!audio.record(true)) return "No microphone is available."
        recording = Recording(contact, newCodec()).also { it.began = clock() }
        wake()
        return null
    }

    /** Ends the recording and sends it, or throws it away, as one under half a second. Returns what is wrong, or null. */
    fun finish(send: Boolean): String? {
        val r = synchronized(this) {
            val r = recording ?: return null
            if (send) closeMic(r, wait = true)
            forgetRecording()
            publish()
            r
        }
        if (!send || r.packets < PACKETS_MIN) return null
        return chat.sendVoice(r.contact, r.data.toByteArray(), r.packets * PACKET_MS)
    }

    /** Plays a voice message from its beginning, instead of the one that plays. Returns what is wrong, or null. */
    fun play(message: ChatMessage): String? {
        val file = message.file?.takeIf { message.kind == ChatKind.VOICE }?.let { chat.files.media.file(it.sha) }
        val data = file?.takeIf { it.length() <= CHAT_SMALL }?.let { runCatching { it.readBytes() }.getOrNull() }
            ?: return "This file is not here."
        synchronized(this) {
            if (!canRecord) return NO_CODEC
            if (!onScreen) return "Open Lightsout to listen."
            if (audio.inCall()) return "Not during a call."
            if (recording?.open == true) return "A voice message is being recorded."
            forgetPlaying()
            playing = Playing(message.id, data, newCodec())
            audio.listen(true)
            audio.focus(true)
            wake()
            publish()
        }
        return null
    }

    /** Ends what plays; with [message] only that one, as when it is removed. */
    @Synchronized
    fun stop(message: String = "") {
        if (message.isNotEmpty() && playing?.message != message) return
        forgetPlaying()
        publish()
    }

    /** Whether the app is on screen; without it the microphone and the speaker close. What was recorded stays. */
    @Synchronized
    fun screen(shown: Boolean) {
        onScreen = shown
        if (shown || recording?.open != true && playing == null) return
        recording?.let { closeMic(it) }
        forgetPlaying()
        publish()
    }
}
