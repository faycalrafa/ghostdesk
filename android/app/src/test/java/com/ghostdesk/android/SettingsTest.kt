package com.ghostdesk.android

import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.parseSettings
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SettingsTest {
    private fun kept(settings: AppSettings) = parseSettings(Json.encodeToString(settings))

    @Test
    fun aFileFromBefore32IsOnAndNotTold() {
        // 3.1 did not write "internet" while it was off, which was its default.
        val settings = parseSettings("""{"who":"paired","setupDone":true}""")
        assertTrue(settings.internet)
        assertFalse(settings.internetTold)
    }

    @Test
    fun aDamagedFileIsOff() {
        for (damaged in listOf("", "damaged", "[]", """{"who":"other"}""")) assertFalse(damaged, parseSettings(damaged).internet)
    }

    @Test
    fun theChoiceAndThatItWasToldAreKept() {
        assertFalse(kept(AppSettings(internet = false, internetTold = true)).internet)
        val told = kept(AppSettings(internetTold = true))
        assertTrue(told.internet)
        assertTrue("on is written, so the file is not taken for one from before", told.internetTold)
        assertTrue(Json.encodeToString(AppSettings()).contains("\"internet\":true"))
        assertEquals(AppSettings(), kept(AppSettings()))
    }
}
