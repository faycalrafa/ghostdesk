package com.ghostdesk.android

import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import com.ghostdesk.android.screen.pictureName
import com.ghostdesk.android.ui.screen.PictureView
import com.ghostdesk.android.ui.screen.ZOOM_MAX
import com.ghostdesk.android.ui.screen.ZOOM_TAP
import com.ghostdesk.android.ui.screen.pictureWords
import java.time.LocalDateTime
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** What the picture screen says, how it names a file, and where the picture lies. */
class PictureWordsTest {
    private val reasons = listOf("permission", "unavailable", "slow", "declined", "timeout", "full", "unpaired", "invalid", "offline", "large")

    @Test
    fun oneSentenceForEveryReason() {
        val other = pictureWords("anything", "Desk", true)
        assertEquals("The picture could not be fetched.", other)
        for (computer in listOf(true, false)) {
            val said = reasons.map { pictureWords(it, "Desk", computer) }
            assertEquals("all different", reasons.size, (said + other).toSet().size - 1)
            assertTrue(said.all { it.endsWith(".") })
        }
        assertEquals("Turn on GhostDesk's accessibility service on Pixel 8.", pictureWords("permission", "Pixel 8", false))
        assertEquals("Start screen sharing on Desk once, then try again.", pictureWords("permission", "Desk", true))
        // A 2.2 device does not know the service.
        for (computer in listOf(true, false)) assertTrue("update" in pictureWords("unavailable", "Desk", computer))
    }

    @Test
    fun aFileNameIsOnlyAName() {
        val at = LocalDateTime.of(2026, 12, 26, 9, 4, 7)
        assertEquals("GhostDesk Pixel 8 2026-12-26 09.04.07.png", pictureName("Pixel 8", at))
        assertEquals("GhostDesk .. .. etc passwd 2026-12-26 09.04.07.png", pictureName("../../etc:passwd", at))
        assertEquals("GhostDesk device 2026-12-26 09.04.07.png", pictureName("//", at))
        val long = pictureName("\uD83D\uDC7B".repeat(200), at)
        assertTrue(long.length < 160 && !long.contains('?'))
    }

    @Test
    fun thePictureStaysInItsFrame() {
        val fit = PictureView(Size(1000f, 2000f)).inFrame(Size(500f, 600f))
        assertEquals(0.3f, fit.scale, 1e-4f)
        assertEquals(Offset(100f, 0f), fit.corner)
        assertEquals("nothing to move", fit, fit.moved(Offset(50f, 50f)))
        // What lies under the finger stays there.
        val finger = Offset(250f, 100f)
        val near = fit.zoomed(4f, finger)
        assertEquals((finger.y - fit.corner.y) / fit.scale, (finger.y - near.corner.y) / near.scale, 0.01f)
        val edge = near.moved(Offset(9999f, 9999f))
        assertEquals(Offset.Zero, edge.corner)
        assertEquals(ZOOM_MAX, fit.zoomed(100f).zoom, 0f)
        assertEquals(1f, near.zoomed(0.01f).zoom, 0f)
        assertEquals(ZOOM_TAP, fit.tapped(finger).zoom, 0f)
        assertEquals(1f, near.tapped(finger).zoom, 0f)
        assertEquals("another frame", Offset.Zero, near.tapped(finger).inFrame(Size(600f, 500f)).at)
    }
}
