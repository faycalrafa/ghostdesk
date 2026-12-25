package com.ghostdesk.android.walkie

private const val SLOTS = 32 // a power of two, so the wrap of the numbers keeps the places
private const val BLOCK_MS = 20
private const val MIN_BLOCKS = 60 / BLOCK_MS
private const val MAX_BLOCKS = 200 / BLOCK_MS
private const val SLACK_BLOCKS = 5 // more than this above the aim is thrown away
private const val TWO_GAPS_MS = 5_000L
private const val QUIET_MS = 10_000L
private const val IDLE_MS = 1_000L // nothing for this long: the next block starts afresh

/** Puts 20 ms blocks of sound back in order, as gd_jitter.c. Numbers are 16 bits and wrap. Not safe across threads. */
class JitterBuffer(private val block: Int) {
    private val data = Array(SLOTS) { ShortArray(block) }
    private val last = ShortArray(block)
    private val have = BooleanArray(SLOTS)
    private var queued = 0
    private var target = MIN_BLOCKS
    private var next = 0
    private var newest = 0
    private var started = false // next means something
    private var playing = false // false while filling
    private var played = false // a block was given since the start
    private var starved = false // ran dry while playing
    private var inGap = false
    private var canRepeat = false
    private var hadGap = false
    private var waitMs = 0L
    private var dryMs = 0L
    private var gapMs = 0L
    private var calmMs = 0L

    val delayMs: Int get() = target * BLOCK_MS

    /** The signed distance from [from] to [to]. */
    private fun distance(to: Int, from: Int) = (to - from).toShort().toInt()

    private fun gap(now: Long) {
        if (hadGap && now - gapMs <= TWO_GAPS_MS && target < MAX_BLOCKS) {
            target = MAX_BLOCKS
            playing = false // fill up to the new delay
            waitMs = now
        }
        hadGap = true
        gapMs = now
        calmMs = now
    }

    private fun forget(seq: Int) {
        if (have[seq % SLOTS]) queued--
        have[seq % SLOTS] = false
    }

    private fun advance() {
        next = next + 1 and 0xFFFF
    }

    /** Moves the play position forward to [seq], dropping what lies before. */
    private fun skipTo(seq: Int) {
        if ((seq - next and 0xFFFF) >= SLOTS) {
            have.fill(false)
            queued = 0
            next = seq
        }
        while (next != seq) {
            forget(next)
            advance()
        }
    }

    private fun restart(seq: Int) {
        have.fill(false)
        queued = 0
        next = seq
        newest = seq
        started = true
        playing = false
        played = false
        starved = false
        inGap = false
        canRepeat = false
    }

    fun push(number: Int, samples: ShortArray, now: Long) {
        val seq = number and 0xFFFF
        if (!started || starved && queued == 0 && now - dryMs >= IDLE_MS) restart(seq)
        var ahead = distance(seq, next)
        if (ahead < 0) {
            if (played || -ahead >= MIN_BLOCKS) return // late
            next = seq // overtaken before the first one was given
            ahead = 0
        }
        if (ahead >= SLOTS) {
            skipTo(seq - target + 1 and 0xFFFF)
            newest = seq
        }
        if (have[seq % SLOTS]) return // double
        if (queued == 0) {
            waitMs = now
            newest = seq
        }
        if (starved) {
            starved = false
            if (now - dryMs < IDLE_MS) gap(now) // it was only late, not the end
        }
        samples.copyInto(data[seq % SLOTS], 0, 0, block)
        have[seq % SLOTS] = true
        queued++
        if (distance(seq, newest) > 0) newest = seq
        if ((newest - next and 0xFFFF) + 1 > target + SLACK_BLOCKS) skipTo(newest - target + 1 and 0xFFFF)
    }

    /** The last block once more at half volume, then silence. */
    private fun fillHole(out: ShortArray): Boolean {
        if (!canRepeat) {
            out.fill(0)
            return false
        }
        canRepeat = false
        for (i in 0 until block) out[i] = (last[i] / 2).toShort()
        return true
    }

    /** The next block into [out]; false when that is silence. Call every 20 ms. */
    fun pull(out: ShortArray, now: Long): Boolean {
        if (target > MIN_BLOCKS && now - calmMs >= QUIET_MS) {
            target--
            calmMs = now
            if (playing && queued > 1) skipTo(next + 1 and 0xFFFF)
        }
        if (!playing) {
            val full = queued >= target
            val waited = queued > 0 && now - waitMs >= delayMs
            if (!full && !waited) return fillHole(out)
            playing = true
        }
        val at = next % SLOTS
        if (have[at]) {
            data[at].copyInto(out)
            out.copyInto(last, 0, 0, block)
            forget(next)
            advance()
            played = true
            canRepeat = true
            inGap = false
            return true
        }
        val sound = fillHole(out)
        if (queued == 0) { // dry: hold the position, so a delayed block is still in time
            playing = false
            starved = true
            dryMs = now
        } else {
            advance()
            if (!inGap) {
                inGap = true
                gap(now)
            }
        }
        return sound
    }
}
