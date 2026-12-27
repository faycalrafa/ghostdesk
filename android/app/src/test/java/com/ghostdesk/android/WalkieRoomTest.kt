package com.ghostdesk.android

import com.ghostdesk.android.walkie.JitterBuffer
import com.ghostdesk.android.walkie.WALKIE_MEMBERS_MAX
import com.ghostdesk.android.walkie.WalkieFloor
import com.ghostdesk.android.walkie.WalkieRoom
import com.ghostdesk.android.walkie.opusHead
import com.ghostdesk.android.walkie.third
import com.ghostdesk.android.walkie.walkieNextTick
import com.ghostdesk.android.walkie.walkieText
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** As test_walkie_room.c and test_jitter.c. */
class WalkieRoomTest {
    @Test
    fun room() {
        val r = WalkieRoom()
        for (i in 1..WALKIE_MEMBERS_MAX) assertEquals(i, r.join())
        assertEquals(0, r.join()) // the 17th
        assertEquals(16, r.count)

        // Two ask at once: one gets it, and only that one is heard.
        assertEquals(WalkieFloor.GRANTED, r.askFloor(2, 1000))
        assertEquals(WalkieFloor.BUSY, r.askFloor(3, 1000))
        assertFalse(r.sound(3, 1010))
        assertTrue(r.sound(2, 1010))
        assertFalse(r.sound(0, 1010) || r.sound(99, 1010))

        // 60 s, with sound all the time; then that one waits 1 s.
        var now = 1010L
        while (now + 500 < 61000) {
            assertTrue(r.sound(2, now) && r.tick(now) == 0)
            now += 500
        }
        assertEquals(2, r.tick(61000))
        assertFalse(r.sound(2, 61001))
        assertEquals(WalkieFloor.WAIT, r.askFloor(2, 61500))
        assertEquals(WalkieFloor.GRANTED, r.askFloor(3, 61500))

        // 1 s without sound.
        assertEquals(0, r.tick(62499))
        assertEquals(3, r.tick(62500))
        assertEquals(WalkieFloor.GRANTED, r.askFloor(2, 62500))

        // A release by another changes nothing; the speaker's own, and leaving, free the floor.
        r.release(3, 62600)
        assertEquals(2, r.floor)
        r.release(2, 62600)
        assertEquals(WalkieFloor.WAIT, r.askFloor(2, 63000))
        assertEquals(WalkieFloor.GRANTED, r.askFloor(4, 63000))
        r.leave(4)
        assertEquals(0, r.floor)
        assertEquals(WalkieFloor.NOBODY, r.askFloor(4, 63000))
        assertEquals(4, r.join())

        assertEquals(3 to "a b", walkieText("a\nb", 16))
        assertEquals(3 to "\u00e9\u00e9", walkieText("\u00e9\u00e9\u00e9", 2))
        assertEquals(0 to "", walkieText("", 16))
        assertEquals(0 to "", walkieText("\ud800", 16))
    }

    @Test
    fun clockOfTheSound() {
        var clock = 0L // microseconds, a test clock
        var next = 0L
        repeat(3000) {
            clock += 3000 // the work of one step
            next = walkieNextTick(next, clock)
            if (next > clock) clock = next // asleep until then
        }
        assertTrue(clock in 59_960_000L..60_040_000L)
        clock += 1_000_000 // a stop of 1 s: one step at once, then in time again
        next = walkieNextTick(next, clock)
        assertEquals(clock, next)
        assertEquals(clock + 20_000, walkieNextTick(next, clock))
    }

    @Test
    fun jitter() {
        var j = JitterBuffer(4)
        var now = 1000L
        fun reset() {
            j = JitterBuffer(4)
            now = 1000
        }
        fun push(seq: Int, value: Int) = j.push(seq, ShortArray(4) { value.toShort() }, now)
        fun pull(): Int {
            val out = ShortArray(4)
            j.pull(out, now)
            now += 20
            return out[0].toInt()
        }
        fun run(from: Int, steps: Int): Int {
            var seq = from
            repeat(steps) {
                push(seq++, 100)
                pull()
            }
            return seq
        }
        fun pulls(count: Int) = List(count) { pull() }

        push(11, 200) // overtook the first one
        assertEquals(0, pull())
        push(10, 100)
        push(12, 300)
        assertEquals(listOf(100, 200, 300), pulls(3))

        reset() // loss: half, once
        push(0, 100)
        push(1, 200)
        push(4, 500)
        assertEquals(listOf(100, 200, 100, 0, 500), pulls(5))
        assertEquals(60, j.delayMs)

        reset() // late, double and the wrap of the numbers
        for (i in 0 until 6) push(65533 + i, 100 + i)
        push(65533, 900)
        assertEquals(List(6) { 100 + it }, pulls(6))

        reset() // two gaps make the delay longer, quiet shorter again
        var seq = run(0, 10) + 1
        seq = run(seq, 20) + 1
        seq = run(seq, 20)
        assertEquals(200, j.delayMs)
        seq = run(seq, 500)
        assertEquals(180, j.delayMs)
        run(seq, 5000)
        assertEquals(60, j.delayMs)

        reset() // a burst does not pile up
        for (i in 0 until 100) push(i, i + 1)
        assertTrue(pull() >= 93)
    }

    @Test
    fun theHeaderAndTheThird() {
        val head = byteArrayOf(
            0x4F, 0x70, 0x75, 0x73, 0x48, 0x65, 0x61, 0x64, 1, 1, 0, 0, 0x80.toByte(), 0x3E, 0, 0, 0, 0, 0
        )
        assertArrayEquals(head, opusHead())
        assertArrayEquals(shortArrayOf(20, -20), third(shortArrayOf(10, 20, 30, -10, -20, -30, 7), 1))
        assertArrayEquals(shortArrayOf(35, -35), third(shortArrayOf(10, 20, 30, 40, 50, 60, -10, -20, -30, -40, -50, -60), 2))
    }
}
