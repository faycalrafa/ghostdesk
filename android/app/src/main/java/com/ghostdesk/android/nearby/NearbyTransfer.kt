package com.ghostdesk.android.nearby

import java.io.EOFException
import java.io.IOException
import java.io.InputStream
import java.net.InetAddress
import java.net.Socket
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.atomic.AtomicReference
import kotlin.concurrent.thread

internal const val NEARBY_CHUNK = 64 * 1024
const val BT_FILES_MAX = 1L shl 20
const val BT_CHUNK_BYTES = 4096

/** On a slow link, more at once would take longer than [NearbyWaits.idle] although bytes keep moving. */
private const val PIECE = 16 * 1024

/** To reach a device on one route while another remains. */
private const val FIRST_ROUTE_MS = 2_000L

/** How long to wait, in milliseconds. Only tests use other values. */
class NearbyWaits(
    val handshake: Long = HANDSHAKE_MS, val offer: Long = 10_000, val answer: Long = 60_000, val reply: Long = 70_000,
    /** In which at least 1 KiB must arrive. */
    val idle: Long = 30_000,
    /** For one message of a pairing. */
    val step: Long = 10_000,
    /** For the other device's own request, when both owners asked at once. */
    val crossing: Long = 5_000
)

enum class NearbyState { ACTIVE, DONE, REFUSED, FAILED, CANCELLED }

/** How a transfer ended. [reason] is one of [NearbyException], or empty. */
data class NearbyResult(val state: NearbyState, val reason: String = "")

/** One transfer, for the screens and notifications. [files] is empty until files to send have been read. */
data class NearbyTransfer(
    val id: String,
    val incoming: Boolean,
    val peerId: String,
    val peerName: String,
    val files: List<NearbyFile> = emptyList(),
    val done: Long = 0,
    /** Null while it waits for the receiver's answer. */
    val state: NearbyState? = null,
    val reason: String = "",
    /** It arrived through Tailscale. */
    val overTailnet: Boolean = false,
    /** From a paired device, so nobody was asked. */
    val direct: Boolean = false,
    /** The stored one of a paired device and otherwise the claimed one; empty when there is none. */
    val peerUser: String = "",
    /** Somebody who is not paired uses this phone's username. */
    val claimsOwnUser: Boolean = false
) {
    val total: Long get() = files.sumOf { it.size }
    val finished: Boolean get() = state != null && state != NearbyState.ACTIVE

    /** Worth keeping the app alive for. A request nobody has accepted is not. */
    internal val running: Boolean get() = !finished && (!incoming || state == NearbyState.ACTIVE)
}

/** Lets the user answer or cancel one transfer, from any thread. */
class NearbyTicket {
    internal enum class Answer { NONE, YES, NO, CLOSED }

    private val answer = AtomicReference(Answer.NONE)
    private var socket: Socket? = null
    private var orderly = false

    @Volatile
    var cancelled = false
        private set

    /** False when the request has already ended or been answered. */
    fun answer(accept: Boolean): Boolean =
        !cancelled && answer.compareAndSet(Answer.NONE, if (accept) Answer.YES else Answer.NO)

    @Synchronized
    fun cancel() {
        cancelled = true
        socket?.let { if (orderly) NearbyWatchdog.closeSoon(it) else it.closeQuietly() }
    }

    /** The connection stands: from now on cancelling leaves a moment to say goodbye. */
    @Synchronized
    internal fun connected() {
        orderly = true
    }

    /** The answer so far. With [last], none can be given any more. */
    internal fun take(last: Boolean): Answer {
        if (last) answer.compareAndSet(Answer.NONE, Answer.CLOSED)
        return answer.get()
    }

    /** Cancelling closes this socket. If [orderly], as when receiving, there is a moment to say goodbye first. */
    @Synchronized
    internal fun attach(socket: Socket, orderly: Boolean) {
        this.socket = socket
        this.orderly = orderly
        if (cancelled) socket.closeQuietly()
    }
}

/** What happens during a transfer, called on its thread. */
interface NearbyEvents {
    /** Someone asks to send. Answer through [ticket], now or later. */
    fun onRequest(peerId: String, offer: NearbyOffer, ticket: NearbyTicket) {}
    /** A paired device sends. Comes instead of [onRequest], and nobody is asked. */
    fun onDirect(peerId: String, offer: NearbyOffer, ticket: NearbyTicket) {}
    /** A device told where it can be reached. Only possible instead of a request. */
    fun onHello(peerId: String, hello: NearbyHello) {}
    fun onActive() {}
    fun onProgress(bytes: Long) {}

    /** Only after [onRequest] or [onDirect], or when sending. The connection may stay open a moment longer. */
    fun onEnd(result: NearbyResult) {}
}

/** A file to send. [open] is called when its turn comes. */
class NearbySource(val name: String, val size: Long, val open: () -> InputStream?)

/** A steady clock in milliseconds. */
fun nearbyClock(): Long = System.nanoTime() / 1_000_000

internal class Stopped(val result: NearbyResult) : Exception()

internal fun failed(reason: String) = NearbyResult(NearbyState.FAILED, reason)
internal val cancelled = NearbyResult(NearbyState.CANCELLED)

/** As below, to a device at one known address. */
fun sendFiles(
    address: InetAddress, port: Int, expectedId: String, identity: NearbyIdentity,
    name: String, sources: List<NearbySource>, ticket: NearbyTicket, events: NearbyEvents,
    clock: () -> Long = ::nearbyClock, waits: NearbyWaits = NearbyWaits(), user: String = ""
): NearbyResult = sendFiles(
    NearbyDevice(expectedId, "", "", address, port), { null }, identity, name, sources, ticket, events, clock, waits, user
)

/**
 * Connects to [device] on the first of its routes that works, asks, and sends [sources]. Blocks until the end.
 * [ownTailnet] is this phone's address on Tailscale. Once the request is sent there is no second try: the user
 * there may have seen it.
 */
fun sendFiles(
    device: NearbyDevice, ownTailnet: () -> InetAddress?, identity: NearbyIdentity,
    name: String, sources: List<NearbySource>, ticket: NearbyTicket, events: NearbyEvents,
    clock: () -> Long = ::nearbyClock, waits: NearbyWaits = NearbyWaits(), user: String = "",
    dialBluetooth: NearbyBluetoothDialer? = null,
    ensureFast: ((String) -> Boolean)? = null,
    /** The device as it is listed now, with the route [ensureFast] added. */
    current: (String) -> NearbyDevice? = { null }
): NearbyResult {
    val result = try {
        val offer = NearbyOffer(nearbyName(name), "phone", sources.map { NearbyFile(it.name, it.size) }, user = user).encode()
        val total = sources.sumOf { it.size }
        val btOnly = device.routes.isNotEmpty() && device.routes.all { it.bluetooth }
        var triedFast = false
        var target = device
        if (btOnly && total > BT_FILES_MAX) {
            triedFast = true
            if (ensureFast?.invoke(device.id) != true) throw NearbyException("slow")
            target = current(device.id) ?: device
        }
        var usedRoute: NearbyRoute? = null
        val link = reach(target, ownTailnet, identity, ticket, clock, waits, dialBluetooth = dialBluetooth) { usedRoute = it }
        val overBt = usedRoute?.bluetooth == true
        if (overBt && total > BT_FILES_MAX) {
            link.abort()
            if (!triedFast) ensureFast?.invoke(device.id)
            throw NearbyException("slow")
        }
        Sending(link, ticket, waits, events, if (overBt) BT_CHUNK_BYTES else PIECE).run(offer, sources)
    } catch (e: NearbyException) {
        failed(e.reason)
    }
    return (if (ticket.cancelled && result.state != NearbyState.DONE) cancelled else result).also(events::onEnd)
}

/** How `reach/` opens a stream to a device: over its own channel when [via] is empty, else passed on by [via]. */
internal fun interface ReachDial {
    fun dial(via: String, id: String): Socket?
}

/** Set by [NearbyHub]; every way of dialling goes through it for a REACH route. */
@Volatile
internal var nearbyReachDial: ReachDial? = null

internal typealias NearbyBluetoothDialer = (
    route: NearbyRoute,
    expectedId: String,
    identity: NearbyIdentity,
    ticket: NearbyTicket,
    clock: () -> Long,
    waits: NearbyWaits
) -> NearbyLink

internal fun reach(
    device: NearbyDevice, ownTailnet: () -> InetAddress?, identity: NearbyIdentity,
    ticket: NearbyTicket, clock: () -> Long, waits: NearbyWaits,
    dialBluetooth: NearbyBluetoothDialer? = null,
    /** Gets the route that worked. */
    used: (NearbyRoute) -> Unit = {}
): NearbyLink {
    var problem = NearbyException("unreachable")
    for ((index, route) in device.routes.withIndex()) {
        if (ticket.cancelled) break
        try {
            return reach(device.id, route, index == device.routes.lastIndex, ownTailnet, identity, ticket, clock, waits, dialBluetooth)
                .also { used(route) }
        } catch (e: NearbyException) {
            // That another device answered matters more than that a later route is dead.
            if (problem.reason != "identity") problem = e
        }
    }
    throw problem
}

private fun reach(
    id: String, route: NearbyRoute, last: Boolean, ownTailnet: () -> InetAddress?, identity: NearbyIdentity,
    ticket: NearbyTicket, clock: () -> Long, waits: NearbyWaits,
    dialBluetooth: NearbyBluetoothDialer?
): NearbyLink {
    if (route.bluetooth) {
        val dial = dialBluetooth ?: throw NearbyException("unreachable")
        return dial(route, id, identity, ticket, clock, waits)
    }
    if (route.kind == NearbyRouteKind.REACH) {
        val stream = nearbyReachDial?.dial(route.via, id) ?: throw NearbyException("unreachable")
        ticket.attach(stream, orderly = false)
        return nearbySecureStream(stream, id, identity, client = true, clock = clock, handshakeMs = waits.handshake)
    }
    // Without Tailscale such an address may belong to anybody.
    if (route.tailnet && ownTailnet() == null) throw NearbyException("unreachable")
    lateinit var socket: Socket
    var limit: NearbyWatchdog? = null
    try {
        val newSocket = { if (route.direct) DirectNetwork.socket() else Socket() }
        val link = nearbyConnect(route.address, route.port, id, identity, clock, waits.handshake, newSocket) {
            socket = it
            ticket.attach(it, orderly = false)
            if (!last) limit = NearbyWatchdog(it, clock).apply { allow(FIRST_ROUTE_MS - NEARBY_GRACE_MS) }
        }
        limit?.close()
        if (socket.isClosed || route.tailnet && !isOverTailnet(route.address, socket.localAddress, ownTailnet())) {
            link.abort()
            throw NearbyException("unreachable")
        }
        return link
    } finally {
        limit?.close()
    }
}

/**
 * The receiver may speak at any time, so a second thread reads. When the time is up, dropping the link also
 * ends a blocked write, which has no timeout of its own.
 */
private class Sending(
    private val link: NearbyLink, private val ticket: NearbyTicket,
    private val waits: NearbyWaits, private val events: NearbyEvents,
    private val pieceSize: Int = PIECE
) {
    private val replies = LinkedBlockingQueue<Result<NearbyReply>>()

    @Volatile
    private var late = "connection"

    private fun listen() {
        link.onTick = { if (ticket.cancelled || link.late) throw Stopped(failed(late)) }
        while (true) {
            val reply = runCatching { NearbyReply.parse(readFrame(link.input)) }
            if (reply.isSuccess) {
                replies.add(reply)
                continue
            }
            // Closed from here because the time was up: not the receiver's doing.
            replies.add(if (link.late) Result.failure(Stopped(failed(late))) else reply)
            return link.abort()
        }
    }

    fun run(offer: String, sources: List<NearbySource>): NearbyResult {
        link.allow(waits.offer)
        thread(name = "nearby-replies", isDaemon = true) { listen() }
        val result = try {
            ask(offer) ?: stream(sources)
        } catch (_: IOException) {
            // Writing failed. What the receiver said last, or how reading ended, tells why.
            link.allow(1_000)
            conclude(null)
        }
        link.allow(1_000) // the goodbye must not block either
        link.finish(0)
        return result
    }

    /** Null when accepted. */
    private fun ask(offer: String): NearbyResult? {
        writeFrame(link.output, offer)
        late = "timeout"
        link.allow(waits.reply)
        val reply = replies.take().getOrElse { return broken(it) }
        late = "connection"
        return when (reply.type) {
            "accept" -> null
            "refuse" -> NearbyResult(NearbyState.REFUSED, reply.reason.orEmpty())
            else -> failed("invalid")
        }
    }

    private fun stream(sources: List<NearbySource>): NearbyResult {
        events.onActive()
        val buffer = ByteArray(pieceSize)
        var done = 0L
        for (source in sources) {
            val input = attempt { source.open() } ?: return failed("storage")
            input.use {
                var left = source.size
                while (left > 0) {
                    val got = attempt { it.read(buffer, 0, minOf(left, pieceSize.toLong()).toInt()) } ?: return failed("storage")
                    if (got < 0) return failed("size")
                    // The receiver speaks early only to report a problem.
                    if (replies.isNotEmpty()) return conclude(null)
                    link.allow(waits.idle)
                    link.output.write(buffer, 0, got)
                    left -= got
                    done += got
                    events.onProgress(done)
                }
            }
        }
        link.output.flush()
        link.allow(waits.idle)
        return conclude(sources.size)
    }

    /** Null for whatever a content provider throws, which must not end the app. */
    private fun <T> attempt(block: () -> T): T? = runCatching(block).getOrNull()

    /** The reply that ends the transfer; [sent] is null when not everything was sent. */
    private fun conclude(sent: Int?): NearbyResult {
        val reply = replies.take().getOrElse { return broken(it) }
        return when {
            reply.type == "error" -> failed(reply.reason.orEmpty())
            reply.type == "done" && reply.saved == sent?.toLong() -> NearbyResult(NearbyState.DONE)
            else -> failed("invalid")
        }
    }

    private fun broken(e: Throwable) = when (e) {
        is Stopped -> e.result
        is NearbyException -> failed(e.reason)
        is EOFException -> cancelled // the receiver leaves without a word only when its user cancels
        else -> failed("connection")
    }
}
