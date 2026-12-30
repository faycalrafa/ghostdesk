package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import java.io.EOFException
import java.net.Socket

private const val SPARE_SPACE = 64L shl 20
private const val LINGER_MS = 2_000L

/** From the start of the handshake until a hello must be answered. */
private const val HELLO_MS = 10_000L

/** A sender that brings less than this while [NearbyWaits.idle] passes counts as idle. */
private const val PROGRESS_MIN = 1024

/** So often is written down how far a file that can go on has come. */
private const val TELL_BYTES = 16L shl 20

/** Transfers with a `tid` that are being received, by it. */
private val running = java.util.concurrent.ConcurrentHashMap<String, NearbyTicket>()

/** Where received files go. A [NearbyException] thrown here gives its own reason, anything else is `storage`. */
interface NearbyStore {
    fun freeBytes(): Long

    /** [name] is a plain file name. An existing file must be kept. */
    fun create(name: String): Saver

    /** Goes on with the part at [location], cut to [at] bytes, of a file called [name]; null when it is gone or shorter. */
    fun reopen(location: String, at: Long, name: String): Saver? = null

    /** Removes a part that nobody goes on with. */
    fun drop(location: String) {}

    /** Exactly one of [commit], [discard] and [keep] ends it; [discard] also follows a failed [commit]. */
    interface Saver {
        fun write(buffer: ByteArray, count: Int)
        fun commit()
        fun discard()

        /** Leaves the part for [reopen] and returns its [location]; empty when that is not possible. */
        fun keep(): String {
            discard()
            return ""
        }

        /** Where the file is, also while it is written: a link or a path; empty when not told. */
        val location: String get() = ""
    }
}

/**
 * Serves one accepted connection to the end and closes it. [visit] comes from [NearbyGuard.enter].
 * Null when nothing was asked of the user, as after a hello, which is answered with [name].
 * [pairing] knows the paired devices, takes requests to pair, and decides together with [visible] who may ask at all.
 * Cancelling [ticket] ends it at any point. It throws nothing: whatever a
 * stranger's connection causes must not end the app.
 */
fun receiveFiles(
    socket: Socket, visit: NearbyGuard.Visit, identity: NearbyIdentity, visible: () -> Boolean,
    store: NearbyStore, events: NearbyEvents,
    clock: () -> Long = ::nearbyClock, waits: NearbyWaits = NearbyWaits(), ticket: NearbyTicket = NearbyTicket(),
    name: () -> String = { "" }, pairing: NearbyPairer? = null, services: NearbyServices? = null,
    answerIps: () -> List<String> = { emptyList() },
    answerPeers: (String) -> List<NearbyPeerHint> = { emptyList() },
    /** Answers the message `join`: peer, text, over Bluetooth, blocked. */
    join: ((String, String, Boolean, Boolean) -> String)? = null,
    /** What was received of transfers that can go on (R27). */
    parts: NearbyParts? = null
): NearbyResult? = visit.use {
    try {
        ticket.attach(socket, orderly = true)
        val helloEnd = clock() + HELLO_MS
        val link = nearbyAccept(socket, identity, clock, waits.handshake)
        Receiving(link, visit, store, events, clock, waits, ticket, name, pairing, services, helloEnd, answerIps, answerPeers, join, parts).run(visible)
    } catch (_: NearbyException) {
        null // the handshake failed
    } catch (e: Throwable) { // errors too, such as a full stack or no memory
        AppLog.e("Nearby", "A connection was dropped: $e")
        null
    } finally {
        socket.closeQuietly()
    }
}

private class Receiving(
    private val link: NearbyLink, private val visit: NearbyGuard.Visit, private val store: NearbyStore,
    private val events: NearbyEvents, private val clock: () -> Long, private val waits: NearbyWaits,
    private val ticket: NearbyTicket, private val name: () -> String, private val pairing: NearbyPairer?,
    private val services: NearbyServices?, private val helloEnd: Long,
    private val answerIps: () -> List<String>, private val answerPeers: (String) -> List<NearbyPeerHint>,
    private val join: ((String, String, Boolean, Boolean) -> String)?, private val parts: NearbyParts?
) {
    private var done = 0L

    /** [done] when the time was last extended. Across files, or many small ones would seem slow. */
    private var mark = 0L

    fun run(visible: () -> Boolean): NearbyResult? = try {
        serve(visible)
    } finally {
        link.abort()
    }

    private fun serve(visible: () -> Boolean): NearbyResult? {
        if (pairing?.trusts(link.peerId) == true && !visit.settle()) return null
        link.allow(waits.offer)
        link.onTick = {
            if (ticket.cancelled) throw Stopped(cancelled)
            if (link.late) throw Stopped(failed("connection"))
        }
        val text = try {
            readFrame(link.input)
        } catch (_: NearbyException) {
            "" // refused below
        } catch (_: Exception) {
            return null
        }
        if (!visit.settle()) return null
        val direct = pairing?.trusts(link.peerId) == true
        // A friend may ask when only paired devices may, but it may not try passkeys.
        val unpairedOnly = pairing?.admits(link.peerId) == false
        val closed = when {
            !visible() || unpairedOnly && services?.welcomes(link.peerId) != true -> "hidden"
            !direct && visit.blocked(clock()) -> "limit" // an address says nothing about a known key
            else -> null
        }
        // Showing a code is leave enough, also while only paired devices may ask.
        if (join != null && messageType(text) == "join") {
            close(join.invoke(link.peerId, text, visit.bluetooth, !direct && visit.blocked(clock())), LINGER_MS)
            return null
        }
        if (visit.bluetooth && messageType(text) == "connect") {
            close(NearbyReply.refuse("unavailable"))
            return null
        }
        if (pairing != null && messageType(text) == "unpair") {
            unpaired(pairing, closed, nearbyUnpairLeft(text))
            return null
        }
        if (NearbyHello.isHello(text)) {
            answerHello(text, closed)
            return null
        }
        if (pairing != null && NearbyPairAsk.isPair(text)) {
            pairing.asked(link, visit, ticket, text, if (unpairedOnly) "hidden" else closed)
            return null
        }
        if (services != null && messageType(text) == "service") {
            services.asked(link, visit, ticket, text, closed)
            return null
        }
        val offer = try {
            NearbyOffer.parse(text)
        } catch (_: NearbyException) {
            null
        }
        // Not over Bluetooth, and not for what this phone does not know how to keep.
        val tid = offer?.tid.orEmpty().takeIf { parts != null && !visit.bluetooth }.orEmpty()
        var part: NearbyPart? = null
        val refusal = when {
            closed != null -> closed
            offer == null -> "invalid"
            visit.bluetooth && offer.total > BT_FILES_MAX -> "slow"
            else -> try {
                if (tid.isNotEmpty()) part = parts!!.offered(link.peerId, offer)
                when {
                    part == null && !direct && !visit.ask(link.peerId) -> "busy"
                    else -> spaceProblem(offer.total - (part?.let { it.before + it.at } ?: 0))?.also { if (part == null) visit.withdraw() else parts?.end(tid, keep = true) }
                }
            } catch (e: NearbyException) {
                // The old connection is dead, or the sender would not come again: it makes room.
                if (e.reason == "busy") running.remove(tid)?.cancel()
                e.reason
            }
        }
        if (refusal != null || offer == null) {
            close(NearbyReply.refuse(refusal ?: "invalid"))
            return null
        }
        return receive(offer, tid, part, direct)
    }

    /** The owner said yes to a transfer that goes on already. */
    private fun receive(offer: NearbyOffer, tid: String, part: NearbyPart?, trusted: Boolean): NearbyResult {
        val direct = trusted || part != null
        if (part != null) events.onGoOn(link.peerId, offer, ticket, part) else if (direct) events.onDirect(link.peerId, offer, ticket) else events.onRequest(link.peerId, offer, ticket)
        var accepted = direct
        val result = try {
            val answer = if (direct) NearbyResult(NearbyState.ACTIVE) else waitForAnswer()
            accepted = answer.state == NearbyState.ACTIVE
            if (!direct) visit.answered(accepted, clock())
            if (accepted) {
                val goesOn = tid.isNotEmpty() && (part != null || parts!!.begin(link.peerId, offer.name, offer))
                if (goesOn) running[tid] = ticket
                events.onActive()
                save(offer.files, if (goesOn) tid else "", part).let { if (goesOn) settle(tid, it) else it }
            } else answer
        } catch (e: Throwable) {
            if (tid.isNotEmpty()) parts?.end(tid, keep = true)
            events.onEnd(failed("storage")) // or it would stay on the screen for good
            throw e
        } finally {
            running.remove(tid, ticket)
        }
        events.onEnd(result)
        close(
            when {
                result.state == NearbyState.DONE -> NearbyReply.done(offer.files.size)
                result.state == NearbyState.PAUSED -> if (result.reason == BY_ME) NearbyReply.error("paused") else null
                result.reason.isEmpty() || result.reason == "connection" -> null // closing says it all
                accepted -> NearbyReply.error(result.reason)
                else -> NearbyReply.refuse(result.reason)
            }
        )
        return result
    }

    /** The connection of a transfer with a `tid` ended: is it over, or paused? As settle() in tr_nearby_receive_files.c. */
    private fun settle(tid: String, result: NearbyResult): NearbyResult {
        val by = parts!!.by(tid)
        val cut = result.reason == "connection" || result.reason == "size" && !tooMuch || result.state == NearbyState.CANCELLED
        val keep = result.state != NearbyState.DONE && cut && by != BY_GONE
        parts.end(tid, keep || result.state == NearbyState.DONE) // what is complete is remembered: our last word may get lost
        return if (keep) NearbyResult(NearbyState.PAUSED, by) else result
    }

    /** More bytes came than were announced. */
    private var tooMuch = false

    /** A device says that it is no longer paired with this one. */
    private fun unpaired(pairing: NearbyPairer, closed: String?, left: Boolean) {
        val was = pairing.unpaired(link.peerId, left)
        close(if (!was && closed != null) NearbyReply.refuse(closed) else NearbyReply.done(0))
    }

    /** Somebody asks who this is. Nothing is shown to the user, and nothing counts against them. */
    private fun answerHello(text: String, closed: String?) {
        val hello = try {
            NearbyHello.parse(text)
        } catch (_: NearbyException) {
            null
        }
        val left = helloEnd - clock()
        if (left <= 0) return
        val refusal = closed ?: if (hello == null) "invalid" else null
        val answer = refusal?.let { NearbyReply.refuse(it).encode() } ?: NearbyHello(
            nearbyName(name()), "phone", user = pairing?.user().orEmpty(),
            ips = if (hello != null && hello.port != 0) answerIps() else emptyList(),
            peers = if (hello != null && hello.port != 0) answerPeers(link.peerId) else emptyList()
        ).encode(answer = true)
        if (hello != null && refusal == null && (hello.port != 0 || hello.ips.isNotEmpty() || hello.peers.isNotEmpty())) {
            events.onHello(link.peerId, hello)
        }
        close(answer, minOf(left, LINGER_MS))
    }

    private fun close(last: NearbyReply?) = close(last?.encode(), LINGER_MS)

    private fun close(last: String?, lingerMs: Long) {
        link.allow(lingerMs + 1_000)
        try {
            if (last != null) writeFrame(link.output, last)
        } catch (_: Exception) {
            // The sender is gone.
        }
        link.finish(lingerMs)
    }

    private fun spaceProblem(total: Long): String? = try {
        if (store.freeBytes() > total + SPARE_SPACE) null else "space"
    } catch (_: Exception) {
        "storage"
    }

    /** ACTIVE when accepted. The sender must stay silent, so any byte ends the request. */
    private fun waitForAnswer(): NearbyResult {
        link.allow(waits.answer)
        while (true) {
            val heard = try {
                link.listen()
            } catch (_: Exception) {
                -1
            }
            val over = heard != null || ticket.cancelled
            val answer = ticket.take(last = over || link.late)
            if (over) return if (heard != null && heard >= 0) failed("invalid") else cancelled
            when (answer) {
                NearbyTicket.Answer.NONE -> continue
                NearbyTicket.Answer.YES -> return NearbyResult(NearbyState.ACTIVE)
                NearbyTicket.Answer.NO -> return NearbyResult(NearbyState.REFUSED, "declined")
                NearbyTicket.Answer.CLOSED -> return NearbyResult(NearbyState.REFUSED, "timeout")
            }
        }
    }

    /** [tid] empty: nothing is kept of a transfer that is cut. */
    private fun save(files: List<NearbyFile>, tid: String, part: NearbyPart?): NearbyResult {
        val buffer = ByteArray(NEARBY_CHUNK)
        link.allow(waits.idle)
        val from = part?.file ?: 0
        // Without the part, that file comes from its start.
        var open = part?.takeIf { it.location.isNotEmpty() && from < files.size }
            ?.let { runCatching { store.reopen(it.location, it.at, nearbyFileName(files[from].name)) }.getOrNull() }
        val at = if (open != null) part!!.at else 0L
        try {
            writeFrame(link.output, (if (tid.isEmpty()) NearbyReply.accept else NearbyReply.acceptAt(from, at)).encode())
            done = (part?.before ?: 0) + at
            mark = done
            events.onProgress(done)
            for ((index, file) in files.withIndex().drop(from)) {
                val had = if (open != null) at else 0L
                val saver = open ?: storing { store.create(nearbyFileName(file.name)) }
                open = null
                var kept = false
                var told = had
                if (tid.isNotEmpty()) parts!!.at(tid, index, had, saver.location)
                try {
                    var left = file.size - had
                    while (left > 0) {
                        val got = link.input.read(buffer, 0, minOf(left, NEARBY_CHUNK.toLong()).toInt())
                        if (got < 0) throw EOFException()
                        storing { saver.write(buffer, got) }
                        left -= got
                        done += got
                        if (done - mark >= PROGRESS_MIN) {
                            mark = done
                            link.allow(waits.idle)
                        }
                        events.onProgress(done)
                        // For a crash: what is told here is there.
                        if (tid.isNotEmpty() && file.size - left - told >= TELL_BYTES) {
                            told = file.size - left
                            parts!!.at(tid, index, told, saver.location)
                        }
                    }
                    if (index == files.lastIndex) {
                        // More bytes than announced: the sender may only wait for our reply now.
                        link.allow(1_000)
                        if ((link.listen() ?: -1) >= 0) {
                            tooMuch = true
                            return failed("size")
                        }
                    }
                    storing { saver.commit() }
                    kept = true
                    events.onSaved(saver.location)
                    if (tid.isNotEmpty()) parts!!.at(tid, index + 1, 0, "", saver.location)
                } catch (e: Exception) {
                    val problem = (e as? Stopped)?.result?.reason
                    if (tid.isNotEmpty() && (problem == null || problem.isEmpty() || problem == "connection")) {
                        kept = true
                        parts!!.at(tid, index, done - files.take(index).sumOf { it.size }, runCatching { saver.keep() }.getOrDefault(""))
                    }
                    throw e
                } finally {
                    if (!kept) runCatching { saver.discard() }
                }
            }
        } catch (e: Stopped) {
            runCatching { open?.keep() }
            return e.result
        } catch (e: Exception) { // Android's TLS throws more than IOException when its socket closes
            runCatching { open?.keep() }
            if (ticket.cancelled) return cancelled
            val ended = !link.late && (e is EOFException || e.cause is EOFException)
            return failed(if (ended) "size" else "connection")
        }
        return NearbyResult(NearbyState.DONE)
    }

    /** A slow disk is not the sender's fault. */
    private fun <T> storing(block: () -> T): T = try {
        link.pause(block)
    } catch (e: Exception) {
        throw Stopped(failed((e as? NearbyException)?.reason ?: "storage"))
    }
}

/** The last part of [name] without marks that reorder text, never empty, `.` or `..`. */
fun nearbyFileName(name: String): String =
    name.substringAfterLast('/').substringAfterLast('\\')
        .filterNot { it == '\u061C' || it in '\u200E'..'\u200F' || it in '\u202A'..'\u202E' || it in '\u2066'..'\u2069' }
        .trim().let { if (it.isEmpty() || it == "." || it == "..") "file" else it }
