package com.ghostdesk.android.nearby

enum class NearbyPairState { CONNECTING, CONFIRMED, PAIRED, FAILED }

/**
 * The pairing that runs, or the last one. Devices of one account pair by themselves, so how one failed is never shown.
 * [name] and [user] are the stored ones when the device was paired before.
 */
data class NearbyPairing(
    val id: String, val peerId: String, val name: String, val type: String,
    /** The other device asked. */
    val incoming: Boolean,
    val state: NearbyPairState,
    /** Why it failed: a reason of the protocol, or `cancelled`, `unreachable`, `connection`, `identity`, `version`. */
    val reason: String = "",
    val user: String = ""
) {
    val code: String get() = nearbyCode(peerId).orEmpty()
    val finished: Boolean get() = state >= NearbyPairState.PAIRED
}

/** Said once when wrong passkeys pause automatic pairing. */
internal const val NEARBY_PAUSE_TEXT = "Several devices tried a wrong passkey. Automatic pairing is paused."
