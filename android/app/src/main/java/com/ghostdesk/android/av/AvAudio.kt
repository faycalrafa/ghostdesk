package com.ghostdesk.android.av

import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraManager
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioPlaybackCaptureConfiguration
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.media.projection.MediaProjection
import android.os.BatteryManager
import android.os.Handler
import android.os.Looper
import android.os.Process
import androidx.annotation.RequiresApi
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.walkie.JitterBuffer
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

private const val STEREO = 2 * AV_FRAMES

interface AvPlayer : AutoCloseable {
    /** [block] is 20 ms of stereo. */
    fun hear(seq: Int, block: ShortArray)
    fun volume(level: Int)
}

/** The sound of this phone, after Android has allowed it once. */
interface AvCapture {
    /** [send] gets 20 ms of stereo. */
    fun start(send: (ShortArray) -> Unit): Boolean
    fun stop()
}

/** The hardware of this phone. */
interface AvDevices {
    /** "mic", "camera", "front" or "torch". */
    fun has(what: String): Boolean
    fun speaker(): AvPlayer?
    fun microphone(send: (ShortArray) -> Unit): AutoCloseable?
    fun camera(
        size: AvSize, front: Boolean, torch: Boolean, send: (ByteArray, Int, Int) -> Unit, failed: () -> Unit
    ): AvLens?

    /** Of the battery, in tenths of a degree. */
    fun temperature(): Int
    fun muteHere(on: Boolean)
}

/** What another device plays here, as media. */
private class AvSpeaker(private val track: AudioTrack) : AvPlayer {
    private val jitter = JitterBuffer(STEREO)
    private val clock = ScheduledThreadPoolExecutor(1) { Thread(it, "av-play").apply { isDaemon = true } }
    private var closed = false

    init {
        clock.scheduleAtFixedRate(::play, 20, 20, TimeUnit.MILLISECONDS)
    }

    private fun now() = System.nanoTime() / 1_000_000

    @Synchronized
    override fun hear(seq: Int, block: ShortArray) = jitter.push(seq, block, now())

    @Synchronized
    override fun volume(level: Int) {
        if (!closed) track.setVolume(level / 100f)
    }

    @Synchronized
    private fun play() {
        if (closed) return
        val block = ShortArray(STEREO)
        if (jitter.pull(block, now())) track.write(block, 0, block.size, AudioTrack.WRITE_NON_BLOCKING)
    }

    @Synchronized
    override fun close() {
        if (closed) return
        closed = true
        clock.shutdown()
        track.release()
    }
}

/** Reads blocks of 20 ms from [from] until it stops. Nothing is stored. */
private class AvReader(private val from: AudioRecord, block: Int, send: (ShortArray) -> Unit) : AutoCloseable {
    private val reader = thread(name = "av-record", isDaemon = true) {
        val samples = ShortArray(block)
        var at = 0
        while (true) {
            val got = from.read(samples, at, block - at)
            if (got <= 0) break // stopped
            at += got
            if (at < block) continue
            at = 0
            send(samples)
        }
    }

    override fun close() {
        runCatching { from.stop() } // ends the read
        runCatching { reader.join(500) }
        from.release()
    }
}

private fun recording(from: AudioRecord, block: Int, send: (ShortArray) -> Unit): AvReader? {
    if (from.state == AudioRecord.STATE_INITIALIZED) {
        from.startRecording()
        if (from.recordingState == AudioRecord.RECORDSTATE_RECORDING) return AvReader(from, block, send)
    }
    from.release()
    return null
}

private fun format(channels: Int) = AudioFormat.Builder().setSampleRate(AV_RATE).setChannelMask(channels)
    .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build()

/** The sound other apps of this phone play, never our own: that would come back. */
@RequiresApi(29)
class AndroidAvCapture(private val projection: MediaProjection, private val gone: () -> Unit) : AvCapture {
    private var reader: AutoCloseable? = null
    private var stopped = false
    private val ended = object : MediaProjection.Callback() {
        override fun onStop() = gone()
    }

    init {
        projection.registerCallback(ended, Handler(Looper.getMainLooper()))
    }

    @SuppressLint("MissingPermission") // asked for before Android's own question, and a refusal is caught
    override fun start(send: (ShortArray) -> Unit): Boolean = try {
        val config = AudioPlaybackCaptureConfiguration.Builder(projection)
            .addMatchingUsage(AudioAttributes.USAGE_MEDIA)
            .addMatchingUsage(AudioAttributes.USAGE_GAME)
            .addMatchingUsage(AudioAttributes.USAGE_UNKNOWN)
            .excludeUid(Process.myUid())
            .build()
        val record = AudioRecord.Builder().setAudioFormat(format(AudioFormat.CHANNEL_IN_STEREO))
            .setAudioPlaybackCaptureConfig(config).setBufferSizeInBytes(STEREO * 8).build()
        reader = recording(record, STEREO, send)
        reader != null
    } catch (e: Exception) {
        AppLog.w("Av", "The sound of this phone cannot be read: ${e.javaClass.simpleName}")
        false
    }

    @Synchronized
    override fun stop() {
        if (stopped) return
        stopped = true
        reader?.close()
        reader = null
        runCatching { projection.unregisterCallback(ended) }
        runCatching { projection.stop() }
    }
}

class AndroidAvDevices(context: Context) : AvDevices {
    private val app = context.applicationContext
    private val audio = app.getSystemService(AudioManager::class.java)

    /** Whether the media stream was silent before we silenced it. */
    private var wasMuted = false

    override fun has(what: String): Boolean = app.packageManager.run {
        when (what) {
            "mic" -> hasSystemFeature(PackageManager.FEATURE_MICROPHONE)
            "camera" -> hasSystemFeature(PackageManager.FEATURE_CAMERA_ANY)
            "front" -> hasSystemFeature(PackageManager.FEATURE_CAMERA_FRONT)
            "torch" -> hasSystemFeature(PackageManager.FEATURE_CAMERA_FLASH)
            else -> false
        }
    }

    override fun speaker(): AvPlayer? = try {
        val least = AudioTrack.getMinBufferSize(AV_RATE, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT)
        val track = AudioTrack.Builder()
            .setAudioAttributes(
                AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build()
            )
            .setAudioFormat(format(AudioFormat.CHANNEL_OUT_STEREO))
            .setBufferSizeInBytes(maxOf(least, STEREO * 10))
            .setTransferMode(AudioTrack.MODE_STREAM).build()
        track.play()
        AvSpeaker(track)
    } catch (e: Exception) {
        AppLog.w("Av", "Sound cannot be played: ${e.javaClass.simpleName}")
        null
    }

    @SuppressLint("MissingPermission") // ConsentActivity asked first, and a refusal is caught
    override fun microphone(send: (ShortArray) -> Unit): AutoCloseable? = try {
        val least = AudioRecord.getMinBufferSize(AV_RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT)
        val record = AudioRecord(
            MediaRecorder.AudioSource.MIC, AV_RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT,
            maxOf(least, AV_FRAMES * 8)
        )
        recording(record, AV_FRAMES, send)
    } catch (e: Exception) {
        AppLog.w("Av", "The microphone cannot be opened: ${e.javaClass.simpleName}")
        null
    }

    override fun camera(
        size: AvSize, front: Boolean, torch: Boolean, send: (ByteArray, Int, Int) -> Unit, failed: () -> Unit
    ): AvLens? = try {
        // A television may only have a front camera: the lens then takes the one there is.
        app.getSystemService(CameraManager::class.java).cameraIdList
            .takeIf { it.isNotEmpty() }?.let { AvCamera(app, size, front || !hasBack(it), torch, send, failed) }
    } catch (e: Exception) {
        AppLog.w("Av", "The camera cannot be opened: ${e.javaClass.simpleName}")
        null
    }

    private fun hasBack(ids: Array<String>): Boolean {
        val manager = app.getSystemService(CameraManager::class.java)
        return ids.any {
            manager.getCameraCharacteristics(it).get(CameraCharacteristics.LENS_FACING) ==
                CameraCharacteristics.LENS_FACING_BACK
        }
    }

    override fun temperature(): Int = app.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        ?.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, 0) ?: 0

    @Synchronized
    override fun muteHere(on: Boolean) {
        val stream = AudioManager.STREAM_MUSIC
        try {
            if (on) {
                wasMuted = audio.isStreamMute(stream)
                audio.adjustStreamVolume(stream, AudioManager.ADJUST_MUTE, 0)
            } else if (!wasMuted) {
                audio.adjustStreamVolume(stream, AudioManager.ADJUST_UNMUTE, 0)
            }
        } catch (e: SecurityException) { // do not disturb
            AppLog.w("Av", "The volume cannot be changed: ${e.javaClass.simpleName}")
        }
    }
}
