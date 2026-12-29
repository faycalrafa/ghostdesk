package com.ghostdesk.android.chat

/* Pace control for large chat downloads (R20), as gd_chat_pace.c: pure math over caller-supplied millisecond times. */

internal const val CHAT_GOT = 0x71

private const val RING_SIZE = 64
private const val WINDOW_START = 65_536
private const val WINDOW_MIN = 16_384.0
private const val WINDOW_MAX = 4_194_304.0
private const val STEP_MS = 100L
private const val HEADROOM_MS = 200L

internal class ChatPace(from: Long = 0L) {
    var sent = from; private set
    var acked = from; private set
    var stepFrom = from; private set
    var stepMs = -1L; private set
    var lowMs = -1L; private set
    var rate = 0.0; private set
    var window = WINDOW_START; private set

    private val ringEnd = LongArray(RING_SIZE)
    private val ringMs = LongArray(RING_SIZE)
    private var at = 0

    fun sent(bytes: Int, now: Long) {
        if (bytes <= 0) return
        sent += bytes
        val slot = at % RING_SIZE
        ringEnd[slot] = sent
        ringMs[slot] = now
        at++
    }

    fun got(total: Long, now: Long) {
        if (total <= acked || total > sent) return
        acked = total
        val count = minOf(at, RING_SIZE)
        for (i in 0 until count) {
            val slot = (at - 1 - i) % RING_SIZE
            if (ringEnd[slot] <= total) {
                val rtt = maxOf(0L, now - ringMs[slot])
                if (lowMs < 0L || rtt < lowMs) lowMs = rtt
                break
            }
        }
        // Addendum 5c: initialize the first step on the first receipt, not at the first send.
        if (stepMs < 0L) { stepMs = now; stepFrom = total; return }
        val dt = now - stepMs
        if (dt >= STEP_MS) {
            val r = (total - stepFrom) * 1000.0 / dt
            rate = if (rate > 0.0) 0.7 * rate + 0.3 * r else r
            val low = if (lowMs < 0L) 0L else lowMs
            window = (rate * (low + HEADROOM_MS) / 1000.0).coerceIn(WINDOW_MIN, WINDOW_MAX).toInt()
            stepFrom = total
            stepMs = now
        }
    }

    fun room(): Int {
        val inFlight = if (sent > acked) sent - acked else 0L
        return if (inFlight >= window) 0 else (window - inFlight).toInt()
    }

    fun packet(): Int = when {
        rate == 0.0 -> 16_384
        rate < 32_768.0 -> 4_096
        rate < 1_048_576.0 -> 16_384
        else -> 65_536
    }
}
