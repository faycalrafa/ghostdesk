package com.ghostdesk.android

import com.ghostdesk.android.ui.settings.NotifyNeed
import com.ghostdesk.android.ui.settings.notifyLine
import com.ghostdesk.android.ui.settings.notifyMissing
import org.junit.Assert.assertEquals
import org.junit.Test

class NotifyTest {
    @Test
    fun whatIsMissingAndWhatTheSettingsSay() {
        assertEquals(emptySet<NotifyNeed>(), notifyMissing(shows = true, rings = true, wakes = true, background = true))
        assertEquals("Everything is allowed", notifyLine(emptySet()))
        assertEquals(NotifyNeed.entries.toSet(), notifyMissing(shows = false, rings = false, wakes = false, background = true))
        // A phone that is not to receive in the background may sleep.
        val rest = notifyMissing(shows = true, rings = false, wakes = false, background = false)
        assertEquals(setOf(NotifyNeed.RING), rest)
        assertEquals("Some calls and messages may not reach you", notifyLine(rest))
        assertEquals("Off · nothing tells you of messages and calls", notifyLine(setOf(NotifyNeed.SHOW)))
    }
}
