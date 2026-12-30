package com.ghostdesk.android.ui.hub

import com.ghostdesk.android.master.MasterState
import com.ghostdesk.android.master.ServerState
import com.ghostdesk.android.nearby.CanAnswer
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.Way
import com.ghostdesk.android.reach.NetState
import java.text.DateFormat
import java.util.Date

internal data class ConnectionLine(val label: String, val value: String, val code: Boolean = false)

internal data class ConnectionFacts(
    val title: String,
    val now: List<ConnectionLine> = emptyList(),
    val otherWays: List<ConnectionLine> = emptyList(),
    val whenAway: List<ConnectionLine> = emptyList(),
    val server: List<ConnectionLine> = emptyList(),
    val media: List<ConnectionLine> = emptyList()
)

internal fun messageWay(online: Boolean, nodes: List<String>, relays: Int): String = when {
    online -> "Straight to this device"
    nodes.isNotEmpty() -> "Kept on ${nodes.first()} until they are back"
    relays > 0 -> "Through $relays Nostr relays, up to 45 KB each"
    else -> "Wait on this phone until they are back"
}

private fun formatSince(ms: Long): String {
    if (ms <= 0L) return ""
    return runCatching { DateFormat.getTimeInstance(DateFormat.SHORT).format(Date(ms)) }.getOrDefault("")
}

internal fun connectionFacts(
    device: NearbyDevice?,
    ways: List<Way>,
    answer: CanAnswer?,
    net: NetState,
    nodes: List<String>,
    own: List<String>,
    title: String = device?.name.orEmpty(),
    masters: MasterState = MasterState(),
    mediaPath: String? = null,
    awayReason: String? = null
): ConnectionFacts {
    val online = device != null
    val nowLines = if (!online) {
        listOf(ConnectionLine("Status", awayReason ?: "Not in reach. Only messages go through."))
    } else {
        val current = ways.firstOrNull { it.current } ?: ways.firstOrNull()
        val list = mutableListOf<ConnectionLine>()
        current?.let { list += ConnectionLine("Connected by", it.words) }
        val peerAddr = current?.address?.ifEmpty { null } ?: answer?.peerAddress?.hostAddress
        if (!peerAddr.isNullOrEmpty()) list += ConnectionLine("Their address", peerAddr, code = true)
        if (own.isNotEmpty()) list += ConnectionLine("This phone's address", own.joinToString(", "), code = true)
        if (current != null && current.through.isNotEmpty()) {
            val via = if (current.code.isNotEmpty()) "${current.through} (${current.code})" else current.through
            list += ConnectionLine("Passed on by", via)
        }
        answer?.rttMs?.takeIf { it >= 0 }?.let { list += ConnectionLine("Answers in", "$it ms") }
        current?.sinceMs?.takeIf { it > 0 }?.let { formatSince(it) }?.takeIf { it.isNotEmpty() }?.let {
            list += ConnectionLine("Connected since", it)
        }
        answer?.app?.takeIf { it.isNotEmpty() }?.let { list += ConnectionLine("Lightsout version", it, code = true) }
        list
    }
    val otherLines = ways.filterNot { it.current }.map { w ->
        val detail = listOf(w.address, w.through.takeIf { it.isNotEmpty() }?.let { "through $it" }.orEmpty())
            .filter { it.isNotEmpty() }.joinToString(" · ")
        ConnectionLine(w.words, detail.ifEmpty { "Available" }, code = w.address.isNotEmpty())
    }
    val awayLines = listOf(ConnectionLine("Messages", messageWay(online, nodes, net.relays)))
    val serverLines = buildServerLines(device, masters)
    val mediaLines = mediaPath?.takeIf { it.isNotEmpty() }?.let { listOf(ConnectionLine("Sound and pictures", it)) }.orEmpty()
    return ConnectionFacts(
        title = title.ifEmpty { "Connection" },
        now = nowLines,
        otherWays = otherLines,
        whenAway = awayLines,
        server = serverLines,
        media = mediaLines
    )
}

private fun buildServerLines(device: NearbyDevice?, masters: MasterState): List<ConnectionLine> {
    val active: ServerState? = masters.servers.firstOrNull { it.url == masters.source } ?: masters.servers.firstOrNull { it.state == "ready" }
    val inUse = if (active != null) {
        val label = listOf(active.id.take(8), active.region).filter { it.isNotEmpty() }.joinToString(" · ")
        label.ifEmpty { active.url }
    } else "None"
    val reachRoute = device?.routes?.firstOrNull { it.kind == NearbyRouteKind.REACH && it.via.isEmpty() }
    val relayText = when (reachRoute?.relay) {
        "relay443" -> "${active?.id?.take(8) ?: "Server"} over port 443"
        "relay" -> "${active?.id?.take(8) ?: "Server"} over UDP"
        else -> "Not needed"
    }
    val lines = mutableListOf(
        ConnectionLine("In use", inUse),
        ConnectionLine("Relay for this device", relayText)
    )
    return lines
}

internal fun connectionText(facts: ConnectionFacts): String {
    val all = facts.now + facts.otherWays + facts.whenAway + facts.server + facts.media
    return all.joinToString("\n") { "${it.label}: ${it.value}" }
}
