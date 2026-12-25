package com.ghostdesk.android.walkie

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.media.AudioAttributes
import android.media.AudioDeviceInfo
import android.media.AudioFocusRequest
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.media.audiofx.AcousticEchoCanceler
import android.media.audiofx.AudioEffect
import android.media.audiofx.NoiseSuppressor
import android.os.Build
import com.ghostdesk.android.data.AppLog
import kotlin.concurrent.thread
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.sin

const val WALKIE_RATE = 16_000
const val WALKIE_FRAMES = 320 // 20 ms

private const val CAPTURE_BLOCKS = 10
private const val AMPLITUDE = 32767 / 5 // 20 %

enum class WalkieTone { GO, OVER, REFUSED }

/** [ASK]: the permission is missing. [NONE]: there is no microphone. */
enum class WalkieMic { READY, ASK, NONE }

/** Recording, playing and tones. Voice is never stored. Called by one thread at a time. */
interface WalkieAudio {
    /** A phone call, or another app's call, is on. */
    fun inCall(): Boolean
    fun mic(): WalkieMic

    /** Opens or closes the microphone. False when it cannot be opened. */
    fun record(on: Boolean): Boolean

    /** The next recorded block, if one waits. */
    fun captured(): ShortArray?

    /** Opens or closes the playing stream. */
    fun listen(on: Boolean)

    /** Held while somebody talks. */
    fun focus(on: Boolean)

    /** Forgets what waits to be played: another one speaks now. */
    fun fresh()
    fun hear(seq: Int, block: ShortArray, now: Long)

    /** Heard only while listening. */
    fun tone(tone: WalkieTone)

    /** Call every 20 ms. */
    fun play(now: Long)

    /** 0 to 100: of the microphone while it records, else of what is played. */
    fun level(): Int
}

private fun peak(block: ShortArray) = block.maxOf { abs(it.toInt()) }.coerceAtMost(32767) * 100 / 32767

/** The two short tones and the one before them, as on Linux. */
internal fun walkieTone(tone: WalkieTone): ShortArray {
    fun beep(hz: Int, ms: Int) = ShortArray(WALKIE_RATE * ms / 1000) {
        (AMPLITUDE * sin(2 * PI * hz * it / WALKIE_RATE)).toInt().toShort()
    }
    return when (tone) {
        WalkieTone.GO -> beep(1200, 60) + beep(0, 40) + beep(1200, 60)
        WalkieTone.OVER -> beep(800, 100)
        WalkieTone.REFUSED -> beep(300, 200)
    }
}

class AndroidWalkieSound(context: Context) : WalkieAudio {
    private val app = context.applicationContext
    private val manager = app.getSystemService(AudioManager::class.java)

    private var recorder: AudioRecord? = null
    private var reader: Thread? = null
    private val effects = mutableListOf<AudioEffect>()

    /** Guards itself and [recordedLevel]; the only lock the reading thread takes. */
    private val blocks = ArrayDeque<ShortArray>()
    private var recordedLevel = 0

    private var track: AudioTrack? = null
    private var jitter = JitterBuffer(WALKIE_FRAMES)
    private var tone = ShortArray(0)
    private var toneAt = 0
    private var playedLevel = 0
    private var focused: AudioFocusRequest? = null

    private val voice = AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_VOICE_COMMUNICATION)
        .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()

    /** This app never sets the mode, so a call mode is another's. */
    override fun inCall(): Boolean =
        manager?.mode.let { it == AudioManager.MODE_IN_CALL || it == AudioManager.MODE_IN_COMMUNICATION }

    override fun mic(): WalkieMic = when {
        !app.packageManager.hasSystemFeature(PackageManager.FEATURE_MICROPHONE) -> WalkieMic.NONE
        app.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED -> WalkieMic.ASK
        else -> WalkieMic.READY
    }

    override fun record(on: Boolean): Boolean {
        if (!on) return true.also { stopRecording() }
        if (recorder != null) return true
        return try {
            startRecording()
        } catch (e: Exception) {
            AppLog.w("Walkie", "The microphone cannot be opened: ${e.javaClass.simpleName}")
            stopRecording()
            false
        }
    }

    @SuppressLint("MissingPermission") // mic() was asked first, and a refusal is caught
    private fun startRecording(): Boolean {
        val least = AudioRecord.getMinBufferSize(WALKIE_RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT)
        val next = AudioRecord(
            MediaRecorder.AudioSource.VOICE_COMMUNICATION, WALKIE_RATE, AudioFormat.CHANNEL_IN_MONO,
            AudioFormat.ENCODING_PCM_16BIT, maxOf(least, WALKIE_FRAMES * 8)
        )
        recorder = next
        if (next.state != AudioRecord.STATE_INITIALIZED) return false.also { stopRecording() }
        if (AcousticEchoCanceler.isAvailable()) AcousticEchoCanceler.create(next.audioSessionId)?.let(effects::add)
        if (NoiseSuppressor.isAvailable()) NoiseSuppressor.create(next.audioSessionId)?.let(effects::add)
        effects.forEach { it.enabled = true }
        next.startRecording()
        if (next.recordingState != AudioRecord.RECORDSTATE_RECORDING) return false.also { stopRecording() }
        reader = thread(name = "walkie-mic", isDaemon = true) { read(next) }
        return true
    }

    private fun read(from: AudioRecord) {
        while (true) {
            val block = ShortArray(WALKIE_FRAMES)
            var at = 0
            while (at < block.size) {
                val got = from.read(block, at, block.size - at)
                if (got <= 0) return // stopped
                at += got
            }
            synchronized(blocks) {
                if (blocks.size == CAPTURE_BLOCKS) blocks.removeFirst()
                blocks.addLast(block)
                recordedLevel = peak(block)
            }
        }
    }

    private fun stopRecording() {
        val old = recorder ?: return
        recorder = null
        runCatching { old.stop() } // ends the read
        runCatching { reader?.join(500) }
        reader = null
        effects.forEach { it.release() }
        effects.clear()
        old.release()
        synchronized(blocks) {
            blocks.forEach { it.fill(0) } // no voice stays behind
            blocks.clear()
            recordedLevel = 0
        }
    }

    override fun captured(): ShortArray? = synchronized(blocks) { blocks.removeFirstOrNull() }

    override fun listen(on: Boolean) {
        fresh()
        if (on && track == null) {
            track = try {
                open()
            } catch (e: Exception) {
                AppLog.w("Walkie", "Sound cannot be played: ${e.javaClass.simpleName}")
                null
            }
        } else if (!on) {
            track?.release()
            track = null
            tone = ShortArray(0)
            toneAt = 0
            focus(false)
        }
    }

    private fun open(): AudioTrack {
        val format = AudioFormat.Builder().setSampleRate(WALKIE_RATE).setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
            .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build()
        val least = AudioTrack.getMinBufferSize(WALKIE_RATE, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT)
        val next = AudioTrack.Builder().setAudioAttributes(voice).setAudioFormat(format)
            .setBufferSizeInBytes(maxOf(least, WALKIE_FRAMES * 10)).setTransferMode(AudioTrack.MODE_STREAM).build()
        // Or the newest Android waits for a full buffer before a short tone is heard.
        if (Build.VERSION.SDK_INT >= 31) next.setStartThresholdInFrames(WALKIE_FRAMES)
        next.play()
        return next
    }

    /** A connected headset, or else the loudspeaker: voice would go to the earpiece by itself. */
    private fun route(to: AudioTrack) {
        val outputs = manager?.getDevices(AudioManager.GET_DEVICES_OUTPUTS) ?: return
        val headsets = setOf(
            AudioDeviceInfo.TYPE_WIRED_HEADSET, AudioDeviceInfo.TYPE_WIRED_HEADPHONES, AudioDeviceInfo.TYPE_USB_HEADSET,
            AudioDeviceInfo.TYPE_BLUETOOTH_SCO, AudioDeviceInfo.TYPE_BLUETOOTH_A2DP, AudioDeviceInfo.TYPE_BLE_HEADSET
        )
        val device = outputs.firstOrNull { it.type in headsets }
            ?: outputs.firstOrNull { it.type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER }
        to.preferredDevice = device
    }

    override fun focus(on: Boolean) {
        if (on == (focused != null)) return
        if (on) {
            val request = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK)
                .setAudioAttributes(voice).build()
            manager?.requestAudioFocus(request)
            focused = request
            track?.let(::route)
        } else {
            focused?.let { manager?.abandonAudioFocusRequest(it) }
            focused = null
        }
    }

    override fun fresh() {
        jitter = JitterBuffer(WALKIE_FRAMES)
        playedLevel = 0
    }

    override fun hear(seq: Int, block: ShortArray, now: Long) {
        if (track != null) jitter.push(seq, block, now)
    }

    override fun tone(tone: WalkieTone) {
        val out = track ?: return
        route(out)
        this.tone = walkieTone(tone)
        toneAt = 0
    }

    override fun play(now: Long) {
        val out = track ?: return
        val block = ShortArray(WALKIE_FRAMES)
        var any = jitter.pull(block, now)
        playedLevel = if (any) peak(block) else 0
        var i = 0
        while (i < block.size && toneAt < tone.size) {
            block[i] = (block[i] + tone[toneAt++]).coerceIn(-32768, 32767).toShort()
            i++
            any = true
        }
        if (any) out.write(block, 0, block.size, AudioTrack.WRITE_NON_BLOCKING)
    }

    override fun level(): Int = if (recorder != null) synchronized(blocks) { recordedLevel } else playedLevel
}
