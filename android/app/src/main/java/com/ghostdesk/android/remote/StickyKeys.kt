package com.ghostdesk.android.remote

import androidx.compose.runtime.mutableStateMapOf

enum class StickyState { OFF, ONCE, LOCKED }

/** Modifiers that stay down without a finger: tapped once for the next key, tapped twice until tapped again. */
class StickyKeys {
    private val states = mutableStateMapOf<Int, StickyState>()

    /** [modifier] is one of `SHIFT`, `CTRL`, `ALT` and `META` of [RemoteWire]. */
    operator fun get(modifier: Int): StickyState = states[modifier] ?: StickyState.OFF

    fun tap(modifier: Int) {
        states[modifier] = when (get(modifier)) {
            StickyState.OFF -> StickyState.ONCE
            StickyState.ONCE -> StickyState.LOCKED
            StickyState.LOCKED -> StickyState.OFF
        }
    }

    /** All that are down, as a key packet carries them. */
    val mods: Int get() = states.entries.sumOf { if (it.value == StickyState.OFF) 0 else it.key }

    /** A key went with them: those for one key are let go. */
    fun used() {
        for (modifier in states.keys.toList()) if (get(modifier) == StickyState.ONCE) states[modifier] = StickyState.OFF
    }
}
