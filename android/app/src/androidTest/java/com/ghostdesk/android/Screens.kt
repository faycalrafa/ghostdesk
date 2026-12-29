package com.ghostdesk.android

import android.accessibilityservice.AccessibilityServiceInfo
import android.app.Instrumentation
import android.app.UiAutomation
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.Rect
import android.os.SystemClock
import android.view.InputDevice
import android.view.MotionEvent
import android.view.accessibility.AccessibilityNodeInfo
import android.view.accessibility.AccessibilityWindowInfo
import androidx.activity.compose.setContent
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Density
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.theme.applyThemedSystemBars
import java.io.File
import org.junit.Assert.assertTrue

/** The app on the screen of a device under test: what it says, and taps on it. */
class Screens(private val instrumentation: Instrumentation) {
    private var activity: MainActivity? = null

    fun open(): MainActivity {
        val intent = Intent(instrumentation.targetContext, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        return (instrumentation.startActivitySync(intent) as MainActivity).also { activity = it }
    }

    fun show(mode: ThemeMode, fontScale: Float, content: @Composable () -> Unit) {
        val screen = open()
        instrumentation.runOnMainSync {
            screen.setContent {
                val base = LocalDensity.current
                CompositionLocalProvider(LocalDensity provides Density(base.density, fontScale)) {
                    GhostDeskTheme(mode) { content() }
                }
            }
            screen.applyThemedSystemBars(mode)
        }
    }

    fun show(mode: ThemeMode, content: @Composable () -> Unit) = show(mode, 1f, content)

    fun show(content: @Composable () -> Unit) = show(ThemeMode.DARK, content)

    fun close() {
        activity?.let { instrumentation.runOnMainSync(it::finish) }
        activity = null
        instrumentation.waitForIdleSync()
    }

    /** By text or description. Compose does not answer Android's own search. */
    fun find(text: String, exact: Boolean = false): Rect? = node(text, exact)?.bounds()

    /** What a finger can hit for [text]: the button or chosen tab around a label. */
    fun control(text: String): Rect {
        val label = awaitNode(text, exact = true)
        return (generateSequence(label) { it.parent }.firstOrNull { it.isClickable || it.isSelected || it.isCheckable } ?: label).bounds()
    }

    private fun AccessibilityNodeInfo.bounds() = Rect().also(::getBoundsInScreen)

    /** The window of the app, also while the keyboard has a window of its own. */
    fun root(): AccessibilityNodeInfo? {
        val device = instrumentation.uiAutomation
        device.serviceInfo = device.serviceInfo.apply { flags = flags or AccessibilityServiceInfo.FLAG_RETRIEVE_INTERACTIVE_WINDOWS }
        // The one in front comes first: a menu before the screen below it.
        return device.windows.filter { it.type == AccessibilityWindowInfo.TYPE_APPLICATION }.firstNotNullOfOrNull { it.root }
            ?: device.rootInActiveWindow
    }

    private fun node(text: String, exact: Boolean): AccessibilityNodeInfo? {
        fun says(value: CharSequence?) = value != null && if (exact) value.toString() == text else text in value
        fun search(node: AccessibilityNodeInfo): AccessibilityNodeInfo? =
            if (says(node.text) || says(node.contentDescription)) node
            else (0 until node.childCount).firstNotNullOfOrNull { i -> node.getChild(i)?.let(::search) }
        return root()?.let(::search)
    }

    /** With `-e pictures <name>`: what is on the screen now, to be looked at. */
    fun picture(of: String) {
        val name = InstrumentationRegistry.getArguments().getString("pictures") ?: return
        Thread.sleep(2_000)
        val folder = File(instrumentation.targetContext.getExternalFilesDir(null), "pictures").apply { mkdirs() }
        File(folder, "$of-$name.png").outputStream().use {
            instrumentation.uiAutomation.takeScreenshot().compress(Bitmap.CompressFormat.PNG, 100, it)
        }
    }

    fun dp(px: Int) = px / instrumentation.targetContext.resources.displayMetrics.density

    /** What [look] does while the screen lies on its side. */
    fun sideways(look: () -> Unit) {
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
    fun assertUsable(vararg names: String) {
        Thread.sleep(500) // until the keyboard and the bars stand still
        for (name in names) {
            val at = control(name)
            val screen = root()!!.bounds()
            assertTrue(
                "$name is $at of $screen",
                at.left >= 0 && at.right <= screen.right && at.bottom <= screen.bottom && dp(at.width()) >= 47.5f && dp(at.height()) >= 47.5f
            )
        }
    }

    fun await(text: String, exact: Boolean = false): Rect = awaitNode(text, exact).bounds()

    private fun awaitNode(text: String, exact: Boolean): AccessibilityNodeInfo {
        val end = SystemClock.elapsedRealtime() + 15_000
        while (SystemClock.elapsedRealtime() < end) {
            node(text, exact)?.let { return it }
            Thread.sleep(100)
        }
        throw AssertionError("Not on the screen: $text")
    }

    /** After the time in which dialogs ignore taps. */
    fun tap(at: Rect) {
        Thread.sleep(900)
        val down = SystemClock.uptimeMillis()
        for (action in listOf(MotionEvent.ACTION_DOWN, MotionEvent.ACTION_UP)) touch(down, action, at.exactCenterX(), at.exactCenterY())
        instrumentation.waitForIdleSync()
    }

    /** A long press. */
    fun hold(at: Rect) {
        Thread.sleep(900)
        val down = SystemClock.uptimeMillis()
        touch(down, MotionEvent.ACTION_DOWN, at.exactCenterX(), at.exactCenterY())
        Thread.sleep(900)
        touch(down, MotionEvent.ACTION_UP, at.exactCenterX(), at.exactCenterY())
        instrumentation.waitForIdleSync()
    }

    fun doubleTap(at: Rect) = repeat(2) {
        val down = SystemClock.uptimeMillis()
        for (action in listOf(MotionEvent.ACTION_DOWN, MotionEvent.ACTION_UP)) touch(down, action, at.exactCenterX(), at.exactCenterY())
        Thread.sleep(80)
    }

    /** A finger that moves sideways, in parts of the screen's width, at [y] of its height. */
    fun swipe(from: Float, to: Float, y: Float = 0.7f) {
        val screen = instrumentation.targetContext.resources.displayMetrics
        val down = SystemClock.uptimeMillis()
        val high = screen.heightPixels * y
        touch(down, MotionEvent.ACTION_DOWN, screen.widthPixels * from, high)
        for (step in 1..STEPS) {
            Thread.sleep(16)
            touch(down, MotionEvent.ACTION_MOVE, screen.widthPixels * (from + (to - from) * step / STEPS), high)
        }
        touch(down, MotionEvent.ACTION_UP, screen.widthPixels * to, high)
        Thread.sleep(500)
        instrumentation.waitForIdleSync()
    }

    private fun touch(down: Long, action: Int, x: Float, y: Float) {
        val event = MotionEvent.obtain(down, SystemClock.uptimeMillis(), action, x, y, 0)
        event.source = InputDevice.SOURCE_TOUCHSCREEN
        instrumentation.uiAutomation.injectInputEvent(event, true)
        event.recycle()
    }
}

private const val STEPS = 15
