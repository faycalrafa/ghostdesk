package com.ghostdesk.android.walkie

import android.media.MediaCodec
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Build
import com.ghostdesk.android.data.AppLog
import java.nio.ByteBuffer
import java.nio.ByteOrder

private const val OPUS = "audio/opus"
private const val BITRATE = 24_000
private const val BLOCK_US = 20_000L
private const val WAITING_MAX = 10 // blocks the codec has not taken yet

/**
 * Opus for the walkie-talkie, as gd_voice.c. A call may return nothing or several: the codec answers later, with
 * the numbers of the blocks. An empty block or packet only asks for what is ready. One thread at a time.
 */
interface WalkieCodec {
    /** False without an encoder, and after a failure until the app starts again. */
    val available: Boolean
    fun encode(seq: Int, block: ShortArray): List<Pair<Int, ByteArray>>
    fun decode(seq: Int, data: ByteArray): List<Pair<Int, ShortArray>>

    /** Forgets what is inside: another one speaks now. */
    fun fresh()
    fun close()
}

/** The identification header the decoder wants: version 1, mono, no pre-skip, 16 kHz, no gain, family 0. */
internal fun opusHead(): ByteArray = ByteBuffer.allocate(19).order(ByteOrder.LITTLE_ENDIAN)
    .put("OpusHead".toByteArray(Charsets.US_ASCII)).put(1).put(1).putShort(0).putInt(WALKIE_RATE)
    .putShort(0).put(0).array()

/** Mixes to mono and takes the mean of every [step] samples: three, from 48 kHz. */
internal fun third(samples: ShortArray, channels: Int, step: Int = 3): ShortArray {
    val width = channels * step
    return ShortArray(samples.size / width) { i ->
        var sum = 0
        for (k in 0 until width) sum += samples[i * width + k]
        (sum / width).toShort()
    }
}

/** One `MediaCodec`, never waited for. */
private class Stream(val codec: MediaCodec) {
    private val waiting = ArrayDeque<Pair<Int, ByteArray>>()
    private val info = MediaCodec.BufferInfo()

    /** Gives [data] (none when empty) and hands every ready output to [out] with the number of its time. */
    fun run(seq: Int, data: ByteArray, out: (Int, ByteBuffer) -> Unit) {
        if (data.isNotEmpty()) {
            if (waiting.size == WAITING_MAX) waiting.removeFirst()
            waiting.addLast(seq to data)
        }
        while (waiting.isNotEmpty()) {
            val at = codec.dequeueInputBuffer(0)
            if (at < 0) break
            val (number, bytes) = waiting.removeFirst()
            codec.getInputBuffer(at)!!.apply { clear() }.put(bytes)
            codec.queueInputBuffer(at, 0, bytes.size, number * BLOCK_US, 0)
        }
        while (true) {
            val at = codec.dequeueOutputBuffer(info, 0)
            if (at == MediaCodec.INFO_TRY_AGAIN_LATER) return
            if (at < 0) continue // the format is read with each buffer
            if (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG == 0 && info.size > 0) {
                val buffer = codec.getOutputBuffer(at)!!
                buffer.limit(info.offset + info.size).position(info.offset)
                val number = Math.floorDiv(info.presentationTimeUs + BLOCK_US / 2, BLOCK_US).toInt() and 0xFFFF
                out(number, buffer)
                lastFormat = codec.getOutputFormat(at)
            }
            codec.releaseOutputBuffer(at, false)
        }
    }

    var lastFormat: MediaFormat? = null

    fun flush() {
        waiting.clear()
        codec.flush()
    }
}

class AndroidWalkieCodec : WalkieCodec {
    private var broken = false
    private var encoder: Stream? = null
    private var decoder: Stream? = null
    private var part = ShortArray(WALKIE_FRAMES) // a decoded block that is not full yet
    private var filled = 0
    private var number = 0

    private val offered by lazy {
        Build.VERSION.SDK_INT >= 29 && runCatching {
            MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.any { info ->
                info.isEncoder && info.supportedTypes.any { it.equals(OPUS, ignoreCase = true) }
            }
        }.getOrDefault(false)
    }

    override val available: Boolean get() = !broken && offered

    override fun encode(seq: Int, block: ShortArray): List<Pair<Int, ByteArray>> = guarded {
        val data = ByteBuffer.allocate(2 * block.size).order(ByteOrder.LITTLE_ENDIAN)
            .apply { asShortBuffer().put(block) }.array()
        val stream = encoder ?: if (data.isEmpty()) return@guarded emptyList() else newEncoder().also { encoder = it }
        buildList {
            stream.run(seq, data) { n, buffer -> add(n to ByteArray(buffer.remaining()).also { buffer.get(it) }) }
        }
    }

    override fun decode(seq: Int, data: ByteArray): List<Pair<Int, ShortArray>> = guarded {
        val stream = decoder ?: if (data.isEmpty()) return@guarded emptyList() else newDecoder().also { decoder = it }
        val ready = mutableListOf<Pair<Int, ByteArray>>()
        stream.run(seq, data) { n, buffer -> ready.add(n to ByteArray(buffer.remaining()).also { buffer.get(it) }) }
        if (ready.isEmpty()) return@guarded emptyList()
        val format = stream.lastFormat!!
        val rate = format.getInteger(MediaFormat.KEY_SAMPLE_RATE)
        val channels = format.getInteger(MediaFormat.KEY_CHANNEL_COUNT)
        check(rate >= WALKIE_RATE && rate % WALKIE_RATE == 0 && channels > 0)
        buildList {
            for ((n, bytes) in ready) {
                val samples = ShortArray(bytes.size / 2)
                ByteBuffer.wrap(bytes).order(ByteOrder.nativeOrder()).asShortBuffer().get(samples)
                if (filled == 0) number = n
                for (sample in third(samples, channels, rate / WALKIE_RATE)) {
                    part[filled++] = sample
                    if (filled < WALKIE_FRAMES) continue
                    add(number to part)
                    number = number + 1 and 0xFFFF
                    part = ShortArray(WALKIE_FRAMES)
                    filled = 0
                }
            }
        }
    }

    private fun newEncoder(): Stream {
        val format = MediaFormat.createAudioFormat(OPUS, WALKIE_RATE, 1).apply {
            setInteger(MediaFormat.KEY_BIT_RATE, BITRATE)
            setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 2 * WALKIE_FRAMES)
        }
        return start(MediaCodec.createEncoderByType(OPUS), format, MediaCodec.CONFIGURE_FLAG_ENCODE)
    }

    private fun newDecoder(): Stream {
        fun eight(value: Long) = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putLong(0, value)
        val format = MediaFormat.createAudioFormat(OPUS, WALKIE_RATE, 1).apply {
            setByteBuffer("csd-0", ByteBuffer.wrap(opusHead()))
            setByteBuffer("csd-1", eight(0)) // codec delay, ns
            setByteBuffer("csd-2", eight(80_000_000)) // seek pre-roll, ns
        }
        return start(MediaCodec.createDecoderByType(OPUS), format, 0)
    }

    private fun start(codec: MediaCodec, format: MediaFormat, flags: Int): Stream = try {
        codec.configure(format, null, null, flags)
        codec.start()
        Stream(codec)
    } catch (e: Exception) {
        codec.release()
        throw e
    }

    private fun <T> guarded(work: () -> List<T>): List<T> {
        if (!available) return emptyList()
        return try {
            work()
        } catch (e: Exception) {
            fail(e)
            emptyList()
        }
    }

    private fun fail(e: Exception) {
        broken = true
        close()
        AppLog.w("Walkie", "Opus failed: ${e.javaClass.simpleName}")
    }

    override fun fresh() {
        filled = 0
        try {
            encoder?.flush()
            decoder?.flush()
        } catch (e: Exception) {
            fail(e)
        }
    }

    override fun close() {
        listOfNotNull(encoder, decoder).forEach { runCatching { it.codec.release() } }
        encoder = null
        decoder = null
        filled = 0
    }
}
