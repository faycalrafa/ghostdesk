package com.ghostdesk.android

import android.accessibilityservice.AccessibilityServiceInfo
import android.app.Instrumentation
import android.content.Intent
import android.graphics.Rect
import android.os.SystemClock
import android.view.InputDevice
import android.view.MotionEvent
import android.view.accessibility.AccessibilityNodeInfo
import android.view.accessibility.AccessibilityWindowInfo
import androidx.activity.compose.setContent
import androidx.compose.runtime.Composable
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.theme.applyThemedSystemBars

/** The app on the screen of a device under test: what it says, and taps on it. */
class Screens(private val instrumentation: Instrumentation) {
    private var activity: MainActivity? = null

    fun open(): MainActivity {
        val intent = Intent(instrumentation.targetContext, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        return (instrumentation.startActivitySync(intent) as MainActivity).also { activity = it }
    }

    fun show(mode: ThemeMode, content: @Composable () -> Unit) {
        val screen = open()
        instrumentation.runOnMainSync {
            screen.setContent { GhostDeskTheme(mode) { content() } }
            screen.applyThemedSystemBars(mode)
        }
    }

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
        await(text, exact = true)
        val label = node(text, exact = true)!!
        return (generateSequence(label) { it.parent }.firstOrNull { it.isClickable || it.isSelected } ?: label).bounds()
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

    fun await(text: String, exact: Boolean = false): Rect {
        val end = SystemClock.elapsedRealtime() + 15_000
        while (SystemClock.elapsedRealtime() < end) {
            find(text, exact)?.let { return it }
            Thread.sleep(100)
        }
        throw AssertionError("Not on the screen: $text")
    }

    /** After the time in which dialogs ignore taps. */
    fun tap(at: Rect) {
        Thread.sleep(900)
        val down = SystemClock.uptimeMillis()
        for (action in listOf(MotionEvent.ACTION_DOWN, MotionEvent.ACTION_UP)) {
            val event = MotionEvent.obtain(down, SystemClock.uptimeMillis(), action, at.exactCenterX(), at.exactCenterY(), 0)
            event.source = InputDevice.SOURCE_TOUCHSCREEN
            instrumentation.uiAutomation.injectInputEvent(event, true)
            event.recycle()
        }
        instrumentation.waitForIdleSync()
    }
}
