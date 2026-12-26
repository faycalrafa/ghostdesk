package com.ghostdesk.android.remote

import com.ghostdesk.android.ui.viewer.ControllerQueue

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
