package com.ghostdesk.android.nearby

import java.security.MessageDigest
import java.security.SecureRandom
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/* The messages of pairing. */

internal const val NEARBY_HASH_LEN = 32

internal fun nearbyHash(vararg parts: ByteArray): ByteArray =
    MessageDigest.getInstance("SHA-256").run { parts.forEach(::update); digest() }

internal fun nearbyRandom(size: Int): ByteArray = ByteArray(size).also(SecureRandom()::nextBytes)

internal fun ByteArray.toHex(): String = joinToString("") { "%02x".format(it) }

/** Exactly [size] bytes in lowercase, so that every value has one spelling; otherwise null. */
internal fun String.hexBytes(size: Int): ByteArray? =
    if (length != size * 2 || any { it !in '0'..'9' && it !in 'a'..'f' }) null
    else ByteArray(size) { substring(it * 2, it * 2 + 2).toInt(16).toByte() }

private fun JsonObject.bytes(key: String, size: Int): ByteArray =
    string(key)?.hexBytes(size) ?: throw NearbyException("invalid")

/**
 * Asks to pair. [a] is there with the method `account`; without it, the method was one of 1.9, which is refused.
 * [user] is empty when the device has no account.
 */
internal class NearbyPairAsk(val name: String, val device: String, val a: ByteArray?, val user: String = "") {
    fun encode(): String = buildJsonObject {
        put("v", 1)
        put("type", "pair")
        put("name", cleanText(name, NEARBY_NAME_MAX))
        put("device", if (device == "phone") "phone" else "desktop")
        if (user.isNotEmpty()) put("user", user)
        put("method", "account")
        put("a", requireNotNull(a).toHex())
    }.toString()

    companion object {
        /** Whether [text] claims to be one; [parse] still has to agree. */
        fun isPair(text: String): Boolean = messageType(text) == "pair"

        fun parse(text: String): NearbyPairAsk {
            val fields = decode(JsonObject.serializer(), text)
            if (fields.number("v") != 1L || fields.string("type") != "pair") throw NearbyException("invalid")
            val name = cleanText(fields.string("name") ?: throw NearbyException("invalid"), NEARBY_NAME_MAX)
            val device = if ((fields.string("device") ?: throw NearbyException("invalid")) == "phone") "phone" else "desktop"
            val a = when (fields.string("method")) {
                "account" -> fields.bytes("a", NEARBY_SRP_LEN)
                "compare", "passkey" -> null
                else -> throw NearbyException("invalid")
            }
            return NearbyPairAsk(name, device, a, fields.user())
        }
    }
}

/** Every later message. [hash] holds the proof. */
internal class NearbyStep(
    val kind: Kind, val hash: ByteArray = none, val salt: ByteArray = none, val b: ByteArray = none
) {
    /** [field] is what the message calls [hash]. */
    enum class Kind(val type: String, val field: String? = null) {
        CHALLENGE("challenge"), PROOF("proof", "proof"), PAIRED("paired", "proof")
    }
    fun encode(): String = buildJsonObject {
        put("type", kind.type)
        kind.field?.let { put(it, hash.toHex()) }
        if (kind == Kind.CHALLENGE) {
            put("salt", salt.toHex())
            put("b", b.toHex())
        }
    }.toString()

    companion object {
        private val none = ByteArray(0)

        fun parse(text: String): NearbyStep {
            val fields = decode(JsonObject.serializer(), text)
            val kind = Kind.entries.find { it.type == fields.string("type") } ?: throw NearbyException("invalid")
            val hash = kind.field?.let { fields.bytes(it, NEARBY_HASH_LEN) } ?: none
            if (kind != Kind.CHALLENGE) return NearbyStep(kind, hash)
            return NearbyStep(kind, hash, fields.bytes("salt", NEARBY_SALT_LEN), fields.bytes("b", NEARBY_SRP_LEN))
        }
    }
}
