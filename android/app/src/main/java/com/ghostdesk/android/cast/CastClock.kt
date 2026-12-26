package com.ghostdesk.android.cast

/** Where a cast is (C9), as `gd_cast_clock_t`. Times in ms; [dur] 0 while unknown. Not thread safe. */
class CastClock(
    var playing: Boolean = false, var started: Boolean = false, var pos: Long = 0, var at: Long = 0, var dur: Long = 0
) {
    fun pos(now: Long): Long {
        var here = pos + if (playing && started) now - at else 0
        if (dur > 0 && here > dur) here = dur
        return maxOf(0, here)
    }

    /** `play`, `pause` or `seek`; false for anything else. */
    fun act(what: String, pos: Long, now: Long): Boolean {
        var here = pos(now)
        when {
            what == "play" -> {
                if (dur > 0 && here >= dur) here = 0 // from the start again
                playing = true
            }
            what == "pause" -> playing = false
            what == "seek" && pos >= 0 && pos < (1L shl 50) -> here = if (dur > 0 && pos > dur) dur else pos
            else -> return false
        }
        this.pos = here
        at = now
        return true
    }
}
