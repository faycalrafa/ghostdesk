package com.ghostdesk.android

import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.remote.RemoteState
import com.ghostdesk.android.remote.RemoteWire.ALT
import com.ghostdesk.android.remote.RemoteWire.CTRL
import com.ghostdesk.android.remote.RemoteWire.META
import com.ghostdesk.android.remote.RemoteWire.SHIFT
import com.ghostdesk.android.remote.StickyKeys
import com.ghostdesk.android.remote.StickyState
import com.ghostdesk.android.ui.remote.KeyPresser
import com.ghostdesk.android.ui.remote.shortcut
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.test.advanceTimeBy
import kotlinx.coroutines.test.runCurrent
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/** Modifiers that stay down by themselves, and what they make of the next key. */
@OptIn(ExperimentalCoroutinesApi::class)
class StickyKeysTest {
    private class Output : RemoteOutput {
        val log = mutableListOf<String>()
        override val state = MutableStateFlow(RemoteState())
        override fun action(a: RemoteAction, down: Boolean) = Unit
        override fun move(dx: Int, dy: Int) = Unit
        override fun button(i: Int, down: Boolean) = Unit
        override fun scroll(dx: Int, dy: Int) = Unit
        override fun text(s: String) = Unit
        override fun key(domCode: String, mods: Int, down: Boolean) { log += "$domCode $mods $down" }
        override fun gamepad(s: ControllerSnapshot?, type: Int) = Unit
        override fun close() = Unit
    }

    @Test
    fun aTapGoesThroughThreeStates() {
        val keys = StickyKeys()
        assertEquals(StickyState.OFF, keys[CTRL])
        for (state in listOf(StickyState.ONCE, StickyState.LOCKED, StickyState.OFF, StickyState.ONCE)) {
            keys.tap(CTRL)
            assertEquals(state, keys[CTRL])
        }
    }

    @Test
    fun aKeyUsesUpWhatIsHeldOnceAndKeepsWhatIsLocked() {
        val keys = StickyKeys()
        keys.tap(CTRL)
        keys.tap(ALT)
        keys.tap(ALT)
        keys.used()
        assertEquals(StickyState.OFF, keys[CTRL])
        assertEquals(StickyState.LOCKED, keys[ALT])
        assertEquals(ALT, keys.mods)
    }

    @Test
    fun modifiersAddUp() {
        val keys = StickyKeys()
        assertEquals(0, keys.mods)
        keys.tap(CTRL)
        keys.tap(SHIFT)
        assertEquals(CTRL or SHIFT, keys.mods)
        keys.tap(META)
        assertEquals(CTRL or SHIFT or META, keys.mods)
    }

    @Test
    fun aLetterWithAModifierIsAKeyAndEverythingElseIsText() {
        assertEquals("KeyC" to 2, shortcut("c", CTRL))
        assertEquals("KeyC" to (CTRL or SHIFT), shortcut("C", CTRL))
        assertEquals("Digit0" to ALT, shortcut("0", ALT))
        assertEquals("Enter" to META, shortcut("\n", META))
        for ((text, mods) in listOf("é" to CTRL, "cd" to CTRL, "" to CTRL, "c" to 0, "c" to SHIFT, "😀" to CTRL)) {
            assertNull("$text $mods", shortcut(text, mods))
        }
    }

    @Test
    fun aKeyKeepsItsModifiersUntilItIsLetGo() = runTest {
        val output = Output()
        val keys = StickyKeys()
        val presser = KeyPresser(this, output, keys) {}
        keys.tap(CTRL)
        presser.hold("Escape", true)
        keys.tap(ALT)
        presser.hold("Escape", false)
        assertEquals(listOf("Escape 2 true", "Escape 2 false"), output.log)
        assertEquals(0, keys.mods)
    }

    @Test
    fun arrowsRepeatAndTheRestDoNot() = runTest {
        val output = Output()
        val presser = KeyPresser(this, output, StickyKeys()) {}
        presser.hold("ArrowUp", true)
        presser.hold("Tab", true)
        runCurrent()
        output.log.clear()
        advanceTimeBy(485) // 400 ms, then 80
        assertEquals(List(2) { listOf("ArrowUp 0 false", "ArrowUp 0 true") }.flatten(), output.log)
        output.log.clear()
        presser.releaseAll()
        advanceTimeBy(1_000)
        assertEquals(listOf("ArrowUp 0 false", "Tab 0 false"), output.log)
    }
}
