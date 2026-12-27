package com.ghostdesk.android.nearby

import java.math.BigInteger
import java.security.AlgorithmParameters
import java.security.KeyFactory
import java.security.KeyPairGenerator
import java.security.MessageDigest
import java.security.PrivateKey
import java.security.PublicKey
import java.security.Signature
import java.security.interfaces.ECPrivateKey
import java.security.interfaces.ECPublicKey
import java.security.spec.ECFieldFp
import java.security.spec.ECGenParameterSpec
import java.security.spec.ECParameterSpec
import java.security.spec.ECPoint
import java.security.spec.ECPrivateKeySpec
import java.security.spec.ECPublicKeySpec
import javax.crypto.KeyAgreement
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.longOrNull

/* The public card of a person, and the P-256 work behind it. The same rules as in tr_card.c. */

internal const val PERSON_WAS_MAX = 4
internal const val PERSON_DEVICES_MAX = 64
internal const val PERSON_AT_MAX = 1L shl 53
internal const val PERSON_NO_NAME = "Lightsout"
private const val NAME_BYTES = 63

/** An earlier key: [sig] is by [key] and says that it moved [to]. All lower-case hex. */
@Serializable
data class PersonMove(val key: String, val to: String, val sig: String)

@Serializable
data class PersonCard(
    val key: String, val name: String, val at: Long, val devices: List<String>, val was: List<PersonMove>, val sig: String
) {
    /** The person id. */
    val id: String get() = personId(key)

    fun names(id: String): Boolean = id in devices

    /** Whether this card may take the place of [stored]. Both must be parsed or issued ones. */
    fun replaces(stored: PersonCard): Boolean =
        if (key == stored.key) at > stored.at
        // Forward only: this one proves the stored key, which never left this one.
        else was.any { it.key == stored.key } && stored.was.none { it.key == key }

    /** The bytes that [sig] covers. */
    internal fun signed(): ByteArray = "lightsout-card-v1\n$key\n$name\n$at\n${devices.joinToString(",")}".toByteArray()

    companion object {
        /**
         * A card from anybody: null unless every field has its form and the signature and every `was` verify. Whether the
         * sender is in it is for [names].
         */
        fun parse(v: JsonObject): PersonCard? {
            if (v.size != 6) return null
            val key = v["key"].hex(KEY_HEX, KEY_HEX) ?: return null
            val name = v["name"].text()?.takeIf(::personNameOk) ?: return null
            val at = (v["at"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull
            if (at == null || at !in 0..PERSON_AT_MAX) return null
            val devices = (v["devices"] as? JsonArray)?.map { it.hex(32, 32) ?: return null } ?: return null
            if (devices.size !in 1..PERSON_DEVICES_MAX || devices.zipWithNext().any { it.first >= it.second }) return null
            val was = moves(v["was"], key) ?: return null
            val card = PersonCard(key, name, at, devices, was, v["sig"].hex(SIG_HEX_MIN, SIG_HEX_MAX) ?: return null)
            return card.takeIf { PersonKeys.verify(key, card.sig, card.signed()) && was.all(PersonKeys::moveValid) }
        }

        /** Each key once, and each `to` is a later key: the chain ends at [present]. */
        private fun moves(v: JsonElement?, present: String): List<PersonMove>? {
            if (v !is JsonArray || v.size > PERSON_WAS_MAX) return null
            val was = v.map {
                if (it !is JsonObject || it.size != 3) return null
                PersonMove(
                    it["key"].hex(KEY_HEX, KEY_HEX) ?: return null, it["to"].hex(KEY_HEX, KEY_HEX) ?: return null,
                    it["sig"].hex(SIG_HEX_MIN, SIG_HEX_MAX) ?: return null
                )
            }
            was.forEachIndexed { i, move ->
                val later = was.drop(i + 1).map { it.key }
                if (move.key == present || move.key in later || move.to != present && move.to !in later) return null
            }
            return was
        }
    }
}

private const val KEY_HEX = 130
private const val SIG_HEX_MIN = 16
private const val SIG_HEX_MAX = 144

internal fun personHex(s: String, min: Int, max: Int): Boolean =
    s.length in min..max && s.length % 2 == 0 && s.all { it in '0'..'9' || it in 'a'..'f' }

private fun JsonElement?.text(): String? = (this as? JsonPrimitive)?.takeIf { it.isString }?.content

private fun JsonElement?.hex(min: Int, max: Int): String? = text()?.takeIf { personHex(it, min, max) }

private fun lineSafe(c: Int) = c >= 0x20 && c !in 0x7F..0x9F && c !in 0xD800..0xDFFF && c != 0x2028 && c != 0x2029

/** 1 to 63 bytes on one line, without control characters. */
private fun personNameOk(name: String): Boolean =
    name.codePoints().toArray().all(::lineSafe) && name.toByteArray().size in 1..NAME_BYTES

/** A name as a card holds it: at most 63 bytes, never empty. */
internal fun personName(given: String): String {
    val out = StringBuilder()
    var bytes = 0
    for (c in given.codePoints().toArray()) {
        if (!lineSafe(c) || out.isEmpty() && c == ' '.code) continue
        val size = if (c < 0x80) 1 else if (c < 0x800) 2 else if (c < 0x10000) 3 else 4
        if (bytes + size > NAME_BYTES) break
        out.appendCodePoint(c)
        bytes += size
    }
    return out.toString().trimEnd(' ').ifEmpty { PERSON_NO_NAME }
}

/** The person id of a key: the start of the SHA-256 of its point. */
internal fun personId(key: String): String =
    MessageDigest.getInstance("SHA-256").digest(PersonKeys.bytes(key)).copyOf(16).toHex()

/** P-256 in software: the key of a person is shared between devices, so it cannot live in the Android Keystore. */
internal object PersonKeys {
    private val curve: ECParameterSpec by lazy {
        AlgorithmParameters.getInstance("EC").run {
            init(ECGenParameterSpec("secp256r1"))
            getParameterSpec(ECParameterSpec::class.java)
        }
    }
    private val p: BigInteger get() = (curve.curve.field as ECFieldFp).p

    fun bytes(hex: String): ByteArray = ByteArray(hex.length / 2) { hex.substring(2 * it, 2 * it + 2).toInt(16).toByte() }

    private fun BigInteger.fixed(): ByteArray {
        val raw = toByteArray()
        return ByteArray(32).also { raw.copyInto(it, maxOf(0, 32 - raw.size), maxOf(0, raw.size - 32)) }
    }

    /** x^3 + ax + b. */
    private fun square(x: BigInteger): BigInteger = x.pow(3).add(curve.curve.a.multiply(x)).add(curve.curve.b).mod(p)

    /** Null unless it is an uncompressed point on the curve, which is checked before any use. */
    private fun publicKey(hex: String): PublicKey? {
        if (!personHex(hex, KEY_HEX, KEY_HEX) || !hex.startsWith("04")) return null
        val x = BigInteger(hex.substring(2, 66), 16)
        val y = BigInteger(hex.substring(66), 16)
        if (x >= p || y >= p || y.multiply(y).mod(p) != square(x)) return null
        return KeyFactory.getInstance("EC").generatePublic(ECPublicKeySpec(ECPoint(x, y), curve))
    }

    private fun point(key: PublicKey): ByteArray =
        (key as ECPublicKey).w.let { byteArrayOf(4) + it.affineX.fixed() + it.affineY.fixed() }

    /** ECDH of [point], checked to be on the curve, with [secret]; null when either is none. */
    fun agree(secret: ByteArray, point: ByteArray): ByteArray? {
        val peer = publicKey(point.toHex()) ?: return null
        return KeyAgreement.getInstance("ECDH").run {
            init(privateKey(secret) ?: return null)
            doPhase(peer, true)
            generateSecret()
        }
    }

    /** A key pair for one message to [to]: its point, and the ECDH secret with [to]. */
    fun ephemeral(to: String): Pair<ByteArray, ByteArray>? {
        val generator = KeyPairGenerator.getInstance("EC").apply { initialize(ECGenParameterSpec("secp256r1")) }
        val pair = generator.generateKeyPair()
        val shared = KeyAgreement.getInstance("ECDH").run {
            init(pair.private)
            doPhase(publicKey(to) ?: return null, true)
            generateSecret()
        }
        return point(pair.public) to shared
    }

    private fun privateKey(secret: ByteArray): PrivateKey? {
        val d = BigInteger(1, secret)
        if (secret.size != 32 || d.signum() == 0 || d >= curve.order) return null
        return KeyFactory.getInstance("EC").generatePrivate(ECPrivateKeySpec(d, curve))
    }

    fun newSecret(): ByteArray {
        val generator = KeyPairGenerator.getInstance("EC").apply { initialize(ECGenParameterSpec("secp256r1")) }
        return (generator.generateKeyPair().private as ECPrivateKey).s.fixed()
    }

    /**
     * The public point of a secret; null when it is not a P-256 secret. Java cannot multiply a point, so x comes from a key
     * agreement with the generator, and a signature says which of the two points with that x it is.
     */
    fun publicOf(secret: ByteArray): String? {
        val key = privateKey(secret) ?: return null
        val generator = KeyFactory.getInstance("EC").generatePublic(ECPublicKeySpec(curve.generator, curve)) as ECPublicKey
        val x = BigInteger(1, KeyAgreement.getInstance("ECDH").run {
            init(key)
            doPhase(generator, true)
            generateSecret()
        })
        val y = square(x).modPow(p.add(BigInteger.ONE).shiftRight(2), p)
        val probe = "lightsout".toByteArray()
        val sig = sign(secret, probe) ?: return null
        return listOf(y, p.subtract(y)).map { "04" + x.fixed().toHex() + it.fixed().toHex() }
            .firstOrNull { verify(it, sig, probe) }
    }

    /** DER, as hex. */
    fun sign(secret: ByteArray, data: ByteArray): String? {
        val key = privateKey(secret) ?: return null
        return Signature.getInstance("SHA256withECDSA").run {
            initSign(key)
            update(data)
            sign().toHex()
        }
    }

    fun verify(key: String, sig: String, data: ByteArray): Boolean {
        if (!personHex(sig, SIG_HEX_MIN, SIG_HEX_MAX)) return false
        return try {
            val public = publicKey(key) ?: return false
            Signature.getInstance("SHA256withECDSA").run {
                initVerify(public)
                update(data)
                verify(bytes(sig))
            }
        } catch (_: java.security.GeneralSecurityException) {
            false
        }
    }

    private fun moveText(key: String, to: String) = "lightsout-move-v1\n$key\n$to".toByteArray()

    fun signMove(old: ByteArray, key: String, to: String): PersonMove? =
        sign(old, moveText(key, to))?.let { PersonMove(key, to, it) }

    fun moveValid(move: PersonMove): Boolean = personHex(move.key, KEY_HEX, KEY_HEX) &&
        personHex(move.to, KEY_HEX, KEY_HEX) && verify(move.key, move.sig, moveText(move.key, move.to))

    /** Both lists, each key once, ordered so that every `to` comes later; the newest four. */
    fun uniteWas(ours: List<PersonMove>, theirs: List<PersonMove>, present: String): List<PersonMove> {
        val all = (ours + theirs).distinctBy { it.key }.filter { it.key != present }
        val byKey = all.associateBy { it.key }
        /* The steps to the present key, or 0 when it leads nowhere or in a circle. */
        fun steps(start: PersonMove): Int {
            var move = start
            for (n in 1..all.size) {
                if (move.to == present) return n
                move = byKey[move.to] ?: return 0
            }
            return 0
        }
        return all.map { it to steps(it) }.filter { it.second > 0 }.sortedByDescending { it.second }
            .map { it.first }.takeLast(PERSON_WAS_MAX)
    }
}
