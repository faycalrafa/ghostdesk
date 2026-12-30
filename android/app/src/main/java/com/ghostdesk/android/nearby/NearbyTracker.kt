package com.ghostdesk.android.nearby

import java.net.Socket
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

private const val PROGRESS_MS = 200L
private const val SPEED_MS = 500L
private const val TRANSFERS_MAX = 16

/** The transfers and how to stop those that run. [show] gets every change. Safe from any thread. */
internal class NearbyTransfers(private val show: (NearbyTransfer) -> Unit) {
    private val entries = MutableStateFlow(emptyList<NearbyTransfer>())
    private val tickets = ConcurrentHashMap<String, NearbyTicket>()

    /** Newest first, with the last finished ones. */
    val list: StateFlow<List<NearbyTransfer>> = entries.asStateFlow()

    fun add(transfer: NearbyTransfer, ticket: NearbyTicket): String {
        tickets[transfer.id] = ticket
        entries.update { list ->
            val old = list.filter { it.finished }.drop(TRANSFERS_MAX - 1).toSet()
            listOf(transfer) + (list - old).filter { it.id != transfer.id } // one that goes on takes its own place
        }
        show(transfer)
        return transfer.id
    }

    /** One that nobody works on now. */
    fun restore(transfer: NearbyTransfer) = entries.update { list -> if (list.any { it.id == transfer.id }) list else list + transfer }

    fun edit(id: String, change: (NearbyTransfer) -> NearbyTransfer) {
        entries.update { list -> list.map { if (it.id == id) change(it) else it } }
        entries.value.find { it.id == id }?.let(show)
    }

    /** Null once it has ended. */
    fun ticket(id: String): NearbyTicket? = tickets[id]

    fun done(id: String) {
        tickets.remove(id)
    }

    fun cancelAll() = tickets.values.forEach { it.cancel() }

    fun dismiss(id: String) = entries.update { list -> list.filterNot { it.id == id && it.finished } }
}

/**
 * Keeps one transfer in the list and in the notifications up to date. [from] is the connection of an incoming one;
 * [id] is that of one that this phone sends.
 */
internal class NearbyTracker(
    private var id: String, private val from: Socket?, private val clock: () -> Long,
    private val heard: (peerId: String, hello: NearbyHello) -> Unit,
    private val paired: (String) -> NearbyPaired?, private val ownUser: () -> String?,
    /** Lists a new transfer and returns its id. */
    private val add: (NearbyTransfer, NearbyTicket) -> String,
    private val edit: (String, (NearbyTransfer) -> NearbyTransfer) -> Unit,
    private val active: () -> Unit, private val end: (String) -> Unit
) : NearbyEvents {
    private var shownMs = 0L
    private var toldMs = 0L
    private var told = -1L
    private var speed = 0.0
    private val overTailnet = isTailnetAddress(from?.inetAddress) // the guard has checked the rest

    override fun onHello(peerId: String, hello: NearbyHello) {
        heard(peerId, hello)
    }

    override fun onRequest(peerId: String, offer: NearbyOffer, ticket: NearbyTicket) {
        id = add(
            NearbyTransfer(
                offer.tid.ifEmpty { UUID.randomUUID().toString() }, true, peerId, offer.name, offer.files, overTailnet = overTailnet,
                peerUser = offer.user, claimsOwnUser = nearbySameUser(offer.user, ownUser()), tid = offer.tid
            ),
            ticket
        )
    }

    override fun onDirect(peerId: String, offer: NearbyOffer, ticket: NearbyTicket) = known(peerId, offer, ticket, null)
    override fun onGoOn(peerId: String, offer: NearbyOffer, ticket: NearbyTicket, part: NearbyPart) = known(peerId, offer, ticket, part)

    private fun known(peerId: String, offer: NearbyOffer, ticket: NearbyTicket, part: NearbyPart?) {
        val known = paired(peerId)
        id = add(
            NearbyTransfer(
                offer.tid.ifEmpty { UUID.randomUUID().toString() }, true, peerId, known?.name ?: offer.name, offer.files,
                part?.let { it.before + it.at } ?: 0, NearbyState.ACTIVE, overTailnet = overTailnet, direct = true,
                peerUser = known?.user?.ifEmpty { null } ?: offer.user, tid = offer.tid, where = part?.where.orEmpty()
            ),
            ticket
        )
    }

    override fun onActive() {
        edit(id) { it.copy(state = NearbyState.ACTIVE) }
        active()
    }

    override fun onSaved(where: String) = edit(id) { if (it.where.isEmpty()) it.copy(where = where) else it }

    override fun onProgress(bytes: Long) {
        val now = clock()
        if (told < 0) {
            told = bytes
            toldMs = now
        } else if (now - toldMs >= SPEED_MS) {
            val step = (bytes - told) * 1000.0 / (now - toldMs)
            speed = if (speed > 0) 0.5 * speed + 0.5 * step else step
            told = bytes
            toldMs = now
        }
        if (now - shownMs < PROGRESS_MS) return
        shownMs = now
        edit(id) { it.copy(done = bytes, speed = speed.toLong()) }
    }

    override fun onEnd(result: NearbyResult) {
        end(id)
        edit(id) {
            val done = if (result.state == NearbyState.DONE) it.total else it.done
            it.copy(state = result.state, reason = result.reason, done = done, speed = 0)
        }
    }
}
