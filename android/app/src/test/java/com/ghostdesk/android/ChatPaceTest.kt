package com.ghostdesk.android

import com.ghostdesk.android.chat.ChatPace
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** Pace control (R20) over simulated links, as test_chat_pace.c. */
class ChatPaceTest {
    private data class Receipt(val end: Long, val arriveMs: Long)

    private fun simRun(pace: ChatPace, rateBps: Long, rttMs: Long, endMs: Long, initDelayMs: Long = 0L) {
        val q = ArrayDeque<Receipt>()
        var freeUs = initDelayMs * 1_000L
        for (now in 0L..endMs) {
            while (q.isNotEmpty() && q.first().arriveMs <= now) {
                pace.got(q.removeFirst().end, now)
            }
            while (now < endMs && pace.room() >= pace.packet()) {
                val pkt = pace.packet()
                pace.sent(pkt, now)
                val nowUs = now * 1_000L
                val startUs = maxOf(freeUs, nowUs)
                val serUs = (pkt.toLong() * 1_000_000L + rateBps - 1L) / rateBps
                freeUs = startUs + serUs
                val arriveMs = (freeUs + 999L) / 1_000L + rttMs
                q.addLast(Receipt(pace.sent, arriveMs))
            }
        }
    }

    @Test
    fun slowLinkBoundsInFlightAndUsesSmallPackets() {
        val p = ChatPace(0L)
        simRun(p, 32_000L, 80L, 20_000L)
        val pkt = p.packet()
        val inFlight = p.sent - p.acked
        assertEquals(4_096, pkt)
        // R20 clamps window >= 16 KiB (16384), so with a 4 KiB packet in-flight reaches 12 KiB + pkt.
        assertTrue("inFlight=$inFlight pkt=$pkt", inFlight <= (12 shl 10) + pkt)
    }

    @Test
    fun fastLinkGrowsWindow() {
        val p = ChatPace(0L)
        simRun(p, 70_000_000L, 1L, 1_000L)
        assertTrue(
            "window=${p.window} rate=${p.rate}",
            p.window >= 4_194_304 || p.window >= (p.rate * 0.2).toInt()
        )
    }

    @Test
    fun wan2mSurvivesInitialDelay() {
        val p = ChatPace(0L)
        simRun(p, 250_000L, 80L, 10_000L, initDelayMs = 400L)
        assertTrue("window=${p.window}", p.window >= 32_768)
        assertTrue("rate=${p.rate}", p.rate >= 180_000.0)
    }

    @Test
    fun badReceiptsAreIgnoredAndFirstStepStartsOnReceipt() {
        val p = ChatPace(1_000L)
        assertEquals(65_536, p.room())
        assertEquals(16_384, p.packet())
        p.sent(4_096, 100L)
        p.got(5_097L, 200L)
        p.got(Long.MAX_VALUE, 200L)
        p.got(1_000L, 200L)
        p.got(999L, 200L)
        assertEquals(1_000L, p.acked)
        assertEquals(-1L, p.lowMs)
        assertEquals(0.0, p.rate, 0.0)
        assertEquals(65_536, p.window)
        p.got(5_096L, 200L)
        assertEquals(5_096L, p.acked)
        assertEquals(100L, p.lowMs)
        assertEquals(0.0, p.rate, 0.0)
        assertEquals(65_536, p.window)
        p.sent(4_096, 200L)
        p.got(9_192L, 350L)
        assertTrue(p.rate > 0.0)
    }
}
