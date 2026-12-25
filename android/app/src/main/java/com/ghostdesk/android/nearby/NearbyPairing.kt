package com.ghostdesk.android.nearby

enum class NearbyPairState { CONNECTING, COMPARE, CONFIRMED, PAIRED, FAILED }

/** The pairing that runs, or the last one. [name] is the stored one when the device was paired before. */
data class NearbyPairing(
    val id: String, val peerId: String, val name: String, val type: String,
    /** The other device asked. */
    val incoming: Boolean,
    val state: NearbyPairState,
    /** What both owners compare; empty until it is known. */
    val number: String = "",
    /** Why it failed; [nearbyPairingFailure] words it. */
    val reason: String = ""
) {
    val code: String get() = nearbyCode(peerId).orEmpty()
    val finished: Boolean get() = state >= NearbyPairState.PAIRED

    /** Somebody typed this phone's passkey, so its owner was told but not asked. */
    val unasked: Boolean get() = incoming && state == NearbyPairState.PAIRED && number.isEmpty()
}

/** Every request to pair starts with this, so that nothing the other device chose comes before the number. */
internal const val NEARBY_PAIR_TITLE = "Pair with a nearby device?"

/** After removing a device while a passkey is set: the owner may believe that this keeps it out. */
internal const val NEARBY_REMOVED_HINT = "It can pair again with your passkey. Change that too to keep it out."

/** Said once when wrong passkeys pause pairing by passkey. */
internal const val NEARBY_PAUSE_TEXT = "Someone typed a wrong passkey several times. Pairing by passkey is paused."

/** The number, the code, and only then the name, which may look like either. */
internal fun nearbyPairingFacts(pairing: NearbyPairing): List<String> =
    listOf("Number ${pairing.number}", "Code ${pairing.code}", nearbyQuoted(pairing.name))

/** Why pairing failed, in the words of the desktop. */
fun nearbyPairingFailure(reason: String): String = when (reason) {
    "declined" -> "Pairing was refused."
    "cancelled" -> "Pairing was cancelled."
    "timeout" -> "Pairing was not confirmed in time."
    "busy" -> "The other device is busy with another pairing. Try again shortly."
    "limit" -> "Too many attempts failed. Try again later."
    "hidden" -> "The other device does not accept requests from this one."
    "nopasskey" -> "The other device has no passkey. Pair by comparing a number instead."
    "passkey" -> "That is not the passkey of the other device."
    "version" -> "The other device needs GhostDesk 1.9 or newer to pair."
    "invalid" -> "The devices did not understand each other. Update GhostDesk on both."
    "storage" -> "The pairing could not be saved. One of the devices may have too many paired devices."
    "unreachable" -> "The other device could not be reached."
    "identity" -> "Another device answered in its place, so nothing was paired."
    "connection" -> "The connection was lost."
    else -> "Pairing failed."
}
