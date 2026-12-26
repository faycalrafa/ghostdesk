package com.ghostdesk.android

import android.accessibilityservice.AccessibilityService
import android.app.UiAutomation
import android.graphics.Bitmap
import android.graphics.Rect
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Scaffold
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.remote.RemotePhase
import com.ghostdesk.android.remote.RemoteState
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.ui.remote.Controls
import com.ghostdesk.android.ui.remote.FLAT_SCREEN
import com.ghostdesk.android.ui.remote.GamepadPane
import com.ghostdesk.android.ui.remote.RemoteTab
import com.ghostdesk.android.ui.remote.RemoteTopBar
import com.ghostdesk.android.ui.remote.WayButton
import com.ghostdesk.android.ui.remote.crowded
import java.io.File
import java.util.concurrent.CopyOnWriteArrayList
import kotlinx.coroutines.flow.MutableStateFlow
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

    /** Keeps what was on the screen when something was not as it should be. */
    @get:Rule
    val onFailure = object : TestWatcher() {
        override fun failed(e: Throwable, description: Description) = picture("failed-${description.methodName}")
        override fun finished(description: Description) = screens.close()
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

    private val density = context.resources.displayMetrics.density
    private fun dp(px: Int) = px / density

    /** The bar and the controls as [RemoteScreen][com.ghostdesk.android.ui.remote.RemoteScreen] puts them together. */
    private fun show(output: Output, first: RemoteTab, mode: ThemeMode = ThemeMode.DARK, high: Dp = Dp.Unspecified) = screens.show(mode) {
        var tab by remember { mutableStateOf(first) }
        val state by output.state.collectAsState()
        Scaffold(Modifier.height(high), topBar = {
            if (!crowded(tab, FLAT_SCREEN)) RemoteTopBar("Living room PC", "Connected", LocalAppTokens.current.success, {}) { WayButton(false) {} }
        }) { padding ->
            Box(Modifier.fillMaxSize().padding(padding).consumeWindowInsets(padding).imePadding()) {
                Controls(output, state, "Living room PC", false, tab, false, { tab = it }, {})
            }
        }
    }

    private fun sideways(look: () -> Unit) {
        val device = instrumentation.uiAutomation
        try {
            device.setRotation(UiAutomation.ROTATION_FREEZE_90)
            Thread.sleep(2_000)
            look()
        } finally {
            device.setRotation(UiAutomation.ROTATION_FREEZE_0)
            device.setRotation(UiAutomation.ROTATION_UNFREEZE)
            Thread.sleep(2_000)
        }
    }

    /** Whole, on the screen, and large enough for a finger. */
    private fun assertUsable(vararg names: String) {
        Thread.sleep(500) // until the keyboard and the bars stand still
        val screen = screens.root()!!.let { root -> Rect().also(root::getBoundsInScreen) }
        for (name in names) {
            val at = screens.control(name)
            assertTrue("$name is $at", at.left >= 0 && at.right <= screen.right && at.bottom <= screen.bottom && dp(at.width()) >= 47.5f && dp(at.height()) >= 47.5f)
        }
    }

    @Test
    fun remote() {
        val output = Output()
        for (mode in listOf(ThemeMode.LIGHT, ThemeMode.DARK)) {
            show(output, RemoteTab.REMOTE, mode)
            screens.await("OK", exact = true)
            picture("remote-${mode.name.lowercase()}")
            if (mode == ThemeMode.LIGHT) screens.close()
        }
        assertUsable(
            "Up", "Down", "Left", "Right", "OK", "Back", "Home", "Menu", "Volume down", "Mute", "Volume up", "Previous",
            "Play or pause", "Next", "Remote", "Trackpad", "Keyboard", "Gamepad"
        )
        val bar = context.resources.run { getDimensionPixelSize(getIdentifier("status_bar_height", "dimen", "android")) }
        assertTrue("the content starts within 112 dp", dp(screens.control("Remote").bottom - bar) <= 112f)
        screens.tap(screens.await("Volume up"))
        soon("a press") { output.log.takeLast(2) == listOf("VOLUME_UP true", "VOLUME_UP false") }
        screens.tap(screens.await("Connected over Wi-Fi. Change"))
        screens.await("Bluetooth", exact = true)
        picture("remote-way")
        screens.close()
        show(output, RemoteTab.REMOTE, high = 640.dp)
        assertUsable("Up", "OK", "Down", "Back", "Volume up", "Next")
        assertTrue("within 640 dp", dp(screens.control("Next").bottom) <= 640f)
        picture("remote-640")
        sideways {
            assertUsable("Up", "Left", "OK", "Down", "Back", "Home", "Volume up", "Play or pause", "Next")
            picture("remote-sideways")
        }
    }

    @Test
    fun keyboard() {
        val output = Output()
        show(output, RemoteTab.KEYBOARD)
        screens.await("Hide the keyboard")
        assertUsable("Escape", "Tab", "Left arrow", "Up arrow", "Delete", "Control", "Alt", "Shift", "Super", "More keys", "Function keys")
        assertUsable("Touch surface", "Left button", "Middle button", "Right button", "Hide the keyboard")
        val pad = screens.control("Touch surface")
        assertTrue("the trackpad is ${dp(pad.height())} dp high", dp(pad.height()) >= 140f)
        picture("keyboard")
        screens.tap(screens.control("Touch surface"))
        soon("a click") { output.log.toList() == listOf("button 0 true", "button 0 false") }
        output.log.clear()
        screens.tap(screens.await("Control"))
        screens.tap(screens.await("Alt", exact = true))
        screens.tap(screens.await("Alt", exact = true))
        picture("keyboard-held")
        // The C of the phone's keyboard, not of these rows.
        instrumentation.sendStringSync("c")
        soon("a shortcut") { output.log.toList() == listOf("KeyC 6 true", "KeyC 6 false") }
        output.log.clear()
        screens.tap(screens.await("Escape"))
        soon("Alt is still held") { output.log.toList() == listOf("Escape 4 true", "Escape 4 false") }
        screens.tap(screens.await("Alt", exact = true))
        output.log.clear()
        instrumentation.sendStringSync("c")
        soon("text again") { output.log.toList() == listOf("text c") }
        screens.tap(screens.await("Function keys"))
        screens.tap(screens.await("F2", exact = true))
        soon("F2") { "F2 0 true" in output.log }
        picture("keyboard-f")
        screens.tap(screens.await("More keys"))
        assertUsable("Home", "End", "Page up", "Page down", "Insert", "Print screen", "Backspace")
        picture("keyboard-fn")
        screens.tap(screens.await("Hide the keyboard"))
        screens.await("Show the keyboard")
        picture("keyboard-hidden")
        sideways {
            assertUsable("Touch surface", "Left button", "Right button", "Home", "Control", "Function keys")
            picture("keyboard-sideways")
            screens.tap(screens.await("Show the keyboard"))
            screens.await("Hide the keyboard")
            assertUsable("Control", "Super")
            picture("keyboard-sideways-typing")
        }
        screens.close()
        show(output, RemoteTab.TRACKPAD)
        screens.await("Right button")
        picture("trackpad")
        screens.close()
        output.state.value = output.state.value.copy(pointer = false)
        show(output, RemoteTab.KEYBOARD)
        screens.await("Hide the keyboard")
        picture("keyboard-no-pointer")
    }
}
