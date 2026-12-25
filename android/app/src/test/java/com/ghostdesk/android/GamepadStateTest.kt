package com.ghostdesk.android

import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.remote.GamepadPacer
import com.ghostdesk.android.remote.GamepadState
import com.ghostdesk.android.remote.PadBits
import com.ghostdesk.android.remote.RemotePacket
import kotlin.math.sqrt
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class GamepadStateTest {
    private fun hex(packet: RemotePacket) = packet.data.joinToString("") { "%02x".format(it.toInt() and 0xFF) }

    @Test
    fun packetIsThatOfTheFixture() {
        val fixture = Json.parseToJsonElement(javaClass.classLoader!!.getResource("remote-packets.json")!!.readText())
            .jsonObject.getValue("packets").jsonArray.map { it.jsonObject }
            .single { it.getValue("name").jsonPrimitive.content == "pad state" }
        val state = GamepadState()
        state.button(PadBits.SOUTH, true)
        // Where a finger stands for the stick to read 100 and -100 behind the dead zone.
        val out = 100f / 32767 * sqrt(2f)
        val at = (0.08f + out * 0.92f) / sqrt(2f)
        state.stick(false, at, -at)
        state.trigger(false, true)
        val packet = state.packet(7)
        assertEquals(fixture.getValue("kind").jsonPrimitive.content.toInt(), packet.kind)
        assertEquals(17, packet.data.size)
        assertEquals(fixture.getValue("hex").jsonPrimitive.content, hex(packet))
    }

    @Test
    fun bitsAreThoseOfTheHost() {
        val state = GamepadState()
        for (bit in 0..14) state.button(bit, true)
        assertEquals(0x7FFF, state.snapshot().buttons)
        state.clear()
        state.dpad(-1f, -1f)
        assertEquals((1 shl PadBits.UP) or (1 shl PadBits.LEFT), state.snapshot().buttons)
        state.dpad(1f, 0.1f)
        assertEquals(1 shl PadBits.RIGHT, state.snapshot().buttons)
        state.dpad(0f, 1f)
        assertEquals(1 shl PadBits.DOWN, state.snapshot().buttons)
        state.dpad(0f, 0f)
        assertEquals(ControllerSnapshot(), state.snapshot())
    }

    @Test
    fun axesRestInTheDeadZoneAndReachTheEnd() {
        val state = GamepadState()
        state.stick(true, 0.05f, -0.05f)
        assertEquals(ControllerSnapshot(), state.snapshot())
        state.stick(true, 0f, 1f)
        assertEquals(1f, state.snapshot().ry, 0.0001f)
        state.stick(true, -1f, 0f)
        state.trigger(true, true)
        // seq 1, no buttons, left stick at rest, right stick fully left, right trigger pulled.
        assertEquals("21010000000000000000000180000000ff", hex(state.packet(1)))
    }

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
