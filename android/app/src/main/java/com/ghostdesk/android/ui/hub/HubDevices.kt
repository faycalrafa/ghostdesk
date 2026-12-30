package com.ghostdesk.android.ui.hub

import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyFriendAsk
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.nearbyCodeLine
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.nearbySameUser
import com.ghostdesk.android.nearby.tailnetHost
import java.net.InetAddress
import java.net.URI

/* What is one device, decided in one place for the hub and for the share dialog. */

internal const val HUB_REQUESTS = "Requests"
internal const val HUB_OWN = "My devices"
internal const val HUB_FRIENDS = "Friends"
internal const val HUB_NEARBY = "Nearby"
internal const val HUB_SAVED = "Saved computers"

data class HubGroup(val title: String, val entries: List<HubEntry>) {
    /** Every device and saved computer of the group, also those of its people. */
    val items: List<HubItem> get() = entries.flatMap { if (it is HubPerson) it.items else listOf(it as HubItem) }
}

/** One row of the hub. */
sealed interface HubEntry {
    val key: String
}

/** Whether there is a request to be friends: [SENT] by this phone, [GOT] from them. */
enum class Ask { NONE, SENT, GOT }

/** A friend, somebody who asks, or a stranger nearby: one row for all devices of one person. */
data class HubPerson(
    /** The person id, or else a device id. */
    override val key: String,
    val name: String,
    /** A stranger's code, shown when the name is only a claimed username; else empty. */
    val code: String,
    val online: Boolean,
    val asked: Ask,
    val items: List<HubItem>,
    val friend: Boolean = false,
    /** A friend that may control this device without asking. */
    val remote: Boolean = false,
    /** Through whom it is reached; empty when directly. */
    val through: String = "",
    /** The way to the best of their devices in reach, as [hubBadge] says it; empty when none is. */
    val way: String = "",
    /** A friend with an older app, which shows no person card. */
    val old: Boolean = false
) : HubEntry

/**
 * One card: a saved computer, a device, or both when they are the same. [own] means paired, which alone is trusted:
 * a username proves nothing. A paired device that is not nearby has no [device].
 */
data class HubItem(
    override val key: String,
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
) : HubEntry

/**
 * The groups as devices alone, for the share dialog and the TV; a friend's device also says whose it is.
 */
internal fun hubDevices(groups: List<HubGroup>): List<Pair<String, List<HubItem>>> {
    // Who was asked stands under Friends in the hub, but is a device nearby until the answer.
    fun waits(entry: HubEntry) = entry is HubPerson && entry.asked == Ask.SENT
    val waiting = groups.flatMap { it.entries }.filter(::waits).flatMap { (it as HubPerson).items }
    val listed = groups.associate { group ->
        group.title to group.entries.filterNot(::waits).flatMap { entry ->
            if (entry !is HubPerson) listOf(entry as HubItem)
            else if (!entry.friend) entry.items
            else entry.items.map { it.copy(name = "${it.name} · ${entry.name}") }
        }
    }
    return listOf(HUB_REQUESTS, HUB_OWN, HUB_FRIENDS, HUB_NEARBY, HUB_SAVED)
        .map { it to listed[it].orEmpty() + if (it == HUB_NEARBY) waiting else emptyList() }
        .filter { it.second.isNotEmpty() }
}

/** Every device id and every saved computer appears exactly once. */
internal fun hubGroups(
    machines: List<SavedMachine>, devices: List<NearbyDevice>, paired: List<NearbyPaired>, ownUser: String?,
    friends: List<NearbyFriend> = emptyList(), asked: List<NearbyFriendAsk> = emptyList(), asks: List<NearbyFriendAsk> = emptyList()
): List<HubGroup> {
    val nearby = devices.distinctBy { it.id }
    val stored = paired.associateBy { it.id }
    val befriended = friends.filter { it.id !in stored }
    // Whose device it is: the friend or request that names it, on its own or on its card.
    val friendOf = mutableMapOf<String, NearbyFriend>()
    for (friend in befriended) {
        friendOf[friend.id] = friend
        for (id in friend.card?.devices.orEmpty()) if (nearby.any { it.id == id } && id !in stored) friendOf.getOrPut(id) { friend }
    }
    fun requestOf(list: List<NearbyFriendAsk>, id: String) =
        list.find { (it.id == id || it.card?.names(id) == true) && it.id !in stored && it.id !in friendOf }
    val askers = asked.filter { it.id !in stored && it.id !in friendOf }
    val ids = (nearby.map { it.id } + paired.map { it.id } + friendOf.keys + askers.map { it.id }).distinct()
    val present = nearby.associateBy { it.id }
    fun computer(id: String) = (present[id]?.type ?: stored[id]?.type ?: friendOf[id]?.type ?: requestOf(asked, id)?.type) != "phone"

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
        val friend = friendOf[id]
        val request = requestOf(asked, id)
        val entry = friend?.takeIf { it.id == id }?.name ?: request?.takeIf { it.id == id }?.name
        id to HubItem(
            key = "d:$id", name = machine?.name ?: nearbyPlain(known?.name ?: entry ?: device?.name.orEmpty()),
            machine = machine, device = device, own = known != null, computer = computer(id),
            mismatch = device?.mismatch == true, removed = device?.removed == true,
            user = known?.user?.ifEmpty { null } ?: device?.user?.ifEmpty { null } ?: friend?.user ?: request?.user.orEmpty(),
            friend = friend != null,
            lookalike = known == null && nearbySameUser(device?.user, ownUser)
        )
    }
    fun title(user: String, name: String) = nearbyPlain(user.ifEmpty { name })
    fun through(of: List<HubItem>) = of.firstNotNullOfOrNull { item ->
        hubRoute(item.device)?.takeIf { it.kind == NearbyRouteKind.REACH && it.via.isNotEmpty() }?.let { nearbyPlain(it.through) }
    }.orEmpty()
    fun way(of: List<HubItem>) = of.mapNotNull { hubRoute(it.device) }.minByOrNull(::wayRank)?.let(::wayName).orEmpty()

    val people = befriended.map { friend ->
        val theirs = items.filter { friendOf[it.first] === friend }.map { it.second }
        HubPerson(
            friend.key, title(friend.user, friend.name), "", theirs.any { it.device != null }, Ask.NONE, theirs,
            friend = true, remote = friend.remote, through = through(theirs), way = way(theirs), old = friend.card == null
        )
    }.filter { it.items.isNotEmpty() }.sortedWith(compareBy<HubPerson> { !it.online }.thenBy { folded(it.name) })
    val requests = askers.map { request ->
        val theirs = items.filter { requestOf(asked, it.first)?.key == request.key }.map { it.second }
        HubPerson(request.key, title(request.user, request.name), "", theirs.any { it.device != null }, Ask.GOT, theirs)
    }.distinctBy { it.key }

    val taking = (people + requests).flatMap { person -> person.items.map { it.key } }.toSet()
    val free = items.filter { it.second.key !in taking }
    val mine = free.filter { (id, item) -> item.own || requestOf(asks, id) == null && nearbySameUser(item.user, ownUser) }
    // A computer that is saved, or removed, keeps its own card for what only that offers.
    val strangers = (free - mine.toSet()).groupBy { (id, item) ->
        val request = requestOf(asks, id)
        request?.key ?: if (item.machine != null || item.removed) item.key else id
    }.map { (key, of) ->
        val theirs = of.map { it.second }
        val first = theirs.first()
        val sent = requestOf(asks, of.first().first)
        if (sent == null && key == first.key) first
        else HubPerson(
            key, title(first.user, first.name), first.device?.takeIf { first.user.isNotEmpty() }?.let(::nearbyCodeLine).orEmpty(),
            theirs.any { it.device != null }, if (sent == null) Ask.NONE else Ask.SENT, theirs
        )
    }
    // Whom this phone asked stands with the friends, also while none of their devices is in reach.
    val (sent, others) = strangers.partition { it is HubPerson && it.asked == Ask.SENT }
    val absent = asks.filter { ask ->
        ask.id !in stored && ask.id !in friendOf && ask.key !in taking && requests.none { it.key == ask.key } &&
            sent.none { it.key == ask.key }
    }.map { HubPerson(it.key, title(it.user, it.name), "", false, Ask.SENT, emptyList()) }.distinctBy { it.key }
    return listOf(
        HubGroup(HUB_REQUESTS, requests), HubGroup(HUB_OWN, mine.map { it.second }), HubGroup(HUB_FRIENDS, people + sent + absent),
        HubGroup(HUB_NEARBY, others),
        HubGroup(HUB_SAVED, machines.filter { it.id !in taken }.map { HubItem("m:${it.id}", it.name, machine = it) })
    ).filter { it.entries.isNotEmpty() }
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

/** The route a card of [device] speaks of. */
private fun hubRoute(device: NearbyDevice?): NearbyRoute? =
    device?.routes?.minWithOrNull(compareBy<NearbyRoute> { it.kind.ordinal }.thenBy { it.outer })

internal fun wayName(route: NearbyRoute): String = when (route.kind) {
    NearbyRouteKind.LAN -> if (route.outer) "Behind the router" else "Local network"
    NearbyRouteKind.DIRECT -> "Direct Wi-Fi"
    NearbyRouteKind.TAILNET -> "Tailscale"
    NearbyRouteKind.REACH -> when {
        route.via.isNotEmpty() -> "Through ${nearbyPlain(route.through)}"
        route.relay == "relay443" -> "Through a relay (port 443)"
        route.relay == "relay" -> "Through a relay"
        route.wan -> "Internet"
        else -> "Behind the router"
    }
    NearbyRouteKind.BLUETOOTH -> "Bluetooth"
}

/** The order of a person's ways: network, direct, Tailscale, Internet, router, relay, relay443, through another, Bluetooth. */
private fun wayRank(route: NearbyRoute): Int = when (route.kind) {
    NearbyRouteKind.LAN -> if (route.outer) 4 else 0
    NearbyRouteKind.DIRECT -> 1
    NearbyRouteKind.TAILNET -> 2
    NearbyRouteKind.REACH -> when {
        route.via.isNotEmpty() -> 7
        route.relay == "relay443" -> 6
        route.relay == "relay" -> 5
        route.wan -> 3
        else -> 4
    }
    NearbyRouteKind.BLUETOOTH -> 8
}

/** The way to [device], for its card; null when it is not in reach. */
internal fun hubBadge(device: NearbyDevice?): String? = hubRoute(device)?.let(::wayName)

/** The ways by which this phone can be reached now; [ips] may hold the Tailscale address [tailnet]. */
internal fun ownWays(ips: List<String>, tailnet: String?, internet: Boolean): String = listOfNotNull(
    "Local network".takeIf { ips.any { it != tailnet } },
    "Tailscale".takeIf { tailnet != null },
    "Internet".takeIf { internet }
).joinToString(" · ")

/** The device's address on Tailscale, as [SavedMachine.tailnetUrl] keeps it; empty when none is known. */
internal fun hubTailnetUrl(device: NearbyDevice): String {
    val route = device.routes.firstOrNull { it.tailnet } ?: return ""
    val host = route.host.ifEmpty { route.address.hostAddress.orEmpty() }
    return "http://$host".takeIf { tailnetHost(it) != null }.orEmpty()
}
