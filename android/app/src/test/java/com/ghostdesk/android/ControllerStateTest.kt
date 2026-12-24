package com.ghostdesk.android

import android.view.KeyEvent
import android.view.MotionEvent
import com.ghostdesk.android.ui.viewer.ControllerAxes
import com.ghostdesk.android.ui.viewer.ControllerQueue
import com.ghostdesk.android.ui.viewer.ControllerSnapshot
import com.ghostdesk.android.ui.viewer.ControllerState
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.int
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ControllerStateTest {
    private val xbox = setOf(
        MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ, MotionEvent.AXIS_BRAKE, MotionEvent.AXIS_GAS
    )

    private fun state(axes: Set<Int> = xbox) = ControllerState(ControllerAxes(axes::contains))
    private fun ControllerState.move(vararg values: Pair<Int, Float>) =
        apply { motion { axis -> values.toMap()[axis] ?: 0f } }.snapshot()

    @Test
    fun everyButtonHasItsBit() {
        val order = listOf(
            KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X,
            KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1,
            KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_MODE,
            KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR, KeyEvent.KEYCODE_DPAD_UP,
            KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT
        )
        order.forEachIndexed { bit, code ->
            val state = state()
            state.key(code, true)
            assertEquals(1 shl bit, state.snapshot().buttons)
            state.key(code, false)
            assertEquals(0, state.snapshot().buttons)
        }
    }

    @Test
    fun onlyControllerKeysAreTaken() {
        assertTrue(ControllerState.handles(KeyEvent.KEYCODE_BUTTON_B))
        assertTrue(ControllerState.handles(KeyEvent.KEYCODE_BACK))
        assertTrue(ControllerState.handles(KeyEvent.KEYCODE_BUTTON_L2))
        assertTrue(ControllerState.handles(KeyEvent.KEYCODE_BUTTON_16))
        assertFalse(ControllerState.handles(KeyEvent.KEYCODE_VOLUME_UP))
        assertFalse(ControllerState.handles(KeyEvent.KEYCODE_ENTER))
        val state = state()
        state.key(KeyEvent.KEYCODE_BUTTON_16, true)
        assertEquals(ControllerSnapshot(), state.snapshot())
    }

    @Test
    fun dpadWorksAsAxesAndIsNotCountedTwice() {
        val state = state()
        val upLeft = state.move(MotionEvent.AXIS_HAT_X to -1f, MotionEvent.AXIS_HAT_Y to -1f)
        assertEquals((1 shl 11) or (1 shl 13), upLeft.buttons)
        state.key(KeyEvent.KEYCODE_DPAD_UP, true)
        assertEquals(upLeft.buttons, state.snapshot().buttons)
        state.key(KeyEvent.KEYCODE_DPAD_UP, false)
        assertEquals(0, state.move().buttons)
    }

    @Test
    fun triggersUseTheirAxisWhenThereIsOne() {
        val analog = state()
        analog.key(KeyEvent.KEYCODE_BUTTON_L2, true)
        assertEquals(0f, analog.snapshot().lt, 0f)
        assertEquals(1f, analog.move(MotionEvent.AXIS_BRAKE to 1f).lt, 1e-6f)
        assertEquals(0.5f, analog.move(MotionEvent.AXIS_GAS to 0.52f).rt, 1e-6f)
        val digital = state(emptySet())
        digital.key(KeyEvent.KEYCODE_BUTTON_R2, true)
        assertEquals(1f, digital.snapshot().rt, 0f)
        digital.key(KeyEvent.KEYCODE_BUTTON_R2, false)
        assertEquals(0f, digital.snapshot().rt, 0f)
    }

    @Test
    fun rightStickFallsBackToRxRy() {
        val moved = state(setOf(MotionEvent.AXIS_RX, MotionEvent.AXIS_RY)).move(MotionEvent.AXIS_RX to 1f)
        assertEquals(1f, moved.rx, 1e-6f)
        assertEquals(-1f, state().move(MotionEvent.AXIS_RZ to -1f).ry, 1e-6f)
        assertEquals(0f, state(emptySet()).move(MotionEvent.AXIS_Z to 1f).rx, 0f)
    }

    @Test
    fun driftIsIgnoredWithoutAJump() {
        assertEquals(0f to 0f, ControllerState.stick(0.08f, -0.08f))
        assertTrue(ControllerState.stick(0.13f, 0f).first in 0.001f..0.02f)
        val (x, y) = ControllerState.stick(1f, 1f)
        assertEquals(1f, x * x + y * y, 1e-5f)
        assertEquals(0f to 0f, ControllerState.stick(Float.NaN, 0f))
        assertEquals(0f, ControllerState.trigger(-1f), 0f)
    }

    @Test
    fun waitingMovementIsReplacedButTapsAreKept() {
        val queue = ControllerQueue()
        queue.offer(ControllerSnapshot(lx = 0.1f))
        queue.offer(ControllerSnapshot(lx = 0.2f))
        queue.offer(ControllerSnapshot(buttons = 1, lx = 0.2f))
        queue.offer(ControllerSnapshot(buttons = 0, lx = 0.2f))
        queue.offer(ControllerSnapshot(buttons = 0, lx = 0.2f))
        assertEquals(listOf(0, 1, 0), generateSequence(queue::poll).map { it.buttons }.toList())
        assertNull(queue.poll())
        queue.offer(ControllerSnapshot(buttons = 0, lx = 0.2f))
        assertNull(queue.poll())
        queue.reset()
        queue.offer(ControllerSnapshot(buttons = 0, lx = 0.2f))
        assertEquals(0.2f, queue.poll()!!.lx, 0f)
    }

    @Test
    fun quickTriggerTapIsKept() {
        val queue = ControllerQueue()
        listOf(0.2f, 1f, 0f).forEach { queue.offer(ControllerSnapshot(lt = it)) }
        assertEquals(listOf(0.2f, 1f, 0f), generateSequence(queue::poll).map { it.lt }.toList())
    }

    @Test
    fun snapshotIsValidJson() {
        val json = Json.parseToJsonElement(ControllerSnapshot(buttons = 5, lx = 1e-5f).toJson()).jsonObject
        assertEquals(5, json.getValue("buttons").jsonPrimitive.int)
        assertEquals("true", json.getValue("connected").jsonPrimitive.content)
    }
}
