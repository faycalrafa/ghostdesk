package com.ghostdesk.android.nearby

import java.math.BigInteger
import java.security.MessageDigest
import java.text.Normalizer
import javax.crypto.SecretKeyFactory
import javax.crypto.spec.PBEKeySpec

/*
 * Pairing by passkey: SRP-6a with the 3072-bit group of RFC 5054. Whoever listens, or guesses, learns nothing but
 * whether one guess was right. All of this is slow: never call it on the main thread. Java's numbers cannot be wiped.
 */

internal const val NEARBY_SRP_LEN = 384
internal const val NEARBY_SALT_LEN = 16
private const val ROUNDS = 600_000
private const val PASSKEY_MIN = 6
private const val PASSKEY_MAX = 64

private val N = BigInteger(
    "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DD" +
        "EF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED" +
        "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3DC2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F" +
        "83655D23DCA3AD961C62F356208552BB9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3B" +
        "E39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF6955817183995497CEA956AE515D2261898FA0510" +
        "15728E5A8AAAC42DAD33170D04507A33A85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7DB3970F85A6E1E4C7" +
        "ABF5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6BF12FFA06D98A0864D87602733EC86A64521F2B18177B200C" +
        "BBE117577A615D6C770988C0BAD946E208E24FA074E5AB3143DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF", 16
)
private val G = BigInteger.valueOf(5)
private val K = BigInteger(1, nearbyHash(pad(N), pad(G)))

private fun pad(value: BigInteger): ByteArray {
    val bytes = value.toByteArray().let { if (it.size > NEARBY_SRP_LEN) it.copyOfRange(it.size - NEARBY_SRP_LEN, it.size) else it }
    return ByteArray(NEARBY_SRP_LEN - bytes.size) + bytes
}

/** The other side's public number, reduced. Null when that is 0, which would make the secret known to everybody. */
private fun publicNumber(bytes: ByteArray): BigInteger? = BigInteger(1, bytes).mod(N).takeIf { it.signum() != 0 }

/** The passkey as it is used: composed, so that an accent typed in two parts is the same. */
private fun composed(passkey: String): String = Normalizer.normalize(passkey, Normalizer.Form.NFC)

/** Why [passkey] cannot be used, as a sentence for people; null when it can. The same rules as on Linux. */
fun nearbyPasskeyProblem(passkey: String): String? {
    val text = composed(passkey)
    return when {
        text.any { it.isISOControl() } -> "A passkey cannot contain control characters."
        text.any { it in '\u0300'..'\u036F' } ->
            "This passkey contains an accent that not every device can type. Choose another character."
        text.codePointCount(0, text.length) !in PASSKEY_MIN..PASSKEY_MAX || text.codePoints().anyMatch { it in 0xD800..0xDFFF } ->
            "A passkey needs 6 to 64 characters."
        else -> null
    }
}

/** Why [passkey] must not become this phone's own: also when it is among the first that anybody would try. */
fun nearbyNewPasskeyProblem(passkey: String): String? =
    nearbyPasskeyProblem(passkey) ?: "This passkey is too easy to guess.".takeIf { isRun(composed(passkey).codePoints().toArray()) }

/** One character repeated, or each the next one after the last, up or down; on a keyboard 0 also comes after 9. */
private fun isRun(chars: IntArray): Boolean {
    fun follows(a: Int, b: Int) = b == a + 1 || a == '9'.code && b == '0'.code
    val pairs = chars.toList().zipWithNext()
    return pairs.all { (a, b) -> a == b } || pairs.all { (a, b) -> follows(a, b) } || pairs.all { (a, b) -> follows(b, a) }
}

internal fun nearbyPasskeyHash(passkey: String, salt: ByteArray): ByteArray {
    require(nearbyPasskeyProblem(passkey) == null)
    val chars = composed(passkey).toCharArray()
    val spec = PBEKeySpec(chars, salt, ROUNDS, 256)
    chars.fill('\u0000')
    try {
        return SecretKeyFactory.getInstance("PBKDF2WithHmacSHA256").generateSecret(spec).encoded
    } finally {
        spec.clearPassword()
    }
}

private fun passkeyNumber(passkey: String, salt: ByteArray): BigInteger {
    val x = nearbyPasskeyHash(passkey, salt)
    return BigInteger(1, x).also { x.fill(0) }
}

/** What the passkey's owner keeps: enough to check one, not to use it on another device. */
internal class NearbyVerifier(val salt: ByteArray, val v: ByteArray) {
    val valid: Boolean
        get() = salt.size == NEARBY_SALT_LEN && v.size == NEARBY_SRP_LEN && BigInteger(1, v).let { it > BigInteger.ONE && it < N }

    companion object {
        /** [passkey] must have no [nearbyPasskeyProblem]. */
        fun make(passkey: String, salt: ByteArray = nearbyRandom(NEARBY_SALT_LEN)) =
            NearbyVerifier(salt, pad(G.modPow(passkeyNumber(passkey, salt), N)))
    }
}

/** What A sends to show that it knows the passkey, and what B must answer to show that it knows the verifier. */
internal class NearbyProofs(val m1: ByteArray, val m2: ByteArray)

/** One side of one attempt. Without [verifier] it is the side that types the passkey. */
internal class NearbySrp(private val verifier: NearbyVerifier? = null, secret: ByteArray = nearbyRandom(32)) {
    private val secret = BigInteger(1, secret).also { secret.fill(0) }

    /** This side's public number. */
    val public: ByteArray = pad(
        G.modPow(this.secret, N).let { if (verifier == null) it else (it + K * BigInteger(1, verifier.v)).mod(N) }
    )

    /** A's side, once B has sent [salt] and [publicB]. Null when B's number is not allowed. */
    fun prove(idA: String, idB: String, passkey: String, salt: ByteArray, publicB: ByteArray): NearbyProofs? {
        val other = publicNumber(publicB) ?: return null
        val u = mix(public, publicB) ?: return null
        val x = passkeyNumber(passkey, salt)
        val shared = (other - K * G.modPow(x, N)).mod(N).modPow(secret + u * x, N)
        return proofs(shared, idA, idB, salt, public, publicB)
    }

    /** B's side: its answer when [m1] proves that A, with [publicA], knows the passkey; otherwise null. */
    fun check(idA: String, idB: String, publicA: ByteArray, m1: ByteArray): ByteArray? {
        val known = verifier ?: return null
        val other = publicNumber(publicA) ?: return null
        val u = mix(publicA, public) ?: return null
        val shared = (other * BigInteger(1, known.v).modPow(u, N)).mod(N).modPow(secret, N)
        val right = proofs(shared, idA, idB, known.salt, publicA, public)
        return right.m2.takeIf { MessageDigest.isEqual(right.m1, m1) }
    }

    companion object {
        fun validPublic(bytes: ByteArray): Boolean = publicNumber(bytes) != null

        private fun mix(publicA: ByteArray, publicB: ByteArray) =
            BigInteger(1, nearbyHash(publicA, publicB)).takeIf { it.signum() != 0 }

        private fun proofs(
            shared: BigInteger, idA: String, idB: String, salt: ByteArray, publicA: ByteArray, publicB: ByteArray
        ): NearbyProofs {
            val bytes = pad(shared)
            val key = nearbyHash(bytes)
            val ids = (idA + idB).toByteArray()
            val m1 = nearbyHash("ghostdesk-m1".toByteArray(), ids, salt, publicA, publicB, key)
            val m2 = nearbyHash("ghostdesk-m2".toByteArray(), ids, m1, key)
            bytes.fill(0)
            key.fill(0)
            return NearbyProofs(m1, m2)
        }
    }
}
