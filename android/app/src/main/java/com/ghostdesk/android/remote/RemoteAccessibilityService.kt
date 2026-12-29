package com.ghostdesk.android.remote

import android.accessibilityservice.AccessibilityService
import android.accessibilityservice.GestureDescription
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.Path
import android.graphics.PointF
import android.graphics.Rect
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.Display
import android.view.View
import android.view.ViewConfiguration
import android.view.accessibility.AccessibilityEvent
import android.view.accessibility.AccessibilityNodeInfo
import android.view.accessibility.AccessibilityWindowInfo
import androidx.annotation.RequiresApi
import com.ghostdesk.android.av.ConsentActivity
import com.ghostdesk.android.av.avNeedsConsent
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyHub
import java.util.concurrent.Executor
import java.util.concurrent.FutureTask
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlin.math.hypot

private const val MAIN_WAIT_MS = 2000L
private const val LONG_PRESS_MS = 700L
private const val SWIPE_MS = 150L
/** How long one part of a finger's stroke takes, and how long it stays down without a word. */
private const val STEP_MS = 16L
private const val SILENT_MS = 1_000L
/** Android takes one picture a second. */
private const val PICTURE_AGAIN_MS = 1_000L
private const val NOTCH_DP = 96f

/**
 * Presses, taps and types for a device that controls this phone, and takes the pictures of its screen. It does nothing by
 * itself: only [RemoteSession] and [com.ghostdesk.android.screen.ScreenService], for an open channel, call it. It reads no events (window changes are asked for only so that [guarded] sees the screen as
 * it is), keeps nothing and logs nothing.
 */
class RemoteAccessibilityService : AccessibilityService(), RemoteHands {
    private val main = Handler(Looper.getMainLooper())
    private var cursor: RemoteCursor? = null

    private var downAt = 0L
    private var downX = 0f
    private var downY = 0f
    private var down = false

    /** Scrolling that waits for the running gesture: a new one would cancel it. */
    private var scrollX = 0
    private var scrollY = 0
    private var scrolling = false
    private var scrollByFriend = false

    /** One press of [point]: where the stroke ended so far, and what is still to be drawn. */
    private class Press(var at: PointF) {
        val path = mutableListOf<PointF>()
        var lifted = false
        var stroke: GestureDescription.StrokeDescription? = null
    }

    /** The first is on the screen; only one part of it is ever on its way. */
    private val presses = ArrayDeque<Press>()
    private var flying = false
    private val silent = Runnable { lift() }

    override fun onServiceConnected() {
        cursor = RemoteCursor(this)
        current = this
    }

    override fun onUnbind(intent: Intent?): Boolean {
        gone()
        return false
    }

    override fun onDestroy() {
        gone()
        super.onDestroy()
    }

    private fun gone() {
        lift()
        if (current === this) current = null
        cursor?.hide()
        cursor = null
    }

    override fun onAccessibilityEvent(event: AccessibilityEvent?) = Unit
    override fun onInterrupt() = Unit

    /** Views and nodes are used on the main thread; the channel waits, so a fast sender cannot pile up work. */
    private fun <T> onMain(otherwise: T, block: () -> T): T {
        if (Looper.myLooper() == main.looper) return block()
        val task = FutureTask(block)
        main.post(task)
        return try {
            task.get(MAIN_WAIT_MS, TimeUnit.MILLISECONDS)
        } catch (_: Exception) {
            task.cancel(false)
            otherwise
        }
    }

    override fun guarded(): Boolean = onMain(true) {
        if (Build.VERSION.SDK_INT >= 33) clearCache()
        val label = applicationInfo.loadLabel(packageManager).toString()
        val least = 64 * resources.displayMetrics.density // taller than a status bar, whose icons name their apps
        val bounds = Rect()
        val seen = windows.map { window ->
            val root = window.root
            val pkg = root?.packageName?.toString()
            window.getBoundsInScreen(bounds)
            SeenWindow(
                pkg, window.isActive, window.type == AccessibilityWindowInfo.TYPE_ACCESSIBILITY_OVERLAY,
                bounds.height() > least,
                pkg != null && isSystemSurface(pkg) && root.findAccessibilityNodeInfosByText(label).isNotEmpty()
            )
        }
        guardsGhostDesk(seen, packageName)
    }

    /** The request covers its notification, the activity also Android's permission dialog above it. */
    override fun consenting(): Boolean =
        ConsentActivity.isOpen || NearbyHub.services.prompts.value.any(::avNeedsConsent)

    private fun focused(): AccessibilityNodeInfo? =
        findFocus(AccessibilityNodeInfo.FOCUS_INPUT)?.takeIf { it.refresh() } // no events, so ask afresh

    override fun action(a: RemoteAction) = onMain(Unit) {
        when (a) {
            RemoteAction.BACK -> performGlobalAction(GLOBAL_ACTION_BACK).let { }
            RemoteAction.HOME -> performGlobalAction(GLOBAL_ACTION_HOME).let { }
            RemoteAction.RECENT -> performGlobalAction(GLOBAL_ACTION_RECENTS).let { }
            RemoteAction.UP -> arrow(View.FOCUS_UP)
            RemoteAction.DOWN -> arrow(View.FOCUS_DOWN)
            RemoteAction.LEFT -> arrow(View.FOCUS_LEFT)
            RemoteAction.RIGHT -> arrow(View.FOCUS_RIGHT)
            RemoteAction.OK -> ok()
            else -> Unit
        }
    }

    private fun arrow(direction: Int) {
        if (Build.VERSION.SDK_INT >= 33) {
            performGlobalAction(
                when (direction) {
                    View.FOCUS_UP -> GLOBAL_ACTION_DPAD_UP
                    View.FOCUS_DOWN -> GLOBAL_ACTION_DPAD_DOWN
                    View.FOCUS_LEFT -> GLOBAL_ACTION_DPAD_LEFT
                    else -> GLOBAL_ACTION_DPAD_RIGHT
                }
            )
        } else {
            focus(direction)
        }
    }

    private fun focus(direction: Int) {
        focused()?.focusSearch(direction)?.performAction(AccessibilityNodeInfo.ACTION_FOCUS)
    }

    private fun ok() {
        if (Build.VERSION.SDK_INT >= 33) performGlobalAction(GLOBAL_ACTION_DPAD_CENTER)
        else focused()?.performAction(AccessibilityNodeInfo.ACTION_CLICK)
    }

    override fun key(domCode: String, own: Boolean) = onMain(Unit) {
        when (domCode) {
            "Backspace" -> erase(own, forward = false)
            "Delete" -> erase(own, forward = true)
            "Enter", "NumpadEnter" -> enter()
            "Tab" -> focus(View.FOCUS_FORWARD)
            "Escape" -> performGlobalAction(GLOBAL_ACTION_BACK).let { }
            "ArrowUp" -> arrow(View.FOCUS_UP)
            "ArrowDown" -> arrow(View.FOCUS_DOWN)
            "ArrowLeft" -> arrow(View.FOCUS_LEFT)
            "ArrowRight" -> arrow(View.FOCUS_RIGHT)
            else -> Unit
        }
    }

    private fun enter() {
        val node = focused()
        if (node?.isEditable == true && Build.VERSION.SDK_INT >= 30) {
            node.performAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_IME_ENTER.id)
        } else {
            ok()
        }
    }

    /** The field's text and selection. A hint is not text. */
    private fun content(node: AccessibilityNodeInfo): Triple<String, Int, Int> {
        val text = if (node.isShowingHintText) "" else node.text?.toString().orEmpty()
        val a = node.textSelectionStart.takeIf { it in 0..text.length } ?: text.length
        val b = node.textSelectionEnd.takeIf { it in 0..text.length } ?: a
        return Triple(text, minOf(a, b), maxOf(a, b))
    }

    private fun put(node: AccessibilityNodeInfo, text: String, at: Int): Boolean {
        val set = Bundle().apply {
            putCharSequence(AccessibilityNodeInfo.ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE, text)
        }
        if (!node.performAction(AccessibilityNodeInfo.ACTION_SET_TEXT, set)) return false
        val select = Bundle().apply {
            putInt(AccessibilityNodeInfo.ACTION_ARGUMENT_SELECTION_START_INT, at)
            putInt(AccessibilityNodeInfo.ACTION_ARGUMENT_SELECTION_END_INT, at)
        }
        node.performAction(AccessibilityNodeInfo.ACTION_SET_SELECTION, select)
        return true
    }

    override fun text(s: String, own: Boolean): Int = onMain(s.codePointCount(0, s.length)) {
        val node = focused()
        val done = when {
            node == null || !node.isEditable -> false
            node.isPassword && !own -> false
            else -> {
                val (text, from, to) = content(node)
                // A password reads back as dots, which must not be written back as its characters.
                if (node.isPassword && text.isNotEmpty()) false
                else put(node, text.substring(0, from) + s + text.substring(to), from + s.length)
            }
        }
        if (done) 0 else s.codePointCount(0, s.length)
    }

    private fun erase(own: Boolean, forward: Boolean) {
        val node = focused()?.takeIf { it.isEditable } ?: return
        if (node.isPassword) {
            if (own) put(node, "", 0) // one character cannot be taken out of dots
            return
        }
        val (text, from, to) = content(node)
        var start = from
        var end = to
        if (start == end) {
            if (forward && end < text.length) end = text.offsetByCodePoints(end, 1)
            else if (!forward && start > 0) start = text.offsetByCodePoints(start, -1)
            else return
        }
        put(node, text.removeRange(start, end), start)
    }

    override fun move(dx: Int, dy: Int) = onMain(Unit) { cursor?.move(dx, dy).let { } }

    /** Left is a tap or, after moving, a drag; right is a long press; the middle one has no meaning here. */
    override fun button(i: Int, down: Boolean) = onMain(Unit) {
        val at = cursor
        if (at != null) {
            at.show()
            if (i == 2 && down) stroke(at.x, at.y, at.x, at.y, LONG_PRESS_MS)
            if (i == 0 && down) {
                this.down = true
                downAt = SystemClock.uptimeMillis()
                downX = at.x
                downY = at.y
            } else if (i == 0 && this.down) {
                this.down = false
                val held = SystemClock.uptimeMillis() - downAt
                val moved = hypot(at.x - downX, at.y - downY) > ViewConfiguration.get(this).scaledTouchSlop
                if (moved) stroke(downX, downY, at.x, at.y, held.coerceIn(SWIPE_MS, 2000L))
                else stroke(downX, downY, downX, downY, if (held >= 500) LONG_PRESS_MS else 50L)
            }
        }
    }

    override fun scroll(dx: Int, dy: Int, own: Boolean) = onMain(Unit) {
        scrollByFriend = !own
        scrollX = (scrollX + dx).coerceIn(-1200, 1200)
        scrollY = (scrollY + dy).coerceIn(-1200, 1200)
        swipe()
    }

    /** The finger goes the other way than the page. */
    private fun swipe() {
        val at = cursor ?: return
        if (scrolling || scrollX == 0 && scrollY == 0) return
        // What waited may now be over GhostDesk.
        if (consenting() || scrollByFriend && guarded()) {
            scrollX = 0
            scrollY = 0
            return
        }
        at.show()
        val step = NOTCH_DP * resources.displayMetrics.density / 120f
        val (width, height) = at.screen()
        val toX = (at.x - scrollX * step).coerceIn(0f, width - 1f)
        val toY = (at.y - scrollY * step).coerceIn(0f, height - 1f)
        scrollX = 0
        scrollY = 0
        if (toX != at.x || toY != at.y) scrolling = stroke(at.x, at.y, toX, toY, SWIPE_MS)
    }

    override fun point(phase: Int, x: Int, y: Int) = onMain(Unit) {
        val (width, height) = cursor?.screen() ?: return@onMain
        val to = PointF(x / 65535f * (width - 1), y / 65535f * (height - 1))
        val held = presses.lastOrNull()?.takeUnless { it.lifted }
        if (held == null) {
            if (phase != 1) return@onMain
            presses.addLast(Press(to))
        } else {
            if (to != (held.path.lastOrNull() ?: held.at)) held.path.add(to)
            held.lifted = phase == 2
        }
        main.removeCallbacks(silent)
        if (phase != 2) main.postDelayed(silent, SILENT_MS)
        draw()
    }

    private fun lift() {
        main.removeCallbacks(silent)
        presses.lastOrNull()?.lifted = true
        draw()
    }

    /** Begins the first press, or goes on with it through all that came meanwhile. */
    private fun draw() {
        val press = presses.firstOrNull() ?: return
        val before = press.stroke
        if (flying || before != null && press.path.isEmpty() && !press.lifted) return
        val path = Path().apply { moveTo(press.at.x, press.at.y) }
        var up = false
        val next = if (before == null) {
            GestureDescription.StrokeDescription(path, 0, STEP_MS, true)
        } else {
            press.path.forEach { path.lineTo(it.x, it.y) }
            press.at = press.path.lastOrNull() ?: press.at
            press.path.clear()
            up = press.lifted
            before.continueStroke(path, 0, STEP_MS, !up)
        }
        press.stroke = next
        val result = object : GestureResultCallback() {
            override fun onCompleted(description: GestureDescription?) = after(up)

            /** Another gesture or a touch on the phone took over. */
            override fun onCancelled(description: GestureDescription?) = after(true)

            private fun after(over: Boolean) {
                flying = false
                if (over) presses.removeFirstOrNull()
                draw()
            }
        }
        flying = dispatchGesture(GestureDescription.Builder().addStroke(next).build(), result, main)
        if (!flying) presses.clear()
    }

    private fun stroke(x: Float, y: Float, toX: Float, toY: Float, ms: Long): Boolean {
        val path = Path().apply {
            moveTo(x, y)
            if (toX != x || toY != y) lineTo(toX, toY)
        }
        val gesture = GestureDescription.Builder().addStroke(GestureDescription.StrokeDescription(path, 0, ms)).build()
        val result = object : GestureResultCallback() {
            override fun onCompleted(description: GestureDescription?) = next()
            override fun onCancelled(description: GestureDescription?) = next()

            private fun next() {
                scrolling = false
                swipe()
            }
        }
        return dispatchGesture(gesture, result, main)
    }

    /** One picture of the screen, or null. [done] gets it once, away from the main thread, and must recycle it. */
    @RequiresApi(30)
    fun picture(done: (Bitmap?) -> Unit): Unit = picture(again = true, done)

    @RequiresApi(30)
    private fun picture(again: Boolean, done: (Bitmap?) -> Unit): Unit = shot { bitmap, code ->
        if (again && code == ERROR_TAKE_SCREENSHOT_INTERVAL_TIME_SHORT) main.postDelayed({ picture(false, done) }, PICTURE_AGAIN_MS)
        else {
            if (code != 0) AppLog.w("Remote", "Android gives no picture of the screen: $code")
            done(bitmap)
        }
    }

    /** One try. [done] gets the picture, or null with Android's code (0: it came and could not be read), as [picture]. */
    @RequiresApi(30)
    fun shot(done: (Bitmap?, Int) -> Unit) {
        val away = Executor { thread(name = "screen-picture", isDaemon = true) { it.run() } }
        takeScreenshot(Display.DEFAULT_DISPLAY, away, object : TakeScreenshotCallback {
            override fun onSuccess(shot: ScreenshotResult) = done(
                try {
                    shot.hardwareBuffer.use { buffer ->
                        val hard = Bitmap.wrapHardwareBuffer(buffer, shot.colorSpace)
                        hard?.copy(Bitmap.Config.ARGB_8888, true).also { hard?.recycle() }
                    }
                } catch (e: Throwable) { // no memory, too
                    AppLog.w("Remote", "The picture of the screen cannot be read: ${e.javaClass.simpleName}")
                    null
                }, 0
            )

            override fun onFailure(code: Int) = done(null, code)
        })
    }

    override fun cancel() = onMain(Unit) {
        down = false
        scrollX = 0
        scrollY = 0
        lift()
        cursor?.hide().let { }
    }

    companion object {
        @Volatile
        private var current: RemoteAccessibilityService? = null

        /** Null while the owner has not switched the service on. */
        fun hands(): RemoteHands? = current

        /** For pictures of the screen; null as [hands]. */
        fun screen(): RemoteAccessibilityService? = current
    }
}
