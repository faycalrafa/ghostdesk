package com.ghostdesk.android.nearby

import java.io.EOFException
import java.io.InputStream
import java.io.OutputStream
import java.nio.ByteBuffer
import java.nio.CharBuffer
import java.nio.charset.CharacterCodingException
import kotlinx.serialization.EncodeDefault
import kotlinx.serialization.ExperimentalSerializationApi
import kotlinx.serialization.KSerializer
import kotlinx.serialization.Serializable
import kotlinx.serialization.SerializationException
import kotlinx.serialization.descriptors.PrimitiveKind
import kotlinx.serialization.descriptors.PrimitiveSerialDescriptor
import kotlinx.serialization.encoding.Decoder
import kotlinx.serialization.encoding.Encoder
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonDecoder
import kotlinx.serialization.json.JsonPrimitive

const val NEARBY_FRAME_MAX = 65_536
const val NEARBY_FILES_MAX = 256
const val NEARBY_FILE_NAME_MAX = 255
const val NEARBY_NAME_MAX = 63
const val NEARBY_SIZE_MAX = (1L shl 53) - 1

/** Why something did not happen: a reason of the protocol, or `unreachable`, `connection`, `identity`. */
class NearbyException(val reason: String, cause: Throwable? = null) : Exception(reason, cause)

private val json = Json { ignoreUnknownKeys = true }
private val reasons =
    setOf("declined", "timeout", "busy", "limit", "space", "hidden", "invalid", "size", "storage")

/** Only digits: kotlinx alone would also take `"5"` and `5e0`, which other devices refuse. */
private object WholeNumber : KSerializer<Long> {
    override val descriptor = PrimitiveSerialDescriptor("NearbyWholeNumber", PrimitiveKind.LONG)
    override fun serialize(encoder: Encoder, value: Long) = encoder.encodeLong(value)
    override fun deserialize(decoder: Decoder): Long {
        val value = (decoder as JsonDecoder).decodeJsonElement() as? JsonPrimitive
        return value?.takeIf { !it.isString && it.content.all { c -> c in '0'..'9' } }?.content?.toLongOrNull()
            ?: throw SerializationException("not a whole number")
    }
}

@Serializable
data class NearbyFile(val name: String, @Serializable(WholeNumber::class) val size: Long)

/** What a sender asks. Parsed ones are within every limit and free of control characters. */
@OptIn(ExperimentalSerializationApi::class)
@Serializable
data class NearbyOffer(
    val name: String,
    val device: String,
    val files: List<NearbyFile>,
    @EncodeDefault @Serializable(WholeNumber::class) val v: Long = 1,
    @EncodeDefault val type: String = "offer"
) {
    val total: Long get() = files.sumOf { it.size }

    /** Throws [NearbyException] `invalid` when other devices would refuse this. */
    fun encode(): String {
        val text = json.encodeToString(serializer(), checked())
        if (text.toByteArray().size > NEARBY_FRAME_MAX) throw NearbyException("invalid")
        return text
    }

    private fun checked(): NearbyOffer {
        if (v != 1L || type != "offer" || files.size !in 1..NEARBY_FILES_MAX) throw NearbyException("invalid")
        var sum = 0L
        for (file in files) {
            if (file.size !in 0..NEARBY_SIZE_MAX - sum) throw NearbyException("invalid")
            sum += file.size
        }
        return copy(
            name = cleanText(name, NEARBY_NAME_MAX),
            device = if (device == "phone") "phone" else "desktop",
            files = files.map { it.copy(name = cleanText(it.name, NEARBY_FILE_NAME_MAX)) }
        )
    }

    companion object {
        fun parse(text: String): NearbyOffer {
            // Neither may be left out, though both have a default here.
            val offer = decode(Fields.serializer(), text)
            return NearbyOffer(offer.name, offer.device, offer.files, offer.v, offer.type).checked()
        }
    }

    @Serializable
    private class Fields(
        @Serializable(WholeNumber::class) val v: Long,
        val type: String,
        val name: String,
        val device: String,
        val files: List<NearbyFile>
    )
}

/** A receiver's answer. [reason] is empty when missing or unknown. */
@Serializable
data class NearbyReply(
    val type: String,
    val reason: String? = null,
    @Serializable(WholeNumber::class) val saved: Long? = null
) {
    fun encode(): String = json.encodeToString(serializer(), this)

    companion object {
        val accept = NearbyReply("accept")
        fun refuse(reason: String) = NearbyReply("refuse", reason)
        fun error(reason: String) = NearbyReply("error", reason)
        fun done(saved: Int) = NearbyReply("done", saved = saved.toLong())

        fun parse(text: String): NearbyReply {
            val reply = decode(serializer(), text)
            return when (reply.type) {
                "accept" -> accept
                "refuse", "error" -> NearbyReply(reply.type, reply.reason.takeIf { it in reasons }.orEmpty())
                "done" -> NearbyReply("done", saved = reply.saved ?: throw NearbyException("invalid"))
                else -> throw NearbyException("invalid")
            }
        }
    }
}

/** Levels of lists and objects. An offer has three; a later version may add some. */
private const val DEPTH_MAX = 8

/** The parser follows nested lists until its thread has no stack left, which would end the whole app. */
private fun tooDeep(text: String): Boolean {
    var depth = 0
    var quoted = false
    var at = 0
    while (at < text.length) {
        when (text[at]) {
            '\\' -> if (quoted) at++
            '"' -> quoted = !quoted
            '[', '{' -> if (!quoted && ++depth > DEPTH_MAX) return true
            ']', '}' -> if (!quoted && depth > 0) depth--
        }
        at++
    }
    return false
}

private fun <T> decode(serializer: KSerializer<T>, text: String): T = try {
    if (tooDeep(text)) throw NearbyException("invalid")
    json.decodeFromString(serializer, text)
} catch (e: IllegalArgumentException) { // SerializationException is one
    throw NearbyException("invalid", e)
}

/** Reads one frame. Throws [NearbyException] `invalid` for a bad length or text that is not UTF-8. */
fun readFrame(input: InputStream): String {
    val length = ByteBuffer.wrap(readExactly(input, 4)).int
    if (length !in 1..NEARBY_FRAME_MAX) throw NearbyException("invalid")
    return try {
        Charsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(readExactly(input, length))).toString()
    } catch (e: CharacterCodingException) {
        throw NearbyException("invalid", e)
    }
}

fun writeFrame(output: OutputStream, text: String) {
    val body = text.toByteArray()
    if (body.size !in 1..NEARBY_FRAME_MAX) throw NearbyException("invalid")
    output.write(ByteBuffer.allocate(4 + body.size).putInt(body.size).put(body).array())
    output.flush()
}

private fun readExactly(input: InputStream, count: Int): ByteArray {
    val buffer = ByteArray(count)
    var at = 0
    while (at < count) {
        val got = input.read(buffer, at, count - at)
        if (got < 0) throw EOFException()
        at += got
    }
    return buffer
}

/** [text] with control characters replaced; refused when empty, too long or not valid Unicode. */
private fun cleanText(text: String, maxBytes: Int): String {
    val size = try {
        Charsets.UTF_8.newEncoder().encode(CharBuffer.wrap(text)).remaining()
    } catch (e: CharacterCodingException) {
        throw NearbyException("invalid", e)
    }
    if (size !in 1..maxBytes) throw NearbyException("invalid")
    return text.map { if (it.isISOControl()) '_' else it }.joinToString("")
}

/** This device's name as others accept it: at most 63 bytes, cut between characters. */
fun nearbyName(name: String): String {
    var cut = name
    while (cut.toByteArray().size > NEARBY_NAME_MAX) {
        cut = cut.substring(0, cut.offsetByCodePoints(cut.length, -1))
    }
    return try {
        cleanText(cut, NEARBY_NAME_MAX)
    } catch (_: NearbyException) {
        "GhostDesk"
    }
}
