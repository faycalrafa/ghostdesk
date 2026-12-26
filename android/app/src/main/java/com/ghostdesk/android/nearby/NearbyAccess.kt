package com.ghostdesk.android.nearby

import android.os.SystemClock
import java.io.IOException
import java.net.InetAddress
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

/* Asking to control a computer. A phone only asks: nobody controls it. */

private const val ACCESS_MAX = 8
private const val SAY_MS = 10_000L

enum class NearbyAccessState { WAITING, GRANTED, REFUSED, FAILED }

/**
 * One request to control [device]. [reason] is one of the protocol, or `cancelled`, `unreachable`, `connection`,
 * `identity`. Once granted, [url] is what to open and [token] what lets in there; over Tailscale there is no token.
 */
data class NearbyAccess(
    val id: String, val device: NearbyDevice, val state: NearbyAccessState = NearbyAccessState.WAITING,
    val reason: String = "", val url: String = "", val token: String = ""
) {
    val finished: Boolean get() = state != NearbyAccessState.WAITING

    /** Without the address and the token, which let anybody in. */
    override fun toString() = "NearbyAccess($id, ${device.id}, $state, $reason)"
}

/** Asks [access]'s computer and waits for its owner. Blocks until the end, and throws nothing. */
internal fun requestAccess(
    access: NearbyAccess, ownTailnet: () -> InetAddress?, identity: NearbyIdentity, name: String, user: String,
    ticket: NearbyTicket, clock: () -> Long = ::nearbyClock, waits: NearbyWaits = NearbyWaits()
): NearbyAccess {
    fun ended(state: NearbyAccessState, reason: String) = access.copy(state = state, reason = reason)
    fun failed(reason: String) = ended(NearbyAccessState.FAILED, if (ticket.cancelled) "cancelled" else reason)
    if (access.device.routes.none { !it.bluetooth }) return ended(NearbyAccessState.REFUSED, "unavailable")
    var link: NearbyLink? = null
    return try {
        lateinit var route: NearbyRoute
        val open = reach(access.device, ownTailnet, identity, ticket, clock, waits) { route = it }
        link = open
        if (route.bluetooth) return ended(NearbyAccessState.REFUSED, "unavailable")
        open.allow(SAY_MS)
        writeFrame(open.output, nearbyConnectMessage(nearbyName(name), user))
        open.allow(waits.reply)
        open.onTick = { if (ticket.cancelled || open.late) throw IOException() }
        val text = readFrame(open.input)
        if (isNearbyGrant(text)) {
            applyNearbyGrant(access, route, text) ?: failed("invalid")
        } else {
            val reply = NearbyReply.parse(text)
            if (reply.type == "refuse" && !reply.reason.isNullOrEmpty()) ended(NearbyAccessState.REFUSED, reply.reason)
            else failed("invalid")
        }
    } catch (e: NearbyException) {
        failed(e.reason)
    } catch (_: Exception) { // Android's TLS throws more than IOException when its socket closes
        failed(if (link?.late == true) "timeout" else "connection")
    } finally {
        link?.abort()
    }
}

/** Maps a validated grant frame onto [access] for [route], preferring Serve HTTPS over Tailscale when present. */
internal fun applyNearbyGrant(access: NearbyAccess, route: NearbyRoute, text: String): NearbyAccess? {
    val grant = parseNearbyGrant(text)
    return when {
        route.tailnet && grant.url.isNotEmpty() -> access.copy(state = NearbyAccessState.GRANTED, url = grant.url)
        grant.port != 0 -> access.copy(
            state = NearbyAccessState.GRANTED, url = "http://${route.address.hostAddress}:${grant.port}",
            token = grant.token
        )
        grant.url.isNotEmpty() -> access.copy(state = NearbyAccessState.GRANTED, url = grant.url)
        else -> null
    }
}

/** The requests of this phone, newest first. Kept in memory only. Safe from any thread. */
internal class NearbyAccesses {
    private val entries = MutableStateFlow(emptyList<NearbyAccess>())
    private val tickets = ConcurrentHashMap<String, NearbyTicket>()

    val list: StateFlow<List<NearbyAccess>> = entries.asStateFlow()

    /** Null when [device] is no computer, or too many requests are waiting. */
    @Synchronized
    fun add(device: NearbyDevice): Pair<NearbyAccess, NearbyTicket>? {
        if (device.type != "desktop" || entries.value.count { !it.finished } >= ACCESS_MAX) return null
        val access = NearbyAccess(UUID.randomUUID().toString(), device)
        val ticket = NearbyTicket()
        tickets[access.id] = ticket
        entries.update { old -> (listOf(access) + old.filter { !it.finished } + old.filter { it.finished }).take(ACCESS_MAX) }
        return access to ticket
    }

    /** [add]s a request and asks it on a thread of its own. Returns its id, or null when it cannot be added. */
    fun start(
        device: NearbyDevice, prepare: (NearbyAccess) -> NearbyAccess, ask: (NearbyAccess, NearbyTicket) -> NearbyAccess
    ): String? {
        val (entry, ticket) = add(device) ?: return null
        thread(name = "nearby-connect", isDaemon = true) {
            val asked = prepare(entry)
            end(runCatching { ask(asked, ticket) }.getOrElse { entry.copy(state = NearbyAccessState.FAILED) })
        }
        return entry.id
    }

    fun end(access: NearbyAccess) {
        tickets.remove(access.id)
        entries.update { list -> list.map { if (it.id == access.id) access else it } }
    }

    /** The ticket to cancel, which may close a socket. */
    fun ticket(id: String): NearbyTicket? = tickets[id]

    /** After the account changed, nothing of before holds. */
    fun clear() {
        tickets.values.forEach { it.cancel() }
        entries.value = emptyList()
    }
}

/** Tells [device] that it is no longer paired. One try, and nothing is retried. Blocks. */
internal fun sendUnpair(
    device: NearbyDevice, ownTailnet: () -> InetAddress?, identity: NearbyIdentity,
    clock: () -> Long = ::nearbyClock, waits: NearbyWaits = NearbyWaits(), left: Boolean = false
) {
    try {
        val link = reach(device, ownTailnet, identity, NearbyTicket(), clock, waits)
        try {
            link.allow(SAY_MS)
            writeFrame(link.output, nearbyUnpairMessage(left))
            readFrame(link.input)
        } finally {
            link.abort()
        }
    } catch (_: Exception) {
        // It learns at its next try that it is not paired.
    }
}

/** [sendUnpair] on a thread of its own. */
internal fun tellUnpaired(
    device: NearbyDevice, ownTailnet: () -> InetAddress?, identity: NearbyIdentity, left: Boolean
) {
    thread(name = "nearby-unpair", isDaemon = true) {
        sendUnpair(device, ownTailnet, identity, SystemClock::elapsedRealtime, left = left)
    }
}
