package com.ghostdesk.android.ui.screen

/** Why there is no picture of [name], for a reason of the service `screen`. */
internal fun pictureWords(why: String, name: String, computer: Boolean): String = when (why) {
    "permission" -> if (computer) "Start screen sharing on $name once, then try again." else "Turn on GhostDesk's accessibility service on $name."
    // A 2.2 device says this too, as it does not know the service.
    "unavailable" -> if (computer) "$name is locked, its screen is off, or GhostDesk needs an update there."
    else "$name is locked, its screen is off, GhostDesk is open on it, or GhostDesk needs an update there."
    "slow" -> "This needs a faster connection than Bluetooth."
    "declined" -> "$name did not allow it."
    "timeout" -> "$name did not answer in time."
    "full" -> "$name is sending another picture. Try again shortly."
    "unpaired" -> "$name does not let this phone in."
    "invalid" -> "Update GhostDesk on $name."
    "offline" -> "$name is not nearby."
    "large" -> "The picture is too large for this phone."
    else -> "The picture could not be fetched."
}
