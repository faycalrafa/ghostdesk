package com.ghostdesk.android.nearby

import java.io.InputStream
import java.nio.ByteBuffer
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/* The messages of a service channel (icm/docs/nearby-services.md, C1). */

private val serviceName = Regex("[a-z]{1,15}")

/** A service name, or a reason to end something. */
internal fun nearbyServiceWord(word: String): Boolean = serviceName.matches(word)

private fun JsonObject.args(): JsonObject = get("args") as? JsonObject ?: JsonObject(emptyMap())

/** The message that asks for a channel. */
data class NearbyServiceOpen(
    val service: String, val name: String, val device: String, val form: String = "", val user: String = "",
    val args: JsonObject = JsonObject(emptyMap())
) {
    /** Throws [NearbyException] `invalid` when other devices would refuse this. */
    fun encode(): String {
        if (!nearbyServiceWord(service)) throw NearbyException("invalid")
        val text = buildJsonObject {
            put("v", 1)
            put("type", "service")
            put("service", service)
            put("name", cleanText(name, NEARBY_NAME_MAX))
            put("device", if (device == "phone") "phone" else "desktop")
            if (form == "tv") put("form", form)
            if (user.isNotEmpty()) put("user", user)
            put("args", args)
        }.toString()
        if (text.toByteArray().size > NEARBY_FRAME_MAX) throw NearbyException("invalid")
        return text
    }

    companion object {
        fun parse(text: String): NearbyServiceOpen {
            if (text.toByteArray().size > NEARBY_FRAME_MAX) throw NearbyException("invalid")
            val fields = decode(JsonObject.serializer(), text)
            val service = fields.string("service")
            val name = fields.string("name")
            val device = fields.string("device")
            if (fields.number("v") != 1L || fields.string("type") != "service" || service == null ||
                !nearbyServiceWord(service) || name == null || device == null
            ) throw NearbyException("invalid")
            val form = (fields["form"] as? JsonPrimitive)?.takeIf { it.isString && it.content == "tv" }?.content.orEmpty()
            return NearbyServiceOpen(
                service, cleanText(name, NEARBY_NAME_MAX), if (device == "phone") "phone" else "desktop", form,
                fields.user(), fields.args()
            )
        }

        fun accept(args: JsonObject): String {
            val text = buildJsonObject { put("type", "accept"); put("args", args) }.toString()
            if (text.toByteArray().size > NEARBY_FRAME_MAX) throw NearbyException("invalid")
            return text
        }

        /** The args of an accepting answer; null when [text] is something else. */
        fun accepted(text: String): JsonObject? = try {
            decode(JsonObject.serializer(), text).takeIf { it.string("type") == "accept" }?.args()
        } catch (_: NearbyException) {
            null
        }
    }
}

/** One packet of an open channel: 4 bytes length with the kind counted, the kind, the payload. */
class NearbyPacket(val kind: Int, val data: ByteArray, val droppable: Boolean = false) {
    /** Bytes on the wire. */
    val size: Int get() = HEAD + 1 + data.size

    fun encode(): ByteArray = ByteBuffer.allocate(size).putInt(data.size + 1).put(kind.toByte()).put(data).array()

    companion object {
        const val PING = 0
        const val JSON = 1
        const val MAX = 262_144
        const val JSON_MAX = 65_536
        private const val HEAD = 4

        /** Throws [NearbyException] `invalid` for a bad length, and whatever [input] throws. */
        fun read(input: InputStream): NearbyPacket {
            val length = ByteBuffer.wrap(exactly(input, HEAD)).int
            if (length !in 1..MAX) throw NearbyException("invalid")
            val kind = exactly(input, 1)[0].toInt() and 0xFF
            return NearbyPacket(kind, exactly(input, length - 1))
        }

        private fun exactly(input: InputStream, count: Int): ByteArray {
            val buffer = ByteArray(count)
            var at = 0
            while (at < count) {
                val got = input.read(buffer, at, count - at)
                if (got < 0) throw java.io.EOFException()
                at += got
            }
            return buffer
        }
    }
}
