package com.ghostdesk.android

import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.remote.HidKey
import com.ghostdesk.android.remote.HidKeymap
import com.ghostdesk.android.remote.HidReports
import com.ghostdesk.android.remote.PadBits
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteWire
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class HidReportsTest {
    private fun bytes(vararg v: Int) = ByteArray(v.size) { v[it].toByte() }

    /** The bits of the input items of each report id, from the short items of the descriptor. */
    private fun inputBits(d: ByteArray): Map<Int, Int> {
        val bits = mutableMapOf<Int, Int>()
        var at = 0
        var size = 0
        var count = 0
        var id = 0
        var open = 0
        while (at < d.size) {
            val head = d[at].toInt() and 0xFF
            val length = if (head and 3 == 3) 4 else head and 3
            var value = 0
            for (i in 0 until length) value = value or ((d[at + 1 + i].toInt() and 0xFF) shl (8 * i))
            when (head and 0xFC) {
                0x74 -> size = value
                0x94 -> count = value
                0x84 -> id = value
                0x80 -> bits[id] = (bits[id] ?: 0) + size * count
                0xA0 -> open++
                0xC0 -> open--
            }
            at += 1 + length
        }
        assertEquals(0, open)
        return bits
    }

    @Test
    fun theDescriptorDescribesTheReports() {
        val sizes = HidReports.empty().associate { it.first to it.second.size * 8 }
        assertEquals(sizes, inputBits(HidReports.descriptor))
        assertEquals(listOf(64, 56, 16, 104), (1..4).map { sizes[it] })
    }

    @Test
    fun keyboardMouseAndConsumerBytes() {
        assertArrayEquals(bytes(2, 0, 4, 5, 0, 0, 0, 0), HidReports.keyboard(2, listOf(4, 5)))
        assertArrayEquals(bytes(0, 0, 1, 2, 3, 4, 5, 6), HidReports.keyboard(0, listOf(1, 2, 3, 4, 5, 6, 7)))
        assertArrayEquals(bytes(5, 0x2C, 0x01, 0xFF, 0xFF, 1, 0xFF), HidReports.mouse(5, 300, -1, 1, -1))
        assertArrayEquals(bytes(0, 0xFF, 0x7F, 0x01, 0x80, 127, 0x81), HidReports.mouse(0, 90000, -90000, 500, -500))
        assertArrayEquals(bytes(0x23, 0x02), HidReports.consumer(0x223))
    }

    @Test
    fun gamepadBytes() {
        assertArrayEquals(bytes(0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0), HidReports.gamepad(ControllerSnapshot()))
        val held = (1 shl PadBits.SOUTH) or (1 shl PadBits.NORTH) or (1 shl PadBits.START) or
            (1 shl PadBits.UP) or (1 shl PadBits.RIGHT)
        assertArrayEquals(
            // Buttons 1, 5, 12 and 9 (left trigger), hat up and right, sticks, right then left trigger.
            bytes(0x11, 0x09, 1, 0xFF, 0x7F, 0x01, 0x80, 0, 0, 0xFF, 0x7F, 0, 0xFF),
            HidReports.gamepad(ControllerSnapshot(held, 1f, -1f, 0f, 1f, lt = 1f))
        )
    }

    @Test
    fun charactersCodesAndRemoteKeys() {
        assertEquals(HidKey(0x04), HidKeymap.char('a'))
        assertEquals(HidKey(0x1D, HidKeymap.SHIFT), HidKeymap.char('Z'))
        assertEquals(HidKey(0x27), HidKeymap.char('0'))
        assertEquals(HidKey(0x1F, HidKeymap.SHIFT), HidKeymap.char('@'))
        assertEquals(HidKey(0x38, HidKeymap.SHIFT), HidKeymap.char('?'))
        assertNull(HidKeymap.char('é'))
        assertEquals(HidKey(0x2A), HidKeymap.code("Backspace", 0))
        assertEquals(HidKey(0x06, HidKeymap.CTRL), HidKeymap.code("KeyC", RemoteWire.CTRL))
        assertNull(HidKeymap.code("Nothing", 0))
        assertEquals(HidKey(0x28), HidKeymap.actionKey(RemoteAction.OK))
        assertEquals(0x224, HidKeymap.consumer(RemoteAction.BACK))
        assertNull(HidKeymap.consumer(RemoteAction.UP))
    }

    @Test
    fun printScreenModifierDomCodesAndZeroUsageFiltering() {
        assertEquals(HidKey(0x46, 0), HidKeymap.code("PrintScreen", 0))
        val expectedModifiers = mapOf(
            "ControlLeft" to HidKeymap.CTRL,
            "ShiftLeft" to HidKeymap.SHIFT,
            "AltLeft" to HidKeymap.ALT,
            "MetaLeft" to HidKeymap.META,
            "ControlRight" to HidKeymap.RIGHT_CTRL,
            "ShiftRight" to HidKeymap.RIGHT_SHIFT,
            "AltRight" to HidKeymap.RIGHT_ALT,
            "MetaRight" to HidKeymap.RIGHT_META
        )
        for ((domCode, bit) in expectedModifiers) {
            assertEquals(domCode, HidKey(0, bit), HidKeymap.code(domCode, 0))
        }
        assertEquals(
            HidKey(0, HidKeymap.RIGHT_ALT or HidKeymap.SHIFT),
            HidKeymap.code("AltRight", RemoteWire.SHIFT)
        )
        assertArrayEquals(
            bytes(HidKeymap.SHIFT, 0, 0x1A, 0, 0, 0, 0, 0),
            HidReports.keyboard(HidKeymap.SHIFT, listOf(0, 0x1A))
        )
    }
}
