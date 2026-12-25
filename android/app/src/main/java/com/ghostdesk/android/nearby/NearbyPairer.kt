package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.NearbyWho
import java.io.SequenceInputStream
import java.security.MessageDigest
import java.util.UUID
import kotlin.concurrent.thread

/**
 * Pairs this device with others, one at a time: A asks, B is asked. Every way out but the last line of each method
 * leaves both devices as they were. The same steps, limits and choices as in tr_nearby_pair.c.
 */
class NearbyPairer(
    private val identity: () -> NearbyIdentity, private val trust: NearbyTrust, private val who: () -> NearbyWho,
    private val name: () -> String, private val connect: (NearbyDevice, NearbyTicket) -> NearbyLink,
    private val clock: () -> Long = ::nearbyClock, private val waits: NearbyWaits = NearbyWaits(),
    /** Wrong passkeys have just paused pairing by passkey. */
    private val onPause: () -> Unit = {},
    /** Gets every change, in order. Must return at once and not call back. */
    private val onPairing: (NearbyPairing) -> Unit
) {
    private val talk = NearbyPairTalk(waits)

    /** [now] changes only while this pairer is locked. [ticket] carries the owner's answer and cancelling. */
    private class Run(var now: NearbyPairing, val ticket: NearbyTicket)

    private var current: Run? = null
    private val passkeyPause = NearbyPause(longest = DAY_MS)
    private val numberPause = NearbyPause()

    fun trusts(id: String): Boolean = trust.find(id) != null

    /** Whether [id] may ask anything at all. */
    fun admits(id: String): Boolean = when (who()) {
        NearbyWho.EVERYONE -> true
        NearbyWho.PAIRED -> trusts(id)
        NearbyWho.NOBODY -> false
    }

    /* ---- the pairing that runs ---- */

    private fun open(peerId: String, name: String, type: String, incoming: Boolean, ticket: NearbyTicket): Run {
        val shown = trust.find(peerId)?.name ?: name.ifEmpty { "GhostDesk" } // keeps its name when it pairs again
        return Run(NearbyPairing(UUID.randomUUID().toString(), peerId, shown, type, incoming, NearbyPairState.CONNECTING), ticket)
    }

    /**
     * May a request from [peerId] run? When both owners ask each other at once, the device with the smaller id stays
     * the one that asks, so the other gives up its own request: but never once a number is shown, which its owner may
     * be about to confirm.
     */
    @Synchronized
    private fun hasRoom(peerId: String): Boolean {
        val now = current?.now ?: return true
        return !now.incoming && now.state == NearbyPairState.CONNECTING && now.peerId == peerId && identity().id > peerId
    }

    /**
     * From here on an incoming request is the pairing that runs. It takes over the id of our own request when it
     * replaces that, as its owner waits for exactly this.
     */
    @Synchronized
    private fun takePlace(run: Run) {
        if (!admits(run.now.peerId)) throw Ended("hidden", true) // since it connected
        if (!hasRoom(run.now.peerId)) throw Ended("busy", true)
        val old = current
        // No longer connecting: it cannot be replaced itself.
        run.now = run.now.copy(id = old?.now?.id ?: run.now.id, incoming = old == null, state = NearbyPairState.COMPARE)
        current = run
        old?.ticket?.cancel()
    }

    /** Changes the state and reports it, unless [run] was never shown or has been replaced. */
    @Synchronized
    private fun show(run: Run, state: NearbyPairState, reason: String = "") {
        run.now = run.now.copy(state = state, reason = reason)
        if (current !== run) return
        if (run.now.finished) current = null
        onPairing(run.now)
    }

    /** False when that pairing shows no number, has ended, or was answered before. */
    @Synchronized
    fun answer(id: String, match: Boolean): Boolean {
        val run = current?.takeIf { it.now.id == id && it.now.state == NearbyPairState.COMPARE && it.now.number.isNotEmpty() }
        return run?.ticket?.answer(match) == true
    }

    /** Ends the pairing that runs, if it [matches]. The other device is told. May close a socket: not on the main thread. */
    fun cancel(matches: (NearbyPairing) -> Boolean) {
        synchronized(this) { current?.takeIf { matches(it.now) } }?.ticket?.cancel()
    }

    /** After the owner changed who may reach this device: ends a pairing of another device that it does not allow. */
    fun cancelUnwelcome() = cancel { it.incoming && !admits(it.peerId) }

    /* ---- both sides ---- */

    /** The number is known: shows it and waits until both owners confirmed, in any order. */
    private fun compare(run: Run, link: NearbyLink, number: String) {
        synchronized(this) { run.now = run.now.copy(number = number) }
        show(run, NearbyPairState.COMPARE)
        val end = clock() + waits.answer
        var here = false
        var there = false
        while (!here || !there) {
            // Whoever has confirmed waits longer than the other owner may take: giving up first could leave only the
            // other device paired.
            val late = clock() >= if (here) end + waits.step else end
            link.allow(2 * waits.step) // this loop keeps the time itself
            val byte = try {
                link.listen()
            } catch (_: Exception) {
                throw talk.brokenOff(link, run.ticket)
            }
            if (byte != null) {
                if (byte < 0) throw if (run.ticket.cancelled) Ended("cancelled", false) else Ended("connection", false)
                talk.hear(link, run.ticket, NearbyStep.Kind.CONFIRM, SequenceInputStream(byteArrayOf(byte.toByte()).inputStream(), link.input))
                if (there) throw Ended("invalid", true)
                there = true
                continue
            }
            if (run.ticket.cancelled) throw Ended("cancelled", true)
            if (here) {
                if (late) throw Ended("timeout", true)
                continue
            }
            when (run.ticket.take(last = late)) {
                NearbyTicket.Answer.NONE -> continue
                NearbyTicket.Answer.NO -> throw Ended("declined", true)
                NearbyTicket.Answer.CLOSED -> throw Ended("timeout", true)
                NearbyTicket.Answer.YES -> talk.say(link, run.ticket, NearbyStep(NearbyStep.Kind.CONFIRM).encode())
            }
            here = true
            show(run, NearbyPairState.CONFIRMED)
        }
        store(run)
    }

    /** The last step. [verifier] is what the other device proved to know, if it asked by passkey. */
    private fun store(run: Run, verifier: NearbyVerifier? = null) {
        // The owner may have changed their mind until this moment, except about a device that they asked for.
        val peerId = run.now.peerId
        if (run.now.incoming && !admits(peerId)) throw Ended("hidden", true)
        val before = trust.find(peerId)
        val device = run.now.let { NearbyPaired(it.peerId, it.name, it.type, System.currentTimeMillis() / 1000) }
        if (!(if (verifier == null) trust.add(device) else trust.addByPasskey(device, verifier))) {
            throw Ended(if (verifier == null || trust.verifier() === verifier) "storage" else "passkey", true)
        }
        // The choice may have changed while it was stored: then it is undone, as if the check above had seen it.
        if (!run.now.incoming) return
        val now = who()
        if (now == NearbyWho.EVERYONE || now == NearbyWho.PAIRED && before != null) return
        if (before == null) trust.remove(peerId) else trust.add(before)
        throw Ended("hidden", true)
    }

    /** Runs [steps] and then reports how it went, tells the other device, and closes. Nothing it causes may end the app. */
    private fun conclude(run: Run, link: () -> NearbyLink?, steps: () -> Unit) {
        val end = try {
            steps()
            null
        } catch (e: Ended) {
            e
        } catch (e: Throwable) { // errors too, such as no memory
            AppLog.e("Nearby", "Pairing failed: $e")
            Ended("storage", true)
        }
        val replaced = synchronized(this) { !run.now.incoming && current !== run }
        show(run, if (end == null) NearbyPairState.PAIRED else NearbyPairState.FAILED, end?.reason.orEmpty())
        val open = link() ?: return
        open.allow(LINGER_MS + 1_000)
        if (end != null && end.tell && !replaced) {
            val reason = if (end.reason == "cancelled") "declined" else end.reason
            runCatching { writeFrame(open.output, NearbyReply.refuse(reason).encode()) }
        }
        open.finish(LINGER_MS)
    }

    /* ---- the asked side ---- */

    /** Serves a request to pair, [text], to the end. [refusal] is why this device takes none, if so. */
    fun asked(link: NearbyLink, visit: NearbyGuard.Visit, ticket: NearbyTicket, text: String, refusal: String?) {
        val ask = runCatching { NearbyPairAsk.parse(text) }.getOrNull()
        val run = open(link.peerId, ask?.name.orEmpty(), ask?.device ?: "desktop", true, ticket)
        conclude(run, { link }) {
            if (refusal != null) throw Ended(refusal, true)
            if (ask == null) throw Ended("invalid", true)
            if (trust.full(link.peerId)) throw Ended("storage", true)
            if (!hasRoom(link.peerId)) throw Ended("busy", true)
            if (ask.a != null) byPasskey(run, link, visit, ask.a) else byNumber(run, link, visit, requireNotNull(ask.commit))
        }
    }

    /**
     * Attempts are counted before they show anything: somebody who relays another pairing to its owner could otherwise
     * try numbers in secret until one happens to match.
     */
    private fun byNumber(run: Run, link: NearbyLink, visit: NearbyGuard.Visit, commit: ByteArray) {
        if (!numberPause.begin(clock())) throw Ended("limit", true)
        var decided = false
        try {
            val own = identity().id
            val nonce = nearbyRandom(NEARBY_HASH_LEN)
            talk.say(link, run.ticket, NearbyStep(NearbyStep.Kind.NONCE, nonce).encode())
            val theirs = talk.hear(link, run.ticket, NearbyStep.Kind.REVEAL).hash
            if (!MessageDigest.isEqual(nearbyCommit(link.peerId, own, theirs), commit)) throw Ended("invalid", true)
            takePlace(run)
            compare(run, link, nearbyNumber(link.peerId, own, theirs, nonce))
            decided = true
        } catch (e: Ended) {
            decided = e.reason == "cancelled"
            throw e
        } finally {
            val answer = run.ticket.take(last = true)
            numberPause.end(!decided && answer != NearbyTicket.Answer.NO, clock())
            if (answer != NearbyTicket.Answer.YES) visit.strike(clock())
        }
    }

    private fun byPasskey(run: Run, link: NearbyLink, visit: NearbyGuard.Visit, publicA: ByteArray) {
        val verifier = trust.verifier() ?: throw Ended("nopasskey", true)
        if (!NearbySrp.validPublic(publicA)) throw Ended("invalid", true)
        if (!passkeyPause.begin(clock(), verifier)) throw Ended("limit", true)
        var proof: ByteArray? = null
        try {
            val side = link.pause { NearbySrp(verifier) }
            talk.say(link, run.ticket, NearbyStep(NearbyStep.Kind.CHALLENGE, salt = verifier.salt, b = side.public).encode())
            val theirs = talk.hear(link, run.ticket, NearbyStep.Kind.PROOF).hash
            proof = link.pause { side.check(link.peerId, identity().id, publicA, theirs) }
        } finally {
            if (passkeyPause.end(proof == null, clock())) onPause()
            if (proof == null) visit.strike(clock())
        }
        if (proof == null) throw Ended("passkey", true)
        takePlace(run)
        store(run, verifier)
        // Paired from here on: should this get lost, the other device simply asks again.
        runCatching { talk.say(link, run.ticket, NearbyStep(NearbyStep.Kind.PAIRED, proof).encode()) }
    }

    /* ---- the asking side ---- */

    /** Pairs with [device], by [passkey] or by comparing a number. Returns at once: what is wrong when it cannot start. */
    fun start(device: NearbyDevice, passkey: String?): String? {
        passkey?.let(::nearbyPasskeyProblem)?.let { return it }
        if (trust.full(device.id)) return "Remove a paired device first."
        val run = open(device.id, device.name, if (device.type == "phone") "phone" else "desktop", false, NearbyTicket())
        synchronized(this) {
            if (current != null) return "Another pairing is running. Try again when it ends."
            current = run
        }
        show(run, NearbyPairState.CONNECTING)
        thread(name = "nearby-pair", isDaemon = true) { ask(run, device, passkey) }
        return null
    }

    private fun ask(run: Run, device: NearbyDevice, passkey: String?) {
        var link: NearbyLink? = null
        conclude(run, { link }) {
            val own = try {
                identity().id
            } catch (_: NearbyException) {
                throw Ended("storage", false) // "identity" would blame the other device
            }
            try {
                val open = try {
                    connect(device, run.ticket)
                } catch (e: NearbyException) {
                    throw Ended(if (run.ticket.cancelled) "cancelled" else e.reason, false)
                }
                link = open
                run.ticket.connected()
                if (passkey != null) askByPasskey(run, open, own, passkey) else askByNumber(run, open, own)
            } catch (e: Ended) {
                throw if (e.reason == "busy" && theirsTakesOver(run)) Ended("cancelled", false) else e
            }
        }
    }

    /**
     * The device with the smaller id turned our request away, perhaps while its own is on the way here: that one takes
     * our place when it arrives. False when it does not come.
     */
    private fun theirsTakesOver(run: Run): Boolean {
        if (!hasRoom(run.now.peerId)) return synchronized(this) { current !== run }
        val end = clock() + waits.crossing
        while (clock() < end && !run.ticket.cancelled) Thread.sleep(50)
        return run.ticket.cancelled
    }

    private fun askFirst(run: Run, link: NearbyLink, ask: NearbyPairAsk, kind: NearbyStep.Kind): NearbyStep {
        talk.say(link, run.ticket, ask.encode())
        try {
            return talk.hear(link, run.ticket, kind)
        } catch (e: Ended) {
            // What a version without pairing says to a message that it does not know.
            throw if (!e.tell && e.reason == "invalid") Ended("version", false) else e
        }
    }

    private fun askByNumber(run: Run, link: NearbyLink, own: String) {
        val nonce = nearbyRandom(NEARBY_HASH_LEN)
        val ask = NearbyPairAsk(nearbyName(name()), "phone", commit = nearbyCommit(own, link.peerId, nonce))
        val theirs = askFirst(run, link, ask, NearbyStep.Kind.NONCE).hash
        talk.say(link, run.ticket, NearbyStep(NearbyStep.Kind.REVEAL, nonce).encode())
        compare(run, link, nearbyNumber(own, link.peerId, nonce, theirs))
    }

    private fun askByPasskey(run: Run, link: NearbyLink, own: String, passkey: String) {
        val side = link.pause { NearbySrp() }
        val ask = NearbyPairAsk(nearbyName(name()), "phone", a = side.public)
        val challenge = askFirst(run, link, ask, NearbyStep.Kind.CHALLENGE)
        val proofs = link.pause { side.prove(own, link.peerId, passkey, challenge.salt, challenge.b) } ?: throw Ended("invalid", true)
        talk.say(link, run.ticket, NearbyStep(NearbyStep.Kind.PROOF, proofs.m1).encode())
        val answer = talk.hear(link, run.ticket, NearbyStep.Kind.PAIRED).hash
        // Without the right answer, that device does not know the passkey itself.
        if (!MessageDigest.isEqual(answer, proofs.m2)) throw Ended("passkey", false)
        store(run)
    }

    private companion object {
        const val LINGER_MS = 2_000L
    }
}
