package com.ghostdesk.android.nearby

import com.ghostdesk.android.ui.hub.wayName

data class Way(
    val kind: NearbyRouteKind,
    val words: String,
    val address: String,
    val through: String,
    val code: String,
    val current: Boolean,
    val sinceMs: Long = 0L
)

/** Builds the ordered list of ways for [device] using [answer] and optional Internet [netWay]. */
fun waysOf(
    device: NearbyDevice,
    answer: CanAnswer? = null,
    netWay: Pair<String, Long>? = null
): List<Way> {
    val routes = device.routes
    val currentRoute = answer?.route ?: routes.firstOrNull()
    return routes.map { r ->
        val ip = r.address.hostAddress.orEmpty()
        val address = when (r.kind) {
            NearbyRouteKind.BLUETOOTH -> ""
            NearbyRouteKind.REACH -> if (r.via.isEmpty()) netWay?.first.orEmpty() else ""
            else -> if (ip.isNotEmpty() && r.port > 0) "$ip:${r.port}" else ""
        }
        val code = if (r.via.isNotEmpty()) nearbyCode(r.via).orEmpty() else ""
        val since = if (r.kind == NearbyRouteKind.REACH && r.via.isEmpty()) netWay?.second ?: 0L else 0L
        val isCurrent = currentRoute != null && r.kind == currentRoute.kind &&
            (r.kind == NearbyRouteKind.BLUETOOTH || ip == currentRoute.address.hostAddress.orEmpty() && r.port == currentRoute.port && r.via == currentRoute.via)
        Way(
            kind = r.kind,
            words = wayName(r),
            address = address,
            through = r.through,
            code = code,
            current = isCurrent,
            sinceMs = since
        )
    }
}
