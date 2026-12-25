package com.ghostdesk.android.walkie

/* The rules of one walkie-talkie channel (icm/docs/nearby-services.md, C6), as gd_walkie_room.c: who is in it and
   who may speak. No thread, no socket and no clock: the caller gives the time in milliseconds and locks. */

const val WALKIE_MEMBERS_MAX = 16
const val WALKIE_TALK_MS = 60_000L
const val WALKIE_SILENCE_MS = 1_000L
const val WALKIE_PAUSE_MS = 1_000L
const val WALKIE_NAME_MAX = 24
const val WALKIE_CALLSIGN_MAX = 16

enum class WalkieFloor { GRANTED, BUSY, WAIT, NOBODY }

/** Members are numbered 1 to [WALKIE_MEMBERS_MAX]. */
class WalkieRoom {
    private val inside = BooleanArray(WALKIE_MEMBERS_MAX)
    private val pausedUntil = LongArray(WALKIE_MEMBERS_MAX)

    /** Who speaks; 0 is free. */
    var floor = 0
        private set
    private var since = 0L
    private var heard = 0L

    private fun here(member: Int) = member in 1..WALKIE_MEMBERS_MAX && inside[member - 1]

    val count: Int get() = inside.count { it }

    /** The lowest free number, or 0 when the channel is full. */
    fun join(): Int {
        val at = inside.indexOfFirst { !it }
        if (at < 0) return 0
        inside[at] = true
        pausedUntil[at] = 0
        return at + 1
    }

    fun leave(member: Int) {
        if (!here(member)) return
        inside[member - 1] = false
        if (floor == member) floor = 0
    }

    /** The first request wins. Asking again while speaking is granted. */
    fun askFloor(member: Int, now: Long): WalkieFloor {
        if (!here(member)) return WalkieFloor.NOBODY
        tick(now)
        return when {
            floor == member -> WalkieFloor.GRANTED
            floor != 0 -> WalkieFloor.BUSY
            now < pausedUntil[member - 1] -> WalkieFloor.WAIT
            else -> {
                floor = member
                since = now
                heard = now
                WalkieFloor.GRANTED
            }
        }
    }

    /** Ends this member's talk, if it speaks. */
    fun release(member: Int, now: Long) {
        if (!here(member) || floor != member) return
        floor = 0
        pausedUntil[member - 1] = now + WALKIE_PAUSE_MS
    }

    /** Ends a talk that is too long or silent. Returns whose, or 0. */
    fun tick(now: Long): Int {
        val member = floor
        if (member == 0 || now - since < WALKIE_TALK_MS && now - heard < WALKIE_SILENCE_MS) return 0
        release(member, now)
        return member
    }

    /** True when this member may be heard; anybody else's sound is thrown away. */
    fun sound(member: Int, now: Long): Boolean {
        tick(now)
        if (member == 0 || floor != member) return false
        heard = now
        return true
    }
}

/**
 * How many code points [text] has, and at most [max] of them with control characters as spaces; 0 and "" for none
 * or for half a surrogate pair.
 */
fun walkieText(text: String, max: Int): Pair<Int, String> {
    val points = text.codePoints().toArray()
    if (points.any { it in 0xD800..0xDFFF }) return 0 to ""
    val cut = StringBuilder()
    points.take(max).forEach { cut.appendCodePoint(if (Character.isISOControl(it)) 0x20 else it) }
    return points.size to cut.toString()
}
