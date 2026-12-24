package com.ghostdesk.android.ui.viewer

import android.view.KeyEvent
import android.view.MotionEvent
import kotlin.math.hypot

/** What the page receives. Sticks are -1..1 with positive y down, triggers 0..1. */
data class ControllerSnapshot(
    val buttons: Int = 0,
    val lx: Float = 0f,
    val ly: Float = 0f,
    val rx: Float = 0f,
    val ry: Float = 0f,
    val lt: Float = 0f,
    val rt: Float = 0f
) {
    fun toJson(): String =
        """{"connected":true,"buttons":$buttons,"lx":$lx,"ly":$ly,"rx":$rx,"ry":$ry,"lt":$lt,"rt":$rt}"""
}

/** Which axes one controller has. Controllers disagree on where the right stick and triggers are. */
class ControllerAxes(has: (Int) -> Boolean) {
    val rightStick: Pair<Int, Int>? = when {
        has(MotionEvent.AXIS_Z) && has(MotionEvent.AXIS_RZ) -> MotionEvent.AXIS_Z to MotionEvent.AXIS_RZ
        has(MotionEvent.AXIS_RX) && has(MotionEvent.AXIS_RY) -> MotionEvent.AXIS_RX to MotionEvent.AXIS_RY
        else -> null
    }
    val leftTrigger: List<Int> = listOf(MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE).filter(has)
    val rightTrigger: List<Int> = listOf(MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS).filter(has)
}

/** Turns Android key and motion events of one controller into snapshots. */
class ControllerState(private val axes: ControllerAxes) {
    private var keys = 0
    private var hat = 0
    private var leftTriggerKey = false
    private var rightTriggerKey = false
    private var left = 0f to 0f
    private var right = 0f to 0f
    private var leftTrigger = 0f
    private var rightTrigger = 0f

    fun key(keyCode: Int, down: Boolean) {
        when (keyCode) {
            KeyEvent.KEYCODE_BUTTON_L2 -> leftTriggerKey = down
            KeyEvent.KEYCODE_BUTTON_R2 -> rightTriggerKey = down
            else -> {
                val bit = 1 shl (BUTTONS[keyCode] ?: return)
                keys = if (down) keys or bit else keys and bit.inv()
            }
        }
    }

    fun motion(value: (Int) -> Float) {
        left = stick(value(MotionEvent.AXIS_X), value(MotionEvent.AXIS_Y))
        right = axes.rightStick?.let { (x, y) -> stick(value(x), value(y)) } ?: (0f to 0f)
        leftTrigger = axes.leftTrigger.maxOfOrNull { trigger(value(it)) } ?: 0f
        rightTrigger = axes.rightTrigger.maxOfOrNull { trigger(value(it)) } ?: 0f
        val x = value(MotionEvent.AXIS_HAT_X)
        val y = value(MotionEvent.AXIS_HAT_Y)
        hat = (if (y <= -0.5f) 1 shl UP else 0) or (if (y >= 0.5f) 1 shl DOWN else 0) or
            (if (x <= -0.5f) 1 shl LEFT else 0) or (if (x >= 0.5f) 1 shl RIGHT else 0)
    }

    /** The press of a trigger that also has an axis is ignored: the axis has the full range. */
    fun snapshot() = ControllerSnapshot(
        buttons = keys or hat,
        lx = left.first,
        ly = left.second,
        rx = right.first,
        ry = right.second,
        lt = if (axes.leftTrigger.isEmpty() && leftTriggerKey) 1f else leftTrigger,
        rt = if (axes.rightTrigger.isEmpty() && rightTriggerKey) 1f else rightTrigger
    )

    companion object {
        const val STICK_REST = 0.12f
        const val TRIGGER_REST = 0.04f
        private const val UP = 11
        private const val DOWN = 12
        private const val LEFT = 13
        private const val RIGHT = 14

        /** Key codes to the bits of the 0x21 message. Some controllers send Back and Menu for Select and Start. */
        private val BUTTONS = mapOf(
            KeyEvent.KEYCODE_BUTTON_A to 0,
            KeyEvent.KEYCODE_DPAD_CENTER to 0,
            KeyEvent.KEYCODE_BUTTON_B to 1,
            KeyEvent.KEYCODE_BUTTON_X to 2,
            KeyEvent.KEYCODE_BUTTON_Y to 3,
            KeyEvent.KEYCODE_BUTTON_L1 to 4,
            KeyEvent.KEYCODE_BUTTON_R1 to 5,
            KeyEvent.KEYCODE_BUTTON_SELECT to 6,
            KeyEvent.KEYCODE_BACK to 6,
            KeyEvent.KEYCODE_BUTTON_START to 7,
            KeyEvent.KEYCODE_MENU to 7,
            KeyEvent.KEYCODE_BUTTON_MODE to 8,
            KeyEvent.KEYCODE_BUTTON_THUMBL to 9,
            KeyEvent.KEYCODE_BUTTON_THUMBR to 10,
            KeyEvent.KEYCODE_DPAD_UP to UP,
            KeyEvent.KEYCODE_DPAD_DOWN to DOWN,
            KeyEvent.KEYCODE_DPAD_LEFT to LEFT,
            KeyEvent.KEYCODE_DPAD_RIGHT to RIGHT
        )

        /** Volume and media keys are not listed here or in [handles], so they keep working. */
        fun handles(keyCode: Int): Boolean = keyCode in BUTTONS ||
            keyCode in KeyEvent.KEYCODE_BUTTON_A..KeyEvent.KEYCODE_BUTTON_MODE ||
            keyCode in KeyEvent.KEYCODE_BUTTON_1..KeyEvent.KEYCODE_BUTTON_16

        /** Ignores drift around the centre, then grows from zero so there is no jump at its edge. */
        fun stick(x: Float, y: Float): Pair<Float, Float> {
            val length = hypot(x, y)
            if (!length.isFinite() || length <= STICK_REST) return 0f to 0f
            val scale = ((length - STICK_REST) / (1f - STICK_REST)).coerceAtMost(1f) / length
            return x * scale to y * scale
        }

        fun trigger(value: Float): Float =
            if (!value.isFinite() || value <= TRIGGER_REST) 0f
            else ((value - TRIGGER_REST) / (1f - TRIGGER_REST)).coerceAtMost(1f)
    }
}

/**
 * Snapshots waiting for the page. Stick movement replaces the last waiting one, so a slow page
 * never falls behind, but every button or trigger press is kept so a quick tap is not lost.
 */
class ControllerQueue {
    private val waiting = ArrayDeque<ControllerSnapshot>()
    private var last: ControllerSnapshot? = null

    fun offer(next: ControllerSnapshot) {
        if (next == last) return
        if (waiting.isNotEmpty() && pressed(waiting.last()) == pressed(next)) waiting.removeLast()
        waiting.addLast(next)
        last = next
    }

    private fun pressed(snapshot: ControllerSnapshot) =
        Triple(snapshot.buttons, snapshot.lt >= 0.5f, snapshot.rt >= 0.5f)

    fun poll(): ControllerSnapshot? = waiting.removeFirstOrNull()

    fun reset() {
        waiting.clear()
        last = null
    }
}
