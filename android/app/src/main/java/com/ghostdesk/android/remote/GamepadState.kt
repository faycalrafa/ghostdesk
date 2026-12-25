package com.ghostdesk.android.remote

import com.ghostdesk.android.ui.viewer.ControllerQueue
import kotlin.math.hypot

/** The button bits of linux/src/input/tr_gamepad.h. */
object PadBits {
    const val SOUTH = 0
    const val EAST = 1
    const val WEST = 2
    const val NORTH = 3
    const val L1 = 4
    const val R1 = 5
    const val SELECT = 6
    const val START = 7
    const val GUIDE = 8
    const val L3 = 9
    const val R3 = 10
    const val UP = 11
    const val DOWN = 12
    const val LEFT = 13
    const val RIGHT = 14
}

private const val DEAD_ZONE = 0.08f
private const val DPAD_REST = 0.25f
private const val DPAD_MASK = 0xF shl PadBits.UP

/** What the fingers hold on the screen. Positions are -1..1 from the middle of a part, positive y down. */
class GamepadState {
    private var buttons = 0
    private var left = 0f to 0f
    private var right = 0f to 0f
    private var lt = false
    private var rt = false

    fun button(bit: Int, down: Boolean) {
        buttons = if (down) buttons or (1 shl bit) else buttons and (1 shl bit).inv()
    }

    /** The middle holds nothing; a corner holds two directions. */
    fun dpad(x: Float, y: Float) {
        buttons = buttons and DPAD_MASK.inv()
        if (y < -DPAD_REST) button(PadBits.UP, true)
        if (y > DPAD_REST) button(PadBits.DOWN, true)
        if (x < -DPAD_REST) button(PadBits.LEFT, true)
        if (x > DPAD_REST) button(PadBits.RIGHT, true)
    }

    fun stick(isRight: Boolean, x: Float, y: Float) {
        val length = hypot(x, y)
        val value = if (!length.isFinite() || length <= DEAD_ZONE) {
            0f to 0f
        } else {
            val scale = ((length - DEAD_ZONE) / (1f - DEAD_ZONE)).coerceAtMost(1f) / length
            x * scale to y * scale
        }
        if (isRight) right = value else left = value
    }

    fun trigger(isRight: Boolean, down: Boolean) {
        if (isRight) rt = down else lt = down
    }

    fun clear() {
        buttons = 0
        left = 0f to 0f
        right = 0f to 0f
        lt = false
        rt = false
    }

    fun snapshot() = ControllerSnapshot(
        buttons, left.first, left.second, right.first, right.second, if (lt) 1f else 0f, if (rt) 1f else 0f
    )

    /** The 17-byte message of these fingers. */
    fun packet(seq: Int): RemotePacket = RemoteWire.padState(seq, snapshot())
}

/** At most 120 states a second, and one every 250 ms while something is held. No press is lost. */
class GamepadPacer {
    private val queue = ControllerQueue()
    private var current = ControllerSnapshot()
    private var sentAt: Long? = null

    fun offer(next: ControllerSnapshot) = queue.offer(next)

    /** The state to send at [now], in milliseconds, or null. */
    fun next(now: Long): ControllerSnapshot? {
        val since = sentAt?.let { now - it } ?: Long.MAX_VALUE
        if (since < MIN_GAP_MS) return null
        val changed = queue.poll()
        if (changed != null) current = changed
        else if (since < REPEAT_MS || current == ControllerSnapshot()) return null
        sentAt = now
        return current
    }

    companion object {
        const val MIN_GAP_MS = 9L
        const val REPEAT_MS = 250L
    }
}
