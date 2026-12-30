package com.ghostdesk.android.ui.hub

import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import com.ghostdesk.android.nearby.CanAnswer
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.master.RelayLimit
import java.text.DateFormat
import java.util.Date

enum class Feature { PICTURE, CONTROL, LIVE, REMOTE, CHAT, SEND, FOLDERS, SOUND, CAST, CALL }

enum class Reach { NORMAL, NO_RELAY, MONTH }

/** Returns the reason why [feature] cannot be used right now, or null if allowed. */
internal fun blockedWhy(
    feature: Feature,
    name: String,
    computer: Boolean,
    device: NearbyDevice?,
    answer: CanAnswer?,
    sharing: Boolean = false,
    reach: Reach = Reach.NORMAL,
    date: String = ""
): String? {
    if (device == null) {
        if (feature == Feature.CHAT) return null
        return when (reach) {
            Reach.MONTH -> "The relay's traffic for this month is used up. Only messages reach $name until ${date.ifEmpty { "next month" }}."
            Reach.NO_RELAY -> "$name is there, but no direct way and no relay works now. Only messages go through."
            Reach.NORMAL -> "$name is away. Messages wait until they are back."
        }
    }
    val btOnly = device.routes.isNotEmpty() && device.routes.all { it.kind == NearbyRouteKind.BLUETOOTH }
    if (btOnly && feature in setOf(Feature.PICTURE, Feature.CONTROL, Feature.LIVE, Feature.SOUND, Feature.CAST, Feature.CALL)) {
        return "$name is only reached by Bluetooth. This needs Wi-Fi or the internet."
    }
    if (answer != null && !answer.old) {
        if (!computer && !answer.control && (feature == Feature.CONTROL || feature == Feature.REMOTE)) {
            return "$name has not allowed control. Lightsout must be on under Accessibility there."
        }
        if (!computer && !answer.picture && feature == Feature.PICTURE) {
            return "$name has not allowed pictures. Lightsout must be on under Accessibility there."
        }
        if (!computer && (answer.busy || sharing) && (feature == Feature.LIVE || feature == Feature.CONTROL)) {
            return "A screen of $name is shared already."
        }
    }
    return null
}

/** How a device stands that is not in reach. */
internal data class Stand(val reach: Reach = Reach.NORMAL, val date: String = "")

/** It answered a knock, and no way to it was found: the relay is used up, or there is none. */
internal fun standOf(knocked: Boolean, limit: RelayLimit): Stand = when {
    !knocked -> Stand()
    limit.what == "month" || limit.what == "server" -> Stand(
        Reach.MONTH, if (limit.till > 0) DateFormat.getDateInstance(DateFormat.MEDIUM).format(Date(if (limit.till < 1_000_000_000_000) limit.till * 1000 else limit.till)) else ""
    )
    else -> Stand(Reach.NO_RELAY)
}

@Composable
internal fun standOf(id: String): Stand {
    val knocked by NearbyHub.net.knocked.collectAsState()
    val limit by NearbyHub.net.relayLimit.collectAsState()
    return standOf(id in knocked, limit)
}
