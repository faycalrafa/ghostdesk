package com.ghostdesk.android.screen

import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.decode
import java.nio.ByteBuffer
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/* What goes over a channel of `screen` (C10), and its limits. */

internal const val SCREEN_SERVICE = "screen"

/** The kind of the packets with the picture. */
internal const val SCREEN_PART = 0x60
internal const val SCREEN_PART_MAX = NearbyPacket.MAX - 1 // the kind counts too
internal const val SCREEN_BYTES_MAX = 32 shl 20
internal const val SCREEN_SIDE_MAX = 16_384

/** From `accept` to the last byte, on both sides. */
internal const val SCREEN_MS = 15_000L

private const val PNG_HEAD = 33 // the signature and the whole IHDR
private val PNG_START = byteArrayOf(0x89.toByte(), 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 0x0d, 0x49, 0x48, 0x44, 0x52)

/** The size a PNG says it has; null for anything else. */
internal fun pngSize(data: ByteArray): Pair<Int, Int>? {
    if (data.size < PNG_HEAD || PNG_START.indices.any { data[it] != PNG_START[it] }) return null
    return ByteBuffer.wrap(data).run { getInt(16) to getInt(20) }
}

/** The first message: what follows. */
internal data class ScreenHeader(val width: Int, val height: Int, val bytes: Int) {
    val ok: Boolean get() = width in 1..SCREEN_SIDE_MAX && height in 1..SCREEN_SIDE_MAX && bytes in 1..SCREEN_BYTES_MAX

    fun message(): JsonObject = buildJsonObject {
        put("t", "image")
        put("type", "image/png")
        put("width", width)
        put("height", height)
        put("bytes", bytes)
    }

    companion object {
        /** Whether the JSON packet [fields] is this message at all. */
        fun isOne(fields: JsonObject): Boolean = fields.word("t") == "image"

        /** Null when it breaks the contract. */
        fun of(fields: JsonObject): ScreenHeader? {
            if (fields.word("type") != "image/png") return null
            val header = ScreenHeader(
                fields.whole("width") ?: return null, fields.whole("height") ?: return null, fields.whole("bytes") ?: return null
            )
            return header.takeIf { it.ok }
        }

        fun fields(data: ByteArray): JsonObject? = runCatching { decode(JsonObject.serializer(), String(data)) }.getOrNull()

        private fun JsonObject.word(key: String) = (this[key] as? JsonPrimitive)?.takeIf { it.isString }?.content
        private fun JsonObject.whole(key: String) = (this[key] as? JsonPrimitive)?.takeIf { !it.isString }?.content?.toIntOrNull()
    }
}
