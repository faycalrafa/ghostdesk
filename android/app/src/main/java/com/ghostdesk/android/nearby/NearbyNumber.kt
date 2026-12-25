package com.ghostdesk.android.nearby

import java.math.BigInteger
import java.security.MessageDigest
import java.security.SecureRandom

internal const val NEARBY_HASH_LEN = 32

internal fun nearbyHash(vararg parts: ByteArray): ByteArray =
    MessageDigest.getInstance("SHA-256").run { parts.forEach(::update); digest() }

internal fun nearbyRandom(size: Int): ByteArray = ByteArray(size).also(SecureRandom()::nextBytes)

/** What the asking device [idA] sends before it knows the other's [nonce], so that it cannot choose its own afterwards. */
internal fun nearbyCommit(idA: String, idB: String, nonce: ByteArray): ByteArray =
    nearbyHash("ghostdesk-commit".toByteArray(), idA.toByteArray(), idB.toByteArray(), nonce)

/** The number that both owners compare, as `123 456`. */
internal fun nearbyNumber(idA: String, idB: String, nonceA: ByteArray, nonceB: ByteArray): String {
    val hash = nearbyHash("ghostdesk-number".toByteArray(), idA.toByteArray(), idB.toByteArray(), nonceA, nonceB)
    val digits = BigInteger(1, hash.copyOf(8)).mod(BigInteger.valueOf(1_000_000)).toString().padStart(6, '0')
    return digits.take(3) + " " + digits.drop(3)
}
