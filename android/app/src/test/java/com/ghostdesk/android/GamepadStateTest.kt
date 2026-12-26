package com.ghostdesk.android

import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.remote.GamepadPacer
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class GamepadStateTest {
    @Test
    fun statesArePacedAndRepeatedWhileHeld() {
        val pacer = GamepadPacer()
        val tap = ControllerSnapshot(buttons = 1)
        pacer.offer(tap)
        pacer.offer(ControllerSnapshot())
        assertEquals(tap, pacer.next(1000))
        assertNull(pacer.next(1008))
        assertEquals(ControllerSnapshot(), pacer.next(1009))
        assertNull(pacer.next(2000))
        pacer.offer(tap)
        assertEquals(tap, pacer.next(2001))
        assertNull(pacer.next(2250))
        assertEquals(tap, pacer.next(2251))
    }
}
