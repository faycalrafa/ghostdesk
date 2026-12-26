package com.ghostdesk.android

import android.accessibilityservice.AccessibilityService
import android.app.UiAutomation
import android.graphics.BitmapFactory
import android.os.Build
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.nearby.NearbyPrompt
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.remote.RemoteAccessibilityService
import com.ghostdesk.android.screen.AccessibilityScreen
import com.ghostdesk.android.screen.pngSize
import com.ghostdesk.android.ui.nearby.PromptDialog
import kotlinx.serialization.json.JsonObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test

/** Pictures of the screen with Android's own accessibility service, and the question about them. Only for an emulator. */
class ScreenPictureTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val context = instrumentation.targetContext

    // Before anybody asks for the usual one, which switches other accessibility services off.
    private val device: UiAutomation = instrumentation.getUiAutomation(UiAutomation.FLAG_DONT_SUPPRESS_ACCESSIBILITY_SERVICES)
    private val screens = Screens(instrumentation)

    private fun shell(command: String) =
        ParcelFileDescriptor.AutoCloseInputStream(device.executeShellCommand(command)).use { it.readBytes() }

    private fun soon(what: String, look: () -> Boolean) {
        val end = SystemClock.elapsedRealtime() + 15_000
        while (!look()) {
            assertTrue("not in time: $what", SystemClock.elapsedRealtime() < end)
            Thread.sleep(100)
        }
    }

    private fun switch(on: Boolean) {
        val service = "${context.packageName}/${RemoteAccessibilityService::class.java.name}"
        shell(if (on) "settings put secure enabled_accessibility_services $service" else "settings delete secure enabled_accessibility_services")
        soon("the service, $on") { (RemoteAccessibilityService.screen() != null) == on }
    }

    @After
    fun off() {
        shell("input keyevent KEYCODE_WAKEUP")
        switch(false)
        screens.close()
    }

    @Test
    fun takesThisScreen() {
        assumeTrue(Build.FINGERPRINT.contains("generic") || Build.HARDWARE.contains("ranchu"))
        val screen = AccessibilityScreen(context)
        assertEquals("permission", screen.problem())
        assertNull(screen.take(5_000))
        switch(true)
        assertNull(screen.problem())
        screens.open()
        soon("GhostDesk in front counts") { screen.guarded() }
        device.performGlobalAction(AccessibilityService.GLOBAL_ACTION_HOME)
        soon("and not after it left") { !screen.guarded() }
        val size = context.resources.displayMetrics
        // The second at once: Android wants a pause in between.
        for (round in 1..2) {
            val picture = screen.take(5_000)
            assertNotNull("round $round", picture)
            assertEquals(picture!!.width to picture.height, pngSize(picture.png))
            assertEquals(size.widthPixels, picture.width)
            val seen = BitmapFactory.decodeByteArray(picture.png, 0, picture.png.size)
            assertFalse("something is on it", (0 until seen.height step 40).map { seen.getPixel(seen.width / 2, it) }.distinct().size < 2)
        }
        shell("input keyevent KEYCODE_SLEEP")
        soon("dark") { screen.problem() == "unavailable" }
    }

    @Test
    fun theQuestion() {
        val friend = NearbyServiceAsk(
            "0123456789abcdef".repeat(2), "Karim's laptop", "karim", "laptop", "", NearbyRelation.FRIEND, false, JsonObject(emptyMap())
        )
        screens.show { PromptDialog(NearbyPrompt("1", "screen", friend), "faycal") {} }
        screens.await("Karim's laptop wants a picture of this screen")
        screens.assertUsable("Allow", "Refuse")
        screens.picture("question")
    }
}
