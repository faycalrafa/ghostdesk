package com.ghostdesk.android

import com.ghostdesk.android.ui.viewer.ViewerHaptics
import org.junit.Assert.assertEquals
import org.junit.Test

class ViewerHapticsTest {
    @Test
    fun clampsVibrationDuration() {
        assertEquals(1L, ViewerHaptics.clampMs(-1))
        assertEquals(1L, ViewerHaptics.clampMs(0))
        assertEquals(8L, ViewerHaptics.clampMs(8))
        assertEquals(50L, ViewerHaptics.clampMs(50))
        assertEquals(50L, ViewerHaptics.clampMs(5000))
    }
}
