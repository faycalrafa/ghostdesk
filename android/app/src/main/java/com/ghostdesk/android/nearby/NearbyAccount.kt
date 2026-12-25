package com.ghostdesk.android.nearby

import java.text.Normalizer

/* The username and passkey that the owner uses on every one of their devices. The same rules as in tr_nearby_account.c. */

private const val USER_PROBLEM = "A username needs 2 to 32 characters."
private const val PASSKEY_PROBLEM = "A passkey needs 8 to 64 characters."
private const val SALT_PREFIX = "ghostdesk-account|"

private fun composed(text: String): String = Normalizer.normalize(text, Normalizer.Form.NFC)

/**
 * [text] as a username: composed, without spaces at both ends, 2 to 32 characters in at most 63 bytes, and without control
 * characters or combining marks. Null when it is none.
 */
fun nearbyUser(text: String): String? {
    val user = composed(text).trim(' ')
    val points = user.codePoints().toArray()
    val fine = points.size in 2..32 && user.toByteArray().size <= NEARBY_NAME_MAX &&
        points.none { Character.isISOControl(it) || it in 0x300..0x36F || it in 0xD800..0xDFFF }
    return user.takeIf { fine }
}

/** The case of ASCII letters does not matter; everything else does. */
private fun folded(user: String): String = buildString { user.forEach { append(if (it in 'A'..'Z') it + 32 else it) } }

/** Both cleaned. An absent or empty one equals nothing. */
fun nearbySameUser(a: String?, b: String?): Boolean = !a.isNullOrEmpty() && !b.isNullOrEmpty() && folded(a) == folded(b)

/** Why these cannot be a new account, as a sentence for people; null when they can. */
fun nearbyAccountProblem(user: String, passkey: String): String? {
    if (nearbyUser(user) == null) return USER_PROBLEM
    // Its own limits are lower than those of an account; what else it refuses holds here too.
    val problem = nearbyPasskeyProblem(passkey)
    if (problem != null && !problem.startsWith("A passkey needs")) return problem
    val text = composed(passkey)
    if (problem != null || text.codePointCount(0, text.length) < 8) return PASSKEY_PROBLEM
    return nearbyNewPasskeyProblem(passkey)
}

/**
 * [secret] takes the place of the passkey between two devices of one account; the passkey itself is never kept.
 * [verifier] is made from [secret].
 */
internal class NearbyAccount(val user: String, val secret: String, val verifier: NearbyVerifier) {
    override fun toString() = "NearbyAccount($user)"

    companion object {
        /** The secret of [user] and [passkey], which must have no [nearbyAccountProblem]. Slow on purpose. */
        fun secret(user: String, passkey: String): String {
            val salt = (SALT_PREFIX + folded(requireNotNull(nearbyUser(user)))).toByteArray()
            val raw = nearbyPasskeyHash(passkey, salt)
            return raw.toHex().also { raw.fill(0) }
        }

        /** Null when [nearbyAccountProblem] says why not. Takes a moment, never on the main thread. */
        fun make(user: String, passkey: String): NearbyAccount? {
            if (nearbyAccountProblem(user, passkey) != null) return null
            val name = requireNotNull(nearbyUser(user))
            val secret = secret(name, passkey)
            return NearbyAccount(name, secret, NearbyVerifier.make(secret))
        }
    }
}
