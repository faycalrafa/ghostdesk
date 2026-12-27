package com.ghostdesk.android.remote

import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.roundToInt

/* The packets of the service `remote` (icm/docs/nearby-services.md, C5), as gd_remote_wire.c reads them. */

enum class RemoteAction(val code: Int) {
    UP(1), DOWN(2), LEFT(3), RIGHT(4), OK(5), BACK(6), HOME(7), MENU(8), VOLUME_UP(9), VOLUME_DOWN(10), MUTE(11),
    PLAY_PAUSE(12), NEXT(13), PREVIOUS(14), STOP(15), FORWARD(16), REWIND(17), RECENT(18), POWER(19)
}

class RemotePacket(val kind: Int, val data: ByteArray) {
    /** May give way to a newer one when the connection does not keep up. */
    val droppable: Boolean get() = kind == RemoteWire.MOVE || kind == RemoteWire.SCROLL || kind == RemoteWire.PAD_STATE ||
        kind == RemoteWire.POINT && data.firstOrNull()?.toInt() == 0
}

object RemoteWire {
    const val ACTION = 0x10
    const val MOVE = 0x11
    const val BUTTON = 0x12
    const val SCROLL = 0x13
    const val TEXT = 0x14
    const val KEY = 0x15
    const val POINT = 0x16
    const val PAD_CONNECT = 0x20
    const val PAD_STATE = 0x21
    const val PAD_DISCONNECT = 0x22

    const val SHIFT = 1
    const val CTRL = 2
    const val ALT = 4
    const val META = 8

    private const val TEXT_MAX = 1024
    private const val CODE_MAX = 24

    private fun flag(down: Boolean): Byte = if (down) 1 else 0

    private fun vector(kind: Int, dx: Int, dy: Int): RemotePacket {
        fun clamp(v: Int) = v.coerceIn(-32768, 32767).toShort()
        return RemotePacket(kind, ByteBuffer.allocate(4).putShort(clamp(dx)).putShort(clamp(dy)).array())
    }

    fun action(a: RemoteAction, down: Boolean) = RemotePacket(ACTION, byteArrayOf(a.code.toByte(), flag(down)))
    fun move(dx: Int, dy: Int) = vector(MOVE, dx, dy)

    /** 0 left, 1 middle, 2 right. */
    fun button(i: Int, down: Boolean) = RemotePacket(BUTTON, byteArrayOf(i.toByte(), flag(down)))

    /** Positive is right and down; 120 is one notch. */
    fun scroll(dx: Int, dy: Int) = vector(SCROLL, dx, dy)

    /** A place on the shared picture, [x] and [y] as parts of 65 535; [phase] 0 move, 1 down, 2 up. */
    fun point(phase: Int, x: Int, y: Int): RemotePacket {
        fun part(v: Int) = v.coerceIn(0, 65535).toShort()
        return RemotePacket(POINT, ByteBuffer.allocate(5).put(phase.toByte()).putShort(part(x)).putShort(part(y)).array())
    }

    /** One packet for each 1 024 bytes, cut between characters. */
    fun text(s: String): List<RemotePacket> {
        val packets = mutableListOf<RemotePacket>()
        val bytes = java.io.ByteArrayOutputStream()
        fun end() {
            if (bytes.size() > 0) packets += RemotePacket(TEXT, bytes.toByteArray())
            bytes.reset()
        }
        var at = 0
        while (at < s.length) {
            val point = s.codePointAt(at)
            at += Character.charCount(point)
            // NUL and half of a pair are not text.
            if (point == 0 || point in 0xD800..0xDFFF) continue
            val next = String(Character.toChars(point)).toByteArray()
            if (bytes.size() + next.size > TEXT_MAX) end()
            bytes.write(next)
        }
        end()
        return packets
    }

    /** Null for a code that the packet cannot carry. */
    fun key(domCode: String, mods: Int, down: Boolean): RemotePacket? {
        if (domCode.length !in 1..CODE_MAX || domCode.any { it !in '!'..'~' }) return null
        return RemotePacket(KEY, byteArrayOf(flag(down), (mods and 15).toByte()) + domCode.toByteArray())
    }

    /* The gamepad messages of the viewer, first byte included, little-endian. */

    /** 1 Xbox, 2 PlayStation. */
    fun padConnect(type: Int) = RemotePacket(PAD_CONNECT, byteArrayOf(PAD_CONNECT.toByte(), type.toByte()))

    fun padState(seq: Int, s: ControllerSnapshot): RemotePacket {
        fun axis(v: Float) = (v * 32767).roundToInt().coerceIn(-32768, 32767).toShort()
        fun trigger(v: Float) = (v * 255).roundToInt().coerceIn(0, 255).toByte()
        val bytes = ByteBuffer.allocate(17).order(ByteOrder.LITTLE_ENDIAN)
            .put(PAD_STATE.toByte()).putInt(seq).putShort((s.buttons and 0x7FFF).toShort())
            .putShort(axis(s.lx)).putShort(axis(s.ly)).putShort(axis(s.rx)).putShort(axis(s.ry))
            .put(trigger(s.lt)).put(trigger(s.rt))
        return RemotePacket(PAD_STATE, bytes.array())
    }

    fun padDisconnect() = RemotePacket(PAD_DISCONNECT, byteArrayOf(PAD_DISCONNECT.toByte()))
}
