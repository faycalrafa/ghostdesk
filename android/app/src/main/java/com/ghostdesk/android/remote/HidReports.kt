package com.ghostdesk.android.remote

import kotlin.math.roundToInt

/* What this phone says it is over Bluetooth, and its four reports. A report does not carry its id. */

object HidReports {
    const val KEYBOARD = 1
    const val MOUSE = 2
    const val CONSUMER = 3
    const val GAMEPAD = 4

    private const val HAT_REST = 8
    private const val TRIGGER_PRESSED = 0.5f

    private fun bytes(hex: String): ByteArray =
        hex.split(' ', '\n').filter { it.isNotBlank() }.map { it.toInt(16).toByte() }.toByteArray()

    val descriptor: ByteArray = bytes(
        """
        05 01 09 06 A1 01 85 01
        05 07 19 E0 29 E7 15 00 25 01 75 01 95 08 81 02
        95 01 75 08 81 01
        95 06 75 08 15 00 26 FF 00 05 07 19 00 2A FF 00 81 00
        C0
        05 01 09 02 A1 01 85 02 09 01 A1 00
        05 09 19 01 29 03 15 00 25 01 95 03 75 01 81 02
        95 01 75 05 81 01
        05 01 09 30 09 31 16 01 80 26 FF 7F 75 10 95 02 81 06
        09 38 15 81 25 7F 75 08 95 01 81 06
        05 0C 0A 38 02 95 01 81 06
        C0 C0
        05 0C 09 01 A1 01 85 03
        15 00 26 FF 03 19 00 2A FF 03 75 10 95 01 81 00
        C0
        05 01 09 05 A1 01 85 04
        05 09 19 01 29 10 15 00 25 01 75 01 95 10 81 02
        05 01 09 39 15 00 25 07 35 00 46 3B 01 65 14 75 04 95 01 81 42
        65 00 45 00 75 04 95 01 81 01
        09 30 09 31 09 32 09 35 16 01 80 26 FF 7F 75 10 95 04 81 02
        05 02 09 C4 09 C5 15 00 26 FF 00 75 08 95 02 81 02
        C0
        """.trimIndent()
    )

    private fun low(v: Int): Byte = v.toByte()
    private fun high(v: Int): Byte = (v shr 8).toByte()

    /** 8 bytes: modifiers, nothing, and up to six keys that are down. */
    fun keyboard(modifiers: Int, usages: List<Int>): ByteArray = ByteArray(8).also { report ->
        report[0] = low(modifiers)
        usages.filter { it != 0 }.take(6).forEachIndexed { i, usage -> report[2 + i] = low(usage) }
    }

    /** Buttons left, right, middle in bits 0 to 2. Positive is right and down; [wheel] is up, [pan] right. */
    fun mouse(buttons: Int, dx: Int = 0, dy: Int = 0, wheel: Int = 0, pan: Int = 0): ByteArray {
        val x = dx.coerceIn(-32767, 32767)
        val y = dy.coerceIn(-32767, 32767)
        return byteArrayOf(
            low(buttons and 7), low(x), high(x), low(y), high(y),
            low(wheel.coerceIn(-127, 127)), low(pan.coerceIn(-127, 127))
        )
    }

    /** One usage of the consumer page, 0 for none. */
    fun consumer(usage: Int): ByteArray = byteArrayOf(low(usage), high(usage))

    /** The HID button, counted from 0, of each bit of [PadBits]: the order in which Linux and Android read them. */
    private val PAD_BUTTONS = mapOf(
        PadBits.SOUTH to 0, PadBits.EAST to 1, PadBits.WEST to 3, PadBits.NORTH to 4, PadBits.L1 to 6,
        PadBits.R1 to 7, PadBits.SELECT to 10, PadBits.START to 11, PadBits.GUIDE to 12, PadBits.L3 to 13,
        PadBits.R3 to 14
    )

    /** Clockwise from 0 for up; 8 for nothing. */
    private fun hat(buttons: Int): Int {
        fun held(bit: Int) = if (buttons and (1 shl bit) != 0) 1 else 0
        val x = held(PadBits.RIGHT) - held(PadBits.LEFT)
        val y = held(PadBits.DOWN) - held(PadBits.UP)
        return when {
            y < 0 -> if (x > 0) 1 else if (x < 0) 7 else 0
            y > 0 -> if (x > 0) 3 else if (x < 0) 5 else 4
            x > 0 -> 2
            x < 0 -> 6
            else -> HAT_REST
        }
    }

    /** 13 bytes: buttons, hat, left stick as X and Y, right stick as Z and Rz, right and left trigger. */
    fun gamepad(s: ControllerSnapshot): ByteArray {
        var buttons = 0
        for ((bit, button) in PAD_BUTTONS) if (s.buttons and (1 shl bit) != 0) buttons = buttons or (1 shl button)
        // The triggers are also buttons 9 and 10, for games that read only buttons.
        if (s.lt >= TRIGGER_PRESSED) buttons = buttons or (1 shl 8)
        if (s.rt >= TRIGGER_PRESSED) buttons = buttons or (1 shl 9)
        val report = ByteArray(13)
        report[0] = low(buttons)
        report[1] = high(buttons)
        report[2] = low(hat(s.buttons))
        listOf(s.lx, s.ly, s.rx, s.ry).forEachIndexed { i, v ->
            val axis = (v * 32767).roundToInt().coerceIn(-32767, 32767)
            report[3 + i * 2] = low(axis)
            report[4 + i * 2] = high(axis)
        }
        report[11] = low((s.rt * 255).roundToInt().coerceIn(0, 255))
        report[12] = low((s.lt * 255).roundToInt().coerceIn(0, 255))
        return report
    }

    /** Every report with nothing pressed. */
    fun empty(): List<Pair<Int, ByteArray>> = listOf(
        KEYBOARD to keyboard(0, emptyList()), MOUSE to mouse(0), CONSUMER to consumer(0),
        GAMEPAD to gamepad(ControllerSnapshot())
    )
}
