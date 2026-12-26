package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.NearbyWho
import java.security.MessageDigest
import java.util.UUID
import kotlin.concurrent.thread

/**
 * Pairs this device with others of its account, one at a time: A asks, B is asked. Nobody types or confirms anything.
 * Every way out but the last line of each method leaves both devices as they were. The same steps, limits and choices as
 * in tr_nearby_pair.c.
 */
class NearbyPairer(
    private val identity: () -> NearbyIdentity, private val trust: NearbyTrust, private val who: () -> NearbyWho,
    private val name: () -> String, private val connect: (NearbyDevice, NearbyTicket) -> NearbyLink,
    private val clock: () -> Long = ::nearbyClock, private val waits: NearbyWaits = NearbyWaits(),
    /** Wrong passkeys have just paused automatic pairing. */
    private val onPause: () -> Unit = {},
    /** A device took itself off the list. */
    private val onUnpaired: (String) -> Unit = {},
    /** The same, with whether it left of itself (K1). */
    private val onParted: (String, Boolean) -> Unit = { _, _ -> },
    /** Gets every change, in order. Must return at once and not call back. */
    private val onPairing: (NearbyPairing) -> Unit
) {
    private val talk = NearbyPairTalk(waits)

    /** [now] changes only while this pairer is locked. [ticket] carries cancelling. */
    private class Run(var now: NearbyPairing, val ticket: NearbyTicket) {
        /** Our proof left, and the right answer came. */
        var proofSent = false
        var proved = false
    }

    private var current: Run? = null

    /** One for both directions: an attempt of ours counts as well. */
    private val pause = NearbyPause(longest = DAY_MS)
    private val auto = NearbyAuto()

    fun trusts(id: String): Boolean = trust.find(id) != null

    /** Whether [id] may ask anything at all. */
    fun admits(id: String): Boolean = when (who()) {
        NearbyWho.EVERYONE -> true
        NearbyWho.PAIRED -> trusts(id)
        NearbyWho.NOBODY -> false
    }

    /** The username of this device; empty without an account. */
    fun user(): String = trust.user.value.orEmpty()

    /** Our username, but another passkey. */
    fun mismatched(id: String): Boolean = auto.mismatched(id)

    /** A device says that it is no longer paired. True when it was. */
    fun unpaired(id: String, left: Boolean = false): Boolean = trust.remove(id).also {
        if (!it) return@also
        onUnpaired(id)
        onParted(id, left)
    }

    /**
     * Replaces the account, or removes it with null, and ends every pairing. False when that cannot be saved. May close a
     * socket: not on the main thread.
     */
    internal fun setAccount(account: NearbyAccount?): Boolean {
        if (!trust.setAccount(account)) return false
        cancel { true }
        auto.forget()
        pause.forget()
        return true
    }

    /**
     * Asks the next of [devices] that has our username and is not paired, if one is due. True while one is left to ask:
     * then call again in [NEARBY_AUTO_CHECK_MS].
     */
    fun autoStep(devices: List<NearbyDevice>): Boolean {
        val own = trust.account()?.user ?: return false
        val id = try {
            identity().id
        } catch (_: NearbyException) {
            return false
        }
        val mine = devices.filter {
            trust.find(it.id) == null && !trust.full(it.id) && !trust.removed(it.id) && nearbySameUser(it.user, own)
        }
        val now = clock()
        val free = synchronized(this) { current == null } && !pause.paused(now)
        val (next, left) = auto.look(mine.map { it.id }, id, now, free)
        if (next != null && start(mine.first { it.id == next }) != null) auto.result(next, "busy", false, clock())
        return left
    }

    /* ---- the pairing that runs ---- */

    private fun open(peerId: String, name: String, type: String, user: String, incoming: Boolean, ticket: NearbyTicket): Run {
        val known = trust.find(peerId) // keeps its name when it pairs again
        val pairing = NearbyPairing(
            UUID.randomUUID().toString(), peerId, known?.name ?: name.ifEmpty { "Lightsout" }, type, incoming,
            NearbyPairState.CONNECTING, user = user.ifEmpty { known?.user.orEmpty() }
        )
        return Run(pairing, ticket)
    }

    /**
     * May a request from [peerId] run? When both owners ask each other at once, the device with the smaller id stays
     * the one that asks, so the other gives up its own request.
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
        run.now = run.now.copy(id = old?.now?.id ?: run.now.id, incoming = old == null, state = NearbyPairState.CONFIRMED)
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

    /** Ends the pairing that runs, if it [matches]. The other device is told. May close a socket: not on the main thread. */
    fun cancel(matches: (NearbyPairing) -> Boolean) {
        synchronized(this) { current?.takeIf { matches(it.now) } }?.ticket?.cancel()
    }

    /** After the owner changed who may reach this device: ends a pairing of another device that it does not allow. */
    fun cancelUnwelcome() = cancel { it.incoming && !admits(it.peerId) }

    /* ---- both sides ---- */

    /** The last step. [verifier] is that of the account, which the other device proved to know, or we to it. */
    private fun store(run: Run, verifier: NearbyVerifier) {
        val peerId = run.now.peerId
        val before = trust.find(peerId)
        val device = run.now.let { NearbyPaired(it.peerId, it.name, it.type, System.currentTimeMillis() / 1000, it.user) }
        // When our side asked for this device, hiding from others does not concern it.
        when (trust.admit(device, verifier) { !run.now.incoming || admits(peerId) }) {
            NearbyAdmission.ADMITTED -> Unit
            NearbyAdmission.NOT_WELCOME -> throw Ended("hidden", true)
            NearbyAdmission.OTHER_PASSKEY -> throw Ended("passkey", true)
            NearbyAdmission.NOT_STORED -> throw Ended("storage", true)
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
        val run = open(link.peerId, ask?.name.orEmpty(), ask?.device ?: "desktop", ask?.user.orEmpty(), true, ticket)
        conclude(run, { link }) {
            if (refusal != null) throw Ended(refusal, true)
            if (ask == null) throw Ended("invalid", true)
            val publicA = ask.a ?: throw Ended("hidden", true) // the methods of 1.9
            if (trust.full(link.peerId)) throw Ended("storage", true)
            if (!hasRoom(link.peerId)) throw Ended("busy", true)
            byAccount(run, link, visit, publicA, ask.user)
        }
    }

    /** With the secret of the account. [claimed] is what the asker calls itself. */
    private fun byAccount(run: Run, link: NearbyLink, visit: NearbyGuard.Visit, publicA: ByteArray, claimed: String) {
        val account = trust.account() ?: throw Ended("nopasskey", true)
        val sameUser = nearbySameUser(claimed, account.user)
        // Proving the secret proves the username.
        if (!sameUser) synchronized(this) { run.now = run.now.copy(user = account.user) }
        if (trust.removed(link.peerId)) throw Ended("hidden", true)
        if (!NearbySrp.validPublic(publicA)) throw Ended("invalid", true)
        if (!pause.begin(clock())) throw Ended("limit", true)
        var proof: ByteArray? = null
        var wrong = false
        var reason = ""
        try {
            val verifier = account.verifier
            val side = link.pause { NearbySrp(verifier) }
            talk.say(link, run.ticket, NearbyStep(NearbyStep.Kind.CHALLENGE, salt = verifier.salt, b = side.public).encode())
            val theirs = talk.hear(link, run.ticket, NearbyStep.Kind.PROOF).hash
            proof = link.pause { side.check(link.peerId, identity().id, publicA, theirs) }
            val right = proof
            if (right == null) {
                wrong = true
                throw Ended("passkey", true)
            }
            takePlace(run)
            store(run, verifier)
            // Paired from here on: should this get lost, the other device simply asks again.
            runCatching { talk.say(link, run.ticket, NearbyStep(NearbyStep.Kind.PAIRED, right).encode()) }
        } catch (e: Ended) {
            reason = e.reason
            throw e
        } finally {
            val paused = pause.end(proof == null, clock())
            if (proof == null) visit.strike(clock())
            // Only a wrong proof says that its passkey is another one.
            if (sameUser && if (proof != null) reason.isEmpty() else wrong) auto.result(link.peerId, reason, true, clock())
            if (paused) onPause()
        }
    }

    /* ---- the asking side ---- */

    /** Pairs with [device] of the same account. Returns at once: what is wrong when it cannot start. */
    fun start(device: NearbyDevice): String? {
        val account = trust.account() ?: return "Set a username and passkey first."
        if (trust.full(device.id)) return "Remove a paired device first."
        val user = if (nearbySameUser(device.user, account.user)) device.user else account.user
        val type = if (device.type == "phone") "phone" else "desktop"
        val run = open(device.id, device.name, type, user, false, NearbyTicket())
        synchronized(this) {
            if (current != null) return "Another pairing is running. Try again when it ends."
            if (!pause.begin(clock())) return NEARBY_PAUSE_TEXT
            current = run
        }
        show(run, NearbyPairState.CONNECTING)
        thread(name = "nearby-pair", isDaemon = true) { ask(run, device, account) }
        return null
    }

    /** [start] for a device that the owner removed or whose pairing is gone. */
    fun pairAgain(device: NearbyDevice): String? =
        if (trust.allow(device.id)) start(device) else "The change could not be saved."

    private fun ask(run: Run, device: NearbyDevice, account: NearbyAccount) {
        var link: NearbyLink? = null
        var reason = ""
        var paused = false
        fun attempt() {
            val own = try {
                identity().id
            } catch (_: NearbyException) {
                throw Ended("storage", false) // "identity" would blame the other device
            }
            val open = try {
                connect(device, run.ticket)
            } catch (e: NearbyException) {
                throw Ended(if (run.ticket.cancelled) "cancelled" else e.reason, false)
            }
            link = open
            run.ticket.connected()
            askByAccount(run, open, own, account)
        }
        conclude(run, { link }) {
            try {
                attempt()
            } catch (e: Ended) {
                val end = if (e.reason == "busy" && theirsTakesOver(run)) Ended("cancelled", false) else e
                reason = end.reason
                throw end
            } finally {
                // Counted before the end is shown, so that nothing asks the same device again at once.
                paused = pause.end(run.proofSent && !run.proved, clock())
                auto.result(device.id, reason, run.proofSent, clock())
            }
        }
        if (paused) onPause()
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

    private fun askByAccount(run: Run, link: NearbyLink, own: String, account: NearbyAccount) {
        val side = link.pause { NearbySrp() }
        val ask = NearbyPairAsk(nearbyName(name()), "phone", side.public, account.user)
        val challenge = askFirst(run, link, ask, NearbyStep.Kind.CHALLENGE)
        val proofs = link.pause { side.prove(own, link.peerId, account.secret, challenge.salt, challenge.b) }
            ?: throw Ended("invalid", true)
        run.proofSent = true // it counts even when the write fails half-way
        talk.say(link, run.ticket, NearbyStep(NearbyStep.Kind.PROOF, proofs.m1).encode())
        val answer = talk.hear(link, run.ticket, NearbyStep.Kind.PAIRED).hash
        // Without the right answer, that device does not know the passkey itself.
        if (!MessageDigest.isEqual(answer, proofs.m2)) throw Ended("passkey", false)
        run.proved = true
        store(run, account.verifier)
    }

    private companion object {
        const val LINGER_MS = 2_000L
    }
}
