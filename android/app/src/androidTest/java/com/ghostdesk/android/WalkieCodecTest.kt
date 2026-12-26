package com.ghostdesk.android

import com.ghostdesk.android.walkie.AndroidWalkieCodec
import com.ghostdesk.android.walkie.WALKIE_FRAMES
import com.ghostdesk.android.walkie.WALKIE_RATE
import kotlin.math.PI
import kotlin.math.sin
import kotlin.math.sqrt
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test

/** The real encoder and decoder, on a device. */
class WalkieCodecTest {
    private fun loudness(blocks: List<ShortArray>) =
        sqrt(blocks.sumOf { b -> b.sumOf { it.toDouble() * it } } / (blocks.size * WALKIE_FRAMES))

    @Test
    fun oneSecondOfToneThereAndBack() {
        val codec = AndroidWalkieCodec()
        assumeTrue(codec.available)
        val tone = List(50) { block ->
            ShortArray(WALKIE_FRAMES) {
                (8000 * sin(2 * PI * 440 * (block * WALKIE_FRAMES + it) / WALKIE_RATE)).toInt().toShort()
            }
        }
        val packets = mutableListOf<Pair<Int, ByteArray>>()
        for (i in 0 until 75) { // the last ones only ask for what is ready
            packets += codec.encode(i, tone.getOrNull(i) ?: ShortArray(0))
            Thread.sleep(20)
        }
        val back = mutableListOf<Pair<Int, ShortArray>>()
        for (i in 0 until packets.size + 25) {
            val (seq, data) = packets.getOrNull(i) ?: (0 to ByteArray(0))
            back += codec.decode(seq, data)
            Thread.sleep(20)
        }
        assertTrue(codec.available)
        codec.close()
        assertTrue("${packets.size} packets", packets.size >= 48)
        assertTrue(packets.all { it.second.size in 1..400 })
        assertTrue(packets.sumOf { it.second.size } / packets.size < 120)
        assertTrue("${back.size} blocks", back.size >= 45)
        assertTrue(loudness(back.drop(5).map { it.second }) >= loudness(tone) / 2)
    }
}
