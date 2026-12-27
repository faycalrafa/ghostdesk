package com.ghostdesk.android

import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteEvent
import com.ghostdesk.android.remote.RemotePacket
import com.ghostdesk.android.remote.RemoteWire
import com.ghostdesk.android.remote.remoteEvent
import com.ghostdesk.android.ui.remote.TYPING_GUARD
import com.ghostdesk.android.ui.remote.trackpadSpeed
import com.ghostdesk.android.ui.remote.typedChange
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class RemoteWireTest {
    private val fixture = Json.parseToJsonElement(
        javaClass.classLoader!!.getResource("remote-packets.json")!!.readText()
    ).jsonObject.getValue("packets").jsonArray.map { it.jsonObject }
        .associate { it.getValue("name").jsonPrimitive.content to (it.getValue("kind").jsonPrimitive.content.toInt() to it.getValue("hex").jsonPrimitive.content) }

    private fun matches(name: String, packet: RemotePacket?) {
        val (kind, hex) = fixture.getValue(name)
        assertEquals(name, kind, packet!!.kind)
        assertEquals(name, hex, packet.data.joinToString("") { "%02x".format(it.toInt() and 0xFF) })
    }

    @Test
    fun packetsAreThoseOfTheFixture() {
        matches("ok down", RemoteWire.action(RemoteAction.OK, true))
        matches("volume up released", RemoteWire.action(RemoteAction.VOLUME_UP, false))
        matches("home", RemoteWire.action(RemoteAction.HOME, true))
        matches("power is no key", RemoteWire.action(RemoteAction.POWER, true))
        matches("move", RemoteWire.move(-3, 400))
        matches("right button", RemoteWire.button(2, true))
        matches("scroll one notch down", RemoteWire.scroll(0, 120))
        matches("text", RemoteWire.text("hé€\uD83D\uDC7B").single())
        matches("ctrl+c", RemoteWire.key("KeyC", RemoteWire.CTRL, true))
        matches("pad connect", RemoteWire.padConnect(1))
        val state = ControllerSnapshot(buttons = 1, lx = 100f / 32767, ly = -100f / 32767, lt = 1f)
        matches("pad state", RemoteWire.padState(7, state))
        matches("pad disconnect", RemoteWire.padDisconnect())
    }

    @Test
    fun pointsAreThoseOfTheSharedFixture() {
        val points = Json.parseToJsonElement(javaClass.classLoader!!.getResource("remote-point.json")!!.readText())
            .jsonObject.getValue("packets").jsonArray.map { it.jsonObject }
        assertEquals(8, points.size)
        for (entry in points) {
            fun field(name: String) = entry.getValue(name).jsonPrimitive.content
            val data = field("hex").chunked(2).map { it.toInt(16).toByte() }.toByteArray()
            val event = remoteEvent(field("kind").toInt(), data)
            if (field("result") != "ok") {
                assertNull(field("name"), event)
                continue
            }
            val (phase, x, y) = listOf("phase", "x", "y").map { field(it).toInt() }
            assertEquals(field("name"), RemoteEvent.Point(phase, x, y), event)
            val packet = RemoteWire.point(phase, x, y)
            assertEquals(field("name"), data.toList(), packet.data.toList())
            assertEquals(field("name"), phase == 0, packet.droppable)
        }
    }

    @Test
    fun whatAPacketCannotCarryIsLeftOut() {
        assertNull(RemoteWire.key("", 0, true))
        assertNull(RemoteWire.key("a".repeat(25), 0, true))
        assertTrue(RemoteWire.text("").isEmpty())
        val long = RemoteWire.text("é".repeat(600) + "\u0000\uD800")
        assertEquals(listOf(1024, 176), long.map { it.data.size })
        assertEquals(listOf(0x7f, 0xff, 0x80, 0x00), RemoteWire.move(99_999, -99_999).data.map { it.toInt() and 0xFF })
    }

    @Test
    fun typingSendsTheDifference() {
        val g = TYPING_GUARD
        assertEquals(0 to "a", typedChange(g, "${g}a"))
        assertEquals(1 to "", typedChange(g, ""))
        assertEquals(3 to "", typedChange("${g}abc", ""))
        assertEquals(1 to "", typedChange("${g}a\uD83D\uDC7B", "${g}a"))
        assertEquals(2 to "he", typedChange("${g}teh", "${g}the"))
        assertEquals(1 to "\uD83D\uDC7C", typedChange("$g\uD83D\uDC7B", "$g\uD83D\uDC7C"))
    }

    @Test
    fun fastFingersGoFurther() {
        assertEquals(1f, trackpadSpeed(2f), 0f)
        assertEquals(2.5f, trackpadSpeed(40f), 0f)
    }
}
