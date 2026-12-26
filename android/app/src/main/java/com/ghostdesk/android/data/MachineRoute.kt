package com.ghostdesk.android.data

import java.net.URI
import kotlin.coroutines.coroutineContext
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/** Whether the host of [url] is a literal IPv4 address of a local network. Tailscale's 100.64/10 and names are not. */
internal fun isLanAddress(url: String): Boolean {
    val host = runCatching { URI(url).host }.getOrNull() ?: return false
    val parts = host.split('.')
    if (parts.size != 4) return false
    val n = parts.map { part -> part.toIntOrNull()?.takeIf { it in 0..255 } ?: return false }
    return n[0] == 10 || n[0] == 172 && n[1] in 16..31 || n[0] == 192 && n[1] == 168 || n[0] == 169 && n[1] == 254
}

/**
 * The address to open [machine] at, asking all at once, each with its own token. A local answer wins at once;
 * another one wins after [lanFirstMs], or once every local address has failed. Null when nobody answers.
 */
internal suspend fun pickAddress(
    machine: SavedMachine,
    probe: suspend (MachineAddress) -> MachineStatus,
    lanFirstMs: Long = 1200
): MachineAddress? {
    val all = listOf(MachineAddress(machine.baseUrl, machine.token)) + machine.addresses
    if (all.size == 1) return all.first()
    // Not children of the caller: a probe blocked on the network must not delay the winner.
    val scope = CoroutineScope(coroutineContext.minusKey(Job) + SupervisorJob())
    try {
        // A null says that the local addresses had their head start.
        val answers = Channel<Pair<MachineAddress, MachineStatus>?>(Channel.UNLIMITED)
        all.forEach { scope.launch { answers.send(it to probe(it)) } }
        scope.launch {
            delay(lanFirstMs)
            answers.send(null)
        }
        var left = all.size
        var lanLeft = all.count { isLanAddress(it.url) }
        var late = false
        var other: MachineAddress? = null
        while (left > 0) {
            val answer = answers.receive()
            if (answer == null) {
                late = true
            } else {
                val (address, status) = answer
                val counts = status is MachineStatus.Online &&
                    (status.deviceId.isEmpty() || status.deviceId == machine.deviceId)
                val lan = isLanAddress(address.url)
                left--
                if (lan) lanLeft--
                if (counts && lan) return address
                if (counts && other == null) other = address
            }
            if (other != null && (late || lanLeft == 0)) return other
        }
        return other
    } finally {
        scope.cancel()
    }
}
