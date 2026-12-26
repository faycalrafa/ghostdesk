package com.ghostdesk.android

import android.accessibilityservice.AccessibilityService
import android.graphics.Bitmap
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.remote.RemotePhase
import com.ghostdesk.android.remote.RemoteState
import com.ghostdesk.android.ui.remote.GamepadPane
import java.io.File
import java.util.concurrent.CopyOnWriteArrayList
import kotlinx.coroutines.flow.MutableStateFlow
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TestWatcher
import org.junit.runner.Description
import org.junit.runner.RunWith

/** The screens of the remote with a device that only writes down what it is told. Needs a device or an emulator. */
@RunWith(AndroidJUnit4::class)
class RemoteScreensTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val context = instrumentation.targetContext
    private val screens = Screens(instrumentation)

    @After
    fun close() = screens.close()

    /** What was on the screen when something was not as it should be. */
    @get:Rule
    val onFailure = object : TestWatcher() {
        override fun failed(e: Throwable, description: Description) = picture("failed-${description.methodName}")
    }

    private class Output : RemoteOutput {
        val log = CopyOnWriteArrayList<String>()
        override val state = MutableStateFlow(RemoteState(RemotePhase.OPEN, text = true, pointer = true, nav = true, gamepad = true))
        override fun action(a: RemoteAction, down: Boolean) { log += "$a $down" }
        override fun move(dx: Int, dy: Int) { log += "move" }
        override fun button(i: Int, down: Boolean) { log += "button $i $down" }
        override fun scroll(dx: Int, dy: Int) { log += "scroll" }
        override fun text(s: String) { if (s.isNotEmpty()) log += "text $s" }
        override fun key(domCode: String, mods: Int, down: Boolean) { log += "$domCode $mods $down" }
        override fun gamepad(s: ControllerSnapshot?, type: Int) { log += "pad ${s?.buttons} $type" }
        override fun close() = Unit
    }

    private fun soon(what: String, condition: () -> Boolean) {
        val end = System.nanoTime() + 10_000_000_000
        while (!condition()) {
            assertTrue("waited too long: $what", System.nanoTime() < end)
            Thread.sleep(50)
        }
    }

    /** With `-e pictures <name>`: what is on the screen now, to be looked at. */
    private fun picture(of: String) {
        val name = InstrumentationRegistry.getArguments().getString("pictures") ?: return
        Thread.sleep(2_000)
        val folder = File(context.getExternalFilesDir(null), "pictures").apply { mkdirs() }
        File(folder, "$of-$name.png").outputStream().use {
            instrumentation.uiAutomation.takeScreenshot().compress(Bitmap.CompressFormat.PNG, 100, it)
        }
    }

    /** The page is loaded from the app, its buttons reach the other device, and leaving takes the controller away. */
    @Test
    fun gamepad() {
        val output = Output()
        var left = 0
        screens.show { GamepadPane(output) { left++ } }
        fun choose(kind: String) {
            screens.tap(screens.await("Controller type"))
            screens.tap(screens.await(kind, exact = true))
        }
        screens.await("Edit layout")
        choose("PlayStation")
        choose("Xbox") // the page remembers what was chosen last
        soon("the controller") { output.log.lastOrNull() == "pad 0 1" }
        picture("gamepad")
        screens.tap(screens.await("A", exact = true))
        soon("A") { "pad 1 1" in output.log && output.log.last() == "pad 0 1" }
        choose("Generic")
        soon("no controller") { output.log.last() == "pad null 1" }
        assertEquals(3, NearbyHub.settings(context).settings.value.gamepadType)
        screens.tap(screens.await("Space", exact = true))
        soon("Space") { output.log.takeLast(2) == listOf("Space 0 true", "Space 0 false") }
        picture("gamepad-generic")
        choose("Xbox")
        screens.tap(screens.await("Edit layout"))
        screens.await("Reset")
        picture("gamepad-edit")
        instrumentation.uiAutomation.performGlobalAction(AccessibilityService.GLOBAL_ACTION_BACK)
        screens.tap(screens.await("Close controller"))
        soon("closed") { left == 1 }
    }
}
