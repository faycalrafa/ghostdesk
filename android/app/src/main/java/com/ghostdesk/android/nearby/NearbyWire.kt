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
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonDecoder
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

const val NEARBY_FRAME_MAX = 65_536
const val NEARBY_FILES_MAX = 256
const val NEARBY_FILE_NAME_MAX = 255
const val NEARBY_NAME_MAX = 63
const val NEARBY_SIZE_MAX = (1L shl 53) - 1

/** Why something did not happen: a reason of the protocol, or `unreachable`, `connection`, `identity`. */
class NearbyException(val reason: String, cause: Throwable? = null) : Exception(reason, cause)

private val json = Json { ignoreUnknownKeys = true }
private val reasons =
    setOf("declined", "timeout", "busy", "limit", "space", "hidden", "invalid", "size", "storage", "nopasskey", "passkey", "unavailable",
        "unpaired", "off", "full", "permission", "slow", "radio", "missing", "paused", "changed")

private val TID_HEX = Regex("^[0-9a-f]{16}$")

/** Only digits: kotlinx alone would also take `"5"` and `5e0`, which other devices refuse. */
private object WholeNumber : KSerializer<Long> {
    override val descriptor = PrimitiveSerialDescriptor("NearbyWholeNumber", PrimitiveKind.LONG)
    override fun serialize(encoder: Encoder, value: Long) = encoder.encodeLong(value)
    override fun deserialize(decoder: Decoder): Long {
        val value = (decoder as JsonDecoder).decodeJsonElement() as? JsonPrimitive
        return value?.wholeNumber() ?: throw SerializationException("not a whole number")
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
    @EncodeDefault val type: String = "offer",
    /** Left out when there is no account. */
    val user: String = "",
    /** 16 hex digits for R27 resumable transfers, or empty. */
    val tid: String = ""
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
        if (tid.isNotEmpty() && !TID_HEX.matches(tid)) throw NearbyException("invalid")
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
            val user = (offer.user as? JsonPrimitive)?.takeIf(JsonPrimitive::isString)?.content?.let(::nearbyUser).orEmpty()
            val tid = (offer.tid as? JsonPrimitive)?.takeIf(JsonPrimitive::isString)?.content.orEmpty()
            return NearbyOffer(offer.name, offer.device, offer.files, offer.v, offer.type, user, tid).checked()
        }
    }

    @Serializable
    private class Fields(
        @Serializable(WholeNumber::class) val v: Long,
        val type: String,
        val name: String,
        val device: String,
        val files: List<NearbyFile>,
        val user: JsonElement? = null,
        val tid: JsonElement? = null
    )
}

/** A receiver's answer. [reason] is empty when missing or unknown. */
@Serializable
data class NearbyReply(
    val type: String,
    val reason: String? = null,
    @Serializable(WholeNumber::class) val saved: Long? = null,
    @Serializable(WholeNumber::class) val file: Long? = null,
    @Serializable(WholeNumber::class) val at: Long? = null
) {
    fun encode(): String = json.encodeToString(serializer(), this)

    companion object {
        val accept = NearbyReply("accept")
        fun acceptAt(file: Int, at: Long) = NearbyReply("accept", file = file.toLong(), at = at)
        fun refuse(reason: String) = NearbyReply("refuse", reason)
        fun error(reason: String) = NearbyReply("error", reason)
        fun done(saved: Int) = NearbyReply("done", saved = saved.toLong())

        fun parse(text: String): NearbyReply {
            val reply = decode(serializer(), text)
            return when (reply.type) {
                "accept" -> if (reply.file != null || reply.at != null) {
                    val f = reply.file ?: throw NearbyException("invalid")
                    val a = reply.at ?: throw NearbyException("invalid")
                    if (f < 0 || a < 0) throw NearbyException("invalid")
                    NearbyReply("accept", file = f, at = a)
                } else accept
                "refuse", "error" -> NearbyReply(reply.type, reply.reason.takeIf { it in reasons }.orEmpty())
                "done" -> NearbyReply("done", saved = reply.saved ?: throw NearbyException("invalid"))
                else -> throw NearbyException("invalid")
            }
        }
    }
}

const val NEARBY_HELLO_IPS_MAX = 8
const val NEARBY_HELLO_PEERS_MAX = 16
const val NEARBY_PEER_IPS_MAX = 4

/** One online peer endpoint advertised for mesh discovery (port + LAN/Tailscale IPv4s). */
data class NearbyPeerHint(val port: Int, val ips: List<String>)

/**
 * Asks who a device is, or answers that. [port] is where the asker can be reached; it is 0 unless the asker told
 * its name, type and port, and then [name] and [device] are empty. An answer has both and no port.
 * Optional [ips] and [peers] carry LAN/Tailscale IPv4s for mesh peer discovery.
 */
data class NearbyHello(
    val name: String = "",
    val device: String = "",
    val port: Int = 0,
    val user: String = "",
    val ips: List<String> = emptyList(),
    val peers: List<NearbyPeerHint> = emptyList()
) {
    fun encode(answer: Boolean = false): String = buildJsonObject {
        if (!answer) put("v", 1)
        put("type", "hello")
        if (answer || port != 0) {
            put("name", cleanText(name, NEARBY_NAME_MAX))
            put("device", if (device == "phone") "phone" else "desktop")
            if (user.isNotEmpty()) put("user", user)
            if (!answer) put("port", port)
            val ownIps = ips.filter(::isShareableIpv4).distinct().take(NEARBY_HELLO_IPS_MAX)
            if (ownIps.isNotEmpty()) put("ips", buildJsonArray { ownIps.forEach { add(JsonPrimitive(it)) } })
            val validPeers = peers.mapNotNull { hint ->
                val list = hint.ips.filter(::isShareableIpv4).distinct().take(NEARBY_PEER_IPS_MAX)
                if (hint.port in 1..65535 && list.isNotEmpty()) NearbyPeerHint(hint.port, list) else null
            }.take(NEARBY_HELLO_PEERS_MAX)
            if (validPeers.isNotEmpty()) {
                put("peers", buildJsonArray {
                    for (hint in validPeers) {
                        add(buildJsonObject {
                            put("port", hint.port)
                            put("ips", buildJsonArray { hint.ips.forEach { add(JsonPrimitive(it)) } })
                        })
                    }
                })
            }
        }
    }.toString()

    companion object {
        /** Whether [text] claims to be a hello; [parse] still has to agree. */
        fun isHello(text: String): Boolean = messageType(text) == "hello"

        fun parse(text: String, answer: Boolean = false): NearbyHello {
            val fields = decode(JsonObject.serializer(), text)
            val name = fields.string("name")?.let { cleanText(it, NEARBY_NAME_MAX) }
            val device = fields.string("device")?.let { if (it == "phone") "phone" else "desktop" }
            val port = if (answer) null else fields.number("port")
            if (fields.string("type") != "hello" || !answer && fields.number("v") != 1L) throw NearbyException("invalid")
            if (port != null && port !in 1..65535) throw NearbyException("invalid")
            if (name != null && device != null && (answer || port != null)) {
                return NearbyHello(
                    name, device, port?.toInt() ?: 0, fields.user(),
                    parseIpArray(fields["ips"], NEARBY_HELLO_IPS_MAX),
                    parsePeerHints(fields["peers"])
                )
            }
            if (answer) throw NearbyException("invalid")
            return NearbyHello() // part of an introduction is none
        }

        private fun parseIpArray(element: JsonElement?, max: Int): List<String> {
            val array = element as? JsonArray ?: return emptyList()
            val out = LinkedHashSet<String>()
            for (item in array) {
                val ip = (item as? JsonPrimitive)?.takeIf(JsonPrimitive::isString)?.content ?: continue
                if (isShareableIpv4(ip)) {
                    out.add(ip)
                    if (out.size >= max) break
                }
            }
            return out.toList()
        }

        private fun parsePeerHints(element: JsonElement?): List<NearbyPeerHint> {
            val array = element as? JsonArray ?: return emptyList()
            val out = mutableListOf<NearbyPeerHint>()
            for (item in array) {
                val obj = item as? JsonObject ?: continue
                val port = (obj["port"] as? JsonPrimitive)?.wholeNumber()?.takeIf { it in 1..65535 }?.toInt() ?: continue
                val ips = parseIpArray(obj["ips"], NEARBY_PEER_IPS_MAX)
                if (ips.isNotEmpty()) {
                    out.add(NearbyPeerHint(port, ips))
                    if (out.size >= NEARBY_HELLO_PEERS_MAX) break
                }
            }
            return out
        }
    }
}

/** What kind of message [text] claims to be; null when it is none at all. */
internal fun messageType(text: String): String? = try {
    decode(JsonObject.serializer(), text).string("type")
} catch (_: NearbyException) {
    null
}

internal fun JsonObject.string(key: String): String? = get(key)?.let {
    (it as? JsonPrimitive)?.takeIf(JsonPrimitive::isString)?.content ?: throw NearbyException("invalid")
}

/** The "user" field of a message; empty when absent or invalid, which never spoils the message. */
internal fun JsonObject.user(): String =
    (get("user") as? JsonPrimitive)?.takeIf(JsonPrimitive::isString)?.content?.let(::nearbyUser).orEmpty()

internal fun JsonObject.number(key: String): Long? = get(key)?.let {
    (it as? JsonPrimitive)?.wholeNumber() ?: throw NearbyException("invalid")
}

private fun JsonPrimitive.wholeNumber(): Long? =
    takeIf { !it.isString && it.content.all { c -> c in '0'..'9' } }?.content?.toLongOrNull()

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

internal fun <T> decode(serializer: KSerializer<T>, text: String): T = try {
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
internal fun cleanText(text: String, maxBytes: Int): String {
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
        "Lightsout"
    }
}
