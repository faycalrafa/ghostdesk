package com.ghostdesk.android.ui.hub

import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.nearbySameUser
import com.ghostdesk.android.nearby.tailnetHost
import java.net.InetAddress
import java.net.URI

/* What is one device, decided in one place for the hub and for the share dialog. */

internal const val HUB_OWN = "My devices"
internal const val HUB_FRIENDS = "Friends"
internal const val HUB_OTHER = "Other devices"
internal const val HUB_SAVED = "Saved computers"

data class HubGroup(val title: String, val items: List<HubItem>)

/**
 * One card: a saved computer, a device, or both when they are the same. [own] means paired, which alone is trusted:
 * a username proves nothing. A paired device that is not nearby has no [device].
 */
data class HubItem(
    val key: String,
    val name: String,
    val machine: SavedMachine? = null,
    val device: NearbyDevice? = null,
    val own: Boolean = false,
    val computer: Boolean = true,
    val mismatch: Boolean = false,
    val removed: Boolean = false,
    /** Uses the own username but is not paired: it must not pass for an own device. */
    val lookalike: Boolean = false,
    /** As claimed, or as stored for a paired device; empty when there is none. */
    val user: String = "",
    /** Accepted as a friend. Never [own]: it still has to ask. */
    val friend: Boolean = false
)

/** Every device id and every saved computer appears exactly once. */
internal fun hubGroups(
    machines: List<SavedMachine>, devices: List<NearbyDevice>, paired: List<NearbyPaired>, ownUser: String?,
    friends: List<NearbyFriend> = emptyList()
): List<HubGroup> {
    val nearby = devices.distinctBy { it.id }
    val stored = paired.associateBy { it.id }
    val befriended = friends.filter { it.id !in stored }.associateBy { it.id }
    val ids = (nearby.map { it.id } + paired.map { it.id } + befriended.keys).distinct()
    val present = nearby.associateBy { it.id }
    fun computer(id: String) = (present[id]?.type ?: stored[id]?.type ?: befriended[id]?.type) != "phone"

    val joined = mutableMapOf<String, SavedMachine>()
    val taken = mutableSetOf<String>()
    fun join(id: String, machine: SavedMachine) {
        joined[id] = machine
        taken += machine.id
    }
    // The stored links first, so that an address never takes a computer away from the device it is known to be.
    for (id in ids.filter(::computer)) machines.find { it.deviceId == id && it.id !in taken }?.let { join(id, it) }
    for (device in nearby) {
        if (device.id in joined || !computer(device.id)) continue
        machines.find { it.id !in taken && it.deviceId !in ids && nearbyOf(it, listOf(device)) != null }
            ?.let { join(device.id, it) }
    }

    val items = ids.map { id ->
        val device = present[id]
        val known = stored[id]
        val machine = joined[id]
        val friend = befriended[id]
        HubItem(
            key = "d:$id", name = machine?.name ?: nearbyPlain(known?.name ?: friend?.name ?: device?.name.orEmpty()),
            machine = machine, device = device, own = known != null, computer = computer(id),
            mismatch = device?.mismatch == true, removed = device?.removed == true,
            user = known?.user?.ifEmpty { null } ?: device?.user?.ifEmpty { null } ?: friend?.user.orEmpty(),
            friend = friend != null,
            lookalike = known == null && nearbySameUser(device?.user, ownUser)
        )
    }
    val mine = items.filter { it.own || !it.friend && nearbySameUser(it.user, ownUser) }
    val theirs = items.filter { it.friend }
    val rest = items - mine.toSet() - theirs.toSet()
    val users = rest.filter { it.user.isNotEmpty() }.groupBy { folded(it.user) }.toSortedMap()
    return listOf(HubGroup(HUB_OWN, mine), HubGroup(HUB_FRIENDS, theirs)).plus(users.values.map { HubGroup(nearbyPlain(it.first().user), it) })
        .plus(HubGroup(HUB_OTHER, rest.filter { it.user.isEmpty() }))
        .plus(HubGroup(HUB_SAVED, machines.filter { it.id !in taken }.map { HubItem("m:${it.id}", it.name, machine = it) }))
        .filter { it.items.isNotEmpty() }
}

/**
 * [devices] without those already listed as a saved computer: one has its address, or was asked at its address or name
 * and gave the device's id. No name is looked up.
 */
internal fun nearbyWithoutSaved(devices: List<NearbyDevice>, machines: List<SavedMachine>): List<NearbyDevice> {
    val urls = machines.flatMap { machine -> listOf(machine.baseUrl) + machine.addresses.map { it.url } }
    val asked = urls.mapNotNull { tailnetHost(it) }.toSet()
    val addresses = urls.mapNotNull { runCatching { URI(it).host }.getOrNull() }.map { host ->
        if (host.startsWith("[")) {
            runCatching { InetAddress.getByName(host.trim('[', ']').substringBefore('%')).hostAddress }.getOrNull()
        } else host
    }.toSet()
    return devices.filterNot { device ->
        device.routes.any { it.host in asked || it.address.hostAddress?.substringBefore('%') in addresses }
    }
}

/** The device nearby that is this saved computer, if one is known to be. */
internal fun nearbyOf(machine: SavedMachine, devices: List<NearbyDevice>): NearbyDevice? =
    devices.find { nearbyWithoutSaved(listOf(it), listOf(machine)).isEmpty() }

/** As usernames are compared: ASCII letters without their case. */
private fun folded(user: String): String = buildString { user.forEach { append(if (it in 'A'..'Z') it + 32 else it) } }

/** The way to [device] when it is not the local network or Tailscale, for its card; null otherwise. */
internal fun hubBadge(device: NearbyDevice?): String? {
    val route = device?.routes?.minByOrNull { it.kind.ordinal } ?: return null
    return when (route.kind) {
        NearbyRouteKind.BLUETOOTH -> "Bluetooth"
        NearbyRouteKind.DIRECT -> "Direct Wi-Fi"
        NearbyRouteKind.REACH -> route.through.takeIf { route.via.isNotEmpty() }?.let { "Through ${nearbyPlain(it)}" }
        else -> null
    }
}

/** The device's address on Tailscale, as [SavedMachine.tailnetUrl] keeps it; empty when none is known. */
internal fun hubTailnetUrl(device: NearbyDevice): String {
    val route = device.routes.firstOrNull { it.tailnet } ?: return ""
    val host = route.host.ifEmpty { route.address.hostAddress.orEmpty() }
    return "http://$host".takeIf { tailnetHost(it) != null }.orEmpty()
}
