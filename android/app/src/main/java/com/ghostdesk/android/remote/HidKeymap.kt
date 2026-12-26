package com.ghostdesk.android.remote

/* Characters, key codes and remote keys as HID usages of a keyboard with the US layout. */

/** A key of the keyboard page and the modifiers it needs. */
data class HidKey(val usage: Int, val modifiers: Int = 0)

object HidKeymap {
    const val CTRL = 0x01
    const val SHIFT = 0x02
    const val ALT = 0x04
    const val META = 0x08
    const val RIGHT_CTRL = 0x10
    const val RIGHT_SHIFT = 0x20
    const val RIGHT_ALT = 0x40
    const val RIGHT_META = 0x80

    private const val ENTER = 0x28

    private const val DIGITS = "1234567890"
    private const val SHIFTED_DIGITS = "!@#$%^&*()"

    /** Usage, the character alone and with Shift, and the code of the key. */
    private val SIGNS = listOf(
        Sign(0x2D, '-', '_', "Minus"), Sign(0x2E, '=', '+', "Equal"), Sign(0x2F, '[', '{', "BracketLeft"),
        Sign(0x30, ']', '}', "BracketRight"), Sign(0x31, '\\', '|', "Backslash"), Sign(0x33, ';', ':', "Semicolon"),
        Sign(0x34, '\'', '"', "Quote"), Sign(0x35, '`', '~', "Backquote"), Sign(0x36, ',', '<', "Comma"),
        Sign(0x37, '.', '>', "Period"), Sign(0x38, '/', '?', "Slash")
    )

    private class Sign(val usage: Int, val plain: Char, val shifted: Char, val code: String)

    private val CODES: Map<String, Int> = buildMap {
        for (i in 0..25) put("Key${'A' + i}", 0x04 + i)
        DIGITS.forEachIndexed { i, c -> put("Digit$c", 0x1E + i) }
        for (i in 1..12) put("F$i", 0x39 + i)
        for (sign in SIGNS) put(sign.code, sign.usage)
        put("Enter", ENTER)
        put("NumpadEnter", 0x58)
        put("Escape", 0x29)
        put("Backspace", 0x2A)
        put("Tab", 0x2B)
        put("Space", 0x2C)
        put("PrintScreen", 0x46)
        put("Insert", 0x49)
        put("Home", 0x4A)
        put("PageUp", 0x4B)
        put("Delete", 0x4C)
        put("End", 0x4D)
        put("PageDown", 0x4E)
        put("ArrowRight", 0x4F)
        put("ArrowLeft", 0x50)
        put("ArrowDown", 0x51)
        put("ArrowUp", 0x52)
    }

    private val MODIFIER_CODES = mapOf(
        "ControlLeft" to CTRL,
        "ShiftLeft" to SHIFT,
        "AltLeft" to ALT,
        "MetaLeft" to META,
        "ControlRight" to RIGHT_CTRL,
        "ShiftRight" to RIGHT_SHIFT,
        "AltRight" to RIGHT_ALT,
        "MetaRight" to RIGHT_META
    )

    /** Null for a character that this layout does not have. */
    fun char(c: Char): HidKey? = when {
        c in 'a'..'z' -> HidKey(0x04 + (c - 'a'))
        c in 'A'..'Z' -> HidKey(0x04 + (c - 'A'), SHIFT)
        c in DIGITS -> HidKey(0x1E + DIGITS.indexOf(c))
        c in SHIFTED_DIGITS -> HidKey(0x1E + SHIFTED_DIGITS.indexOf(c), SHIFT)
        c == ' ' -> HidKey(0x2C)
        c == '\n' -> HidKey(ENTER)
        c == '\t' -> HidKey(0x2B)
        else -> SIGNS.firstOrNull { it.plain == c }?.let { HidKey(it.usage) }
            ?: SIGNS.firstOrNull { it.shifted == c }?.let { HidKey(it.usage, SHIFT) }
    }

    /** [mods] are those of [RemoteWire]. */
    fun code(domCode: String, mods: Int): HidKey? {
        fun held(bit: Int, modifier: Int) = if (mods and bit != 0) modifier else 0
        val heldMods = held(RemoteWire.SHIFT, SHIFT) or held(RemoteWire.CTRL, CTRL) or
            held(RemoteWire.ALT, ALT) or held(RemoteWire.META, META)
        MODIFIER_CODES[domCode]?.let { return HidKey(0, it or heldMods) }
        val usage = CODES[domCode] ?: return null
        return HidKey(usage, heldMods)
    }

    /** The arrows and OK are keys of a keyboard. */
    fun actionKey(a: RemoteAction): HidKey? = when (a) {
        RemoteAction.UP -> HidKey(0x52)
        RemoteAction.DOWN -> HidKey(0x51)
        RemoteAction.LEFT -> HidKey(0x50)
        RemoteAction.RIGHT -> HidKey(0x4F)
        RemoteAction.OK -> HidKey(ENTER)
        else -> null
    }

    /** The others are consumer controls; null for those that have none. */
    fun consumer(a: RemoteAction): Int? = when (a) {
        RemoteAction.VOLUME_UP -> 0xE9
        RemoteAction.VOLUME_DOWN -> 0xEA
        RemoteAction.MUTE -> 0xE2
        RemoteAction.PLAY_PAUSE -> 0xCD
        RemoteAction.NEXT -> 0xB5
        RemoteAction.PREVIOUS -> 0xB6
        RemoteAction.STOP -> 0xB7
        RemoteAction.FORWARD -> 0xB3
        RemoteAction.REWIND -> 0xB4
        RemoteAction.HOME -> 0x223
        RemoteAction.BACK -> 0x224
        RemoteAction.MENU -> 0x40
        else -> null
    }
}
