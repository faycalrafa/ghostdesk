package com.ghostdesk.android

import com.ghostdesk.android.call.PicturePace
import com.ghostdesk.android.call.Pictures
import com.ghostdesk.android.call.ScreenLine
import com.ghostdesk.android.call.ScreenTrack
import com.ghostdesk.android.call.Way
import com.ghostdesk.android.call.liveVideoTune
import com.ghostdesk.android.live.shouldAskVideo
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.webrtc.VideoTrack

/** The screen line of an own look and the pace of its pictures; who is let in is in [CallTest]. */
class OwnControlTest {
    private open class Source : ScreenTrack {
        var closed = false
        override val track: VideoTrack get() = error("not in this test")
        override val width = 720
        override val height = 1280
        override fun close() {
            closed = true
        }
    }

    private class Stills : Source(), Pictures

    @Test
    fun videoReplacesPicturesAndTheEndClosesTheSource() {
        val put = mutableListOf<ScreenTrack?>()
        val later = mutableListOf<() -> Unit>()
        val line = ScreenLine({ put.add(it) }) { later.add(it) }
        val pictures = Stills()
        line.share(pictures)
        assertTrue(line.free)
        val video = Source()
        line.share(video)
        // The new source is in the line before the old one closes.
        assertEquals(listOf<ScreenTrack?>(pictures, video), put)
        assertFalse(pictures.closed)
        later.removeAt(0)()
        assertTrue(pictures.closed)
        assertFalse(line.free)

        assertTrue(line.stop())
        assertFalse(line.stop())
        later.removeAt(0)()
        assertTrue(video.closed)

        val last = Stills()
        line.share(last)
        line.release()?.close()
        assertTrue(last.closed)
        assertNull(line.current)
    }

    @Test
    fun picturesKeepAndroidsPaceAndGiveUp() {
        val pace = PicturePace()
        assertEquals(350L, pace.next(came = true, tooSoon = false))
        assertEquals(1_000L, pace.next(came = false, tooSoon = true))
        assertEquals(1_000L, pace.next(came = true, tooSoon = false))
        assertEquals(1_000L, pace.next(came = false, tooSoon = false))
        assertEquals(1_000L, pace.next(came = false, tooSoon = false))
        assertNull(pace.next(came = false, tooSoon = false))
    }

    @Test
    fun refusalKeepsPicturesRunningAndOnlyAsksOncePerSession() {
        val put = mutableListOf<ScreenTrack?>()
        val line = ScreenLine({ put.add(it) }) { it() }
        val pictures = Stills()
        line.share(pictures)
        // A "no" leaves ScreenLine untouched: pictures remain live and free for a future yes.
        assertEquals(pictures, line.current)
        assertFalse(pictures.closed)
        assertTrue(line.free)
        assertEquals(listOf<ScreenTrack?>(pictures), put)

        assertTrue(shouldAskVideo(Way.PICTURES, unlocked = true, screenOn = true, alreadyAsked = false))
        assertFalse(shouldAskVideo(Way.PICTURES, unlocked = true, screenOn = true, alreadyAsked = true))
        assertFalse(shouldAskVideo(Way.PICTURES, unlocked = false, screenOn = true, alreadyAsked = false))
        assertFalse(shouldAskVideo(Way.PICTURES, unlocked = true, screenOn = false, alreadyAsked = false))
        assertFalse(shouldAskVideo(Way.VIDEO, unlocked = true, screenOn = true, alreadyAsked = false))
    }

    @Test
    fun liveVideoTuneByRoute() {
        val lan = liveVideoTune(lan = true)
        assertEquals(12_000_000, lan.maxBitrateBps)
        assertEquals(60, lan.maxFramerate)
        assertEquals(300_000, lan.minBitrateBps)
        assertEquals(5_000_000, lan.startBitrateBps)
        assertEquals(14_000_000, lan.maxPcBitrateBps)
        assertEquals(1920, lan.longest)

        val remote = liveVideoTune(lan = false)
        assertEquals(3_000_000, remote.maxBitrateBps)
        assertEquals(30, remote.maxFramerate)
        assertNull(remote.minBitrateBps)
        assertNull(remote.startBitrateBps)
        assertNull(remote.maxPcBitrateBps)
        assertEquals(1280, remote.longest)
    }
}
