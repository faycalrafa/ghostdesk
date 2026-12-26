package com.ghostdesk.android

import com.ghostdesk.android.cast.CastClock
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CastClockTest {
    @Test
    fun followsPlayPauseAndSeek() {
        val k = CastClock(playing = true)
        assertEquals(0, k.pos(5000)) // nobody has begun
        k.started = true
        k.at = 1000
        assertEquals(2500, k.pos(3500))
        assertTrue(k.act("pause", 0, 3500))
        assertEquals(2500, k.pos(9000))
        assertTrue(k.act("seek", 60000, 9000))
        assertEquals(60000, k.pos(9500))
        assertTrue(k.act("play", 0, 10000))
        assertEquals(61000, k.pos(11000))
        k.dur = 62000
        assertEquals(62000, k.pos(99000))
        assertTrue(k.act("play", 0, 99000))
        assertEquals(0, k.pos(99000))
        assertTrue(k.act("seek", 99000, 99000))
        assertEquals(62000, k.pos(99000))
        assertFalse(k.act("seek", -1, 0))
        assertFalse(k.act("jump", 0, 0))
    }
}
