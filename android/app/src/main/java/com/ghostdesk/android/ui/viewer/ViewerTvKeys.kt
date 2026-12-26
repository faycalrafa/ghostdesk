package com.ghostdesk.android.ui.viewer

import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View

private const val TICK_MS = 30L
private const val SLOWEST_PX = 6f
private const val FASTEST_PX = 30f
private const val FASTER_PX = 1.5f // more each tick while an arrow is held

/**
 * A TV remote as a mouse on the page: arrows move the pointer, OK is its button, Play/Pause opens the menu.
 * Keyboards, controllers and mice are left alone.
 */
internal class ViewerTvKeys(private val view: () -> View?, private val openMenu: () -> Unit) {
    private val handler = Handler(Looper.getMainLooper())
    private val held = mutableSetOf<Int>()
    private var x = -1f
    private var y = -1f
    private var speed = SLOWEST_PX
    private var pressedAt = 0L // when OK went down; 0 while it is up

    private val tick = object : Runnable {
        override fun run() {
            if (held.isEmpty()) return
            step()
            speed = minOf(FASTEST_PX, speed + FASTER_PX)
            handler.postDelayed(this, TICK_MS)
        }
    }

    /** True when the key was the remote's and has been used. */
    fun onKey(event: KeyEvent): Boolean {
        val device = event.device
        if (event.isFromSource(InputDevice.SOURCE_GAMEPAD) || device?.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC) {
            return false
        }
        val down = event.action == KeyEvent.ACTION_DOWN
        val first = down && event.repeatCount == 0
        when (event.keyCode) {
            KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT ->
                if (first) {
                    val idle = held.isEmpty()
                    held.add(event.keyCode)
                    if (idle) {
                        speed = SLOWEST_PX
                        handler.post(tick)
                    }
                } else if (!down) held.remove(event.keyCode)
            KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER -> if (first) button(true) else if (!down) button(false)
            KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> if (first) openMenu()
            else -> return false
        }
        return true
    }

    /** Call when the screen goes away: later key releases would never be seen. */
    fun release() {
        held.clear()
        handler.removeCallbacks(tick)
        button(false)
    }

    private fun place(target: View) {
        if (x < 0f) {
            x = target.width / 2f
            y = target.height / 2f
        }
    }

    private fun step() {
        val target = view() ?: return
        place(target)
        fun way(minus: Int, plus: Int) = (if (plus in held) speed else 0f) - (if (minus in held) speed else 0f)
        x = (x + way(KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT)).coerceIn(0f, maxOf(0f, target.width - 1f))
        y = (y + way(KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN)).coerceIn(0f, maxOf(0f, target.height - 1f))
        if (pressedAt != 0L) send(target, MotionEvent.ACTION_MOVE, MotionEvent.BUTTON_PRIMARY)
        else send(target, MotionEvent.ACTION_HOVER_MOVE, 0)
    }

    private fun button(down: Boolean) {
        val target = view() ?: return
        place(target)
        if (down == (pressedAt != 0L)) return
        if (down) {
            pressedAt = SystemClock.uptimeMillis()
            send(target, MotionEvent.ACTION_DOWN, MotionEvent.BUTTON_PRIMARY)
        } else {
            send(target, MotionEvent.ACTION_UP, 0)
            pressedAt = 0L
        }
    }

    private fun send(target: View, action: Int, buttons: Int) {
        val now = SystemClock.uptimeMillis()
        val pointer = MotionEvent.PointerProperties().apply { toolType = MotionEvent.TOOL_TYPE_MOUSE }
        val at = MotionEvent.PointerCoords().also {
            it.x = x
            it.y = y
        }
        val event = MotionEvent.obtain(
            pressedAt.takeIf { it != 0L } ?: now, now, action, 1, arrayOf(pointer), arrayOf(at),
            0, buttons, 1f, 1f, 0, 0, InputDevice.SOURCE_MOUSE, 0
        )
        if (action == MotionEvent.ACTION_HOVER_MOVE) target.dispatchGenericMotionEvent(event)
        else target.dispatchTouchEvent(event)
        event.recycle()
    }
}
