package com.ghostdesk.android.ui.hub

import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyAccess
import com.ghostdesk.android.nearby.NearbyAccessState
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.nearbyPlain
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

/** What the access is for. */
sealed interface HubPurpose {
    data object View : HubPurpose
    data object Paste : HubPurpose
    data object CopyUrl : HubPurpose
    data class Text(val text: String) : HubPurpose
}

/** Formats a remote desktop URL, attaching `/t/<token>` when a token is present. */
internal fun formatRemoteDesktopUrl(baseUrl: String, token: String): String {
    val base = baseUrl.trimEnd('/')
    return if (token.isNotBlank()) "$base/t/${token.trim()}" else base
}

/** A request that still waits. [trusted] is false for a device that is not paired. */
data class HubPending(val accessId: String, val key: String, val trusted: Boolean, val purpose: HubPurpose)

/** A computer that let this phone in. [machine] carries the granted address and token and is never saved. */
data class HubGrant(val machine: SavedMachine, val trusted: Boolean, val purpose: HubPurpose)

/** Why a request to control was not granted, in the words of the desktop. */
internal fun nearbyAccessFailure(reason: String): String = when (reason) {
    "declined" -> "The other computer refused."
    "cancelled" -> "The request was cancelled."
    "timeout" -> "Nobody answered in time."
    "busy" -> "The other computer is busy with other requests. Try again shortly."
    "limit" -> "Too many requests were not accepted. Try again in ten minutes."
    "hidden" -> "The other computer does not accept requests from this one."
    "unavailable" -> "The other computer cannot be reached that way."
    "invalid" -> "The devices did not understand each other. Update GhostDesk on both."
    "unreachable" -> "The other computer could not be reached."
    "identity" -> "Another device answered in its place."
    "connection" -> "The connection was lost."
    else -> "The request failed."
}

/** The reasons after which the saved address of a computer is still worth a try. */
private val NOT_REACHED = setOf("unreachable", "connection", "timeout", "unavailable")

/** Whose permission is awaited: the username, or else the device's name. */
internal fun hubOwner(item: HubItem): String = nearbyPlain(item.user.ifEmpty { item.name })

/** The requests to control that the hub started, from asking to the grant or the refusal. */
class HubConnect(
    scope: CoroutineScope,
    access: StateFlow<List<NearbyAccess>>,
    private val request: (NearbyDevice) -> String?,
    private val abort: (String) -> Unit,
    private val onMessage: (String) -> Unit,
    /** Opens a saved computer without a request, at an address that is already known. */
    private val fallback: (SavedMachine, (SavedMachine) -> Unit) -> Unit
) {
    private val waiting = MutableStateFlow(emptyList<HubPending>())
    val pending: StateFlow<List<HubPending>> = waiting.asStateFlow()

    private val granted = MutableStateFlow<HubGrant?>(null)
    /** The newest grant, until [taken]. */
    val grant: StateFlow<HubGrant?> = granted.asStateFlow()

    private val names = mutableMapOf<String, HubItem>()

    init {
        scope.launch { access.collect { list -> list.filter { it.finished }.forEach(::end) } }
    }

    /** One request per card at a time. */
    fun start(item: HubItem, purpose: HubPurpose) {
        val device = item.device ?: return
        if (waiting.value.any { it.key == item.key }) return
        val id = request(device) ?: return onMessage("Too many requests are waiting. Try again shortly.")
        names[id] = item
        waiting.update { it + HubPending(id, item.key, item.own, purpose) }
    }

    fun cancel(key: String) {
        val mine = waiting.value.filter { it.key == key }
        waiting.update { it - mine.toSet() }
        mine.forEach { names.remove(it.accessId); abort(it.accessId) }
    }

    fun taken() {
        granted.value = null
    }

    private fun end(access: NearbyAccess) {
        val asked = waiting.value.find { it.accessId == access.id } ?: return
        val item = names.remove(access.id) ?: return
        waiting.update { it - asked }
        if (access.state != NearbyAccessState.GRANTED) {
            val saved = item.machine
            if (saved != null && (asked.purpose == HubPurpose.View || asked.purpose == HubPurpose.CopyUrl) && access.reason in NOT_REACHED) {
                return fallback(saved) { granted.value = HubGrant(it, true, asked.purpose) }
            }
            return onMessage("${nearbyPlain(item.name)}: ${nearbyAccessFailure(access.reason)}")
        }
        val machine = SavedMachine(item.machine?.id.orEmpty(), item.name, access.url, access.token)
        granted.value = HubGrant(machine, asked.trusted, asked.purpose)
    }
}
