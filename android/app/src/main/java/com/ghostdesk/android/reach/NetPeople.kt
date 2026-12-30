package com.ghostdesk.android.reach

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.InviteEp
import com.ghostdesk.android.nearby.nearbyName
import com.ghostdesk.android.nearby.nearbyUser
import java.nio.ByteBuffer
import java.security.SecureRandom
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlin.random.Random

/* Whom to look for over the Internet (friends, own devices, a search by hand), the DHT lookups, and knocks and
 * their answers, as linux/src/net/gd_net_people.c. Only on the net thread. */

internal const val NET_FIND_MS = 18_000L
private const val NOBODY_FOUND = "Nobody was found under this name and code. They must have \"Reach me over the internet\" on."
private const val SOURCES_MS = 2_000L
private const val TICK_MS = 500L
private const val LOOKUP_MS = 15 * 60_000L
private const val LOOKUP_SPREAD_MS = 4 * 60_000L
private const val LOOKUP_AGAIN_MS = 60_000L
private const val LOOKUPS_MAX = 6
private const val TARGETS_MAX = 96
private const val WANTED_MS = 60_000L
private const val SEARCH_MS = 120_000L
private const val KNOCK_FIRST_MS = 30_000L
private const val KNOCK_LONGEST_MS = 5 * 60_000L
private const val RESEND_MS = 4_000L
private const val MEETING_MS = 13_000L
private const val HERE_WAIT_MS = 5_000L
private const val STUN_WAIT_MS = 1_500L
private const val RELAY_WAIT_MS = 1_000L
private const val PACK = 451

/** An endpoint record (t empty), a knock, a here or a ways, laid out as lo_jni_wire.c reads it. */
internal class NetRecord(
    val t: String, val nonce: ByteArray, val id: String, val key: ByteArray, val at: Long,
    val endpoints: List<ByteArray>, val nodes: List<String>, val name: String, val user: String,
    val w: Int = 0, val l: ByteArray = ByteArray(8)
) {
    fun pack(): ByteArray {
        val out = ByteBuffer.allocate(PACK)
        fun text(value: String, size: Int) {
            val at = out.position()
            val bytes = value.toByteArray()
            out.put(bytes, 0, minOf(bytes.size, size - 1))
            out.position(at + size)
        }
        fun addresses(list: List<ByteArray>, slots: Int) {
            for (i in 0 until slots) out.put(list.getOrNull(i) ?: ByteArray(6))
        }
        text(t, 6)
        out.put(nonce.copyOf(8))
        text(id, 33)
        out.put(key.copyOf(65))
        out.putLong(at)
        out.put(minOf(endpoints.size, 6).toByte())
        addresses(endpoints, 6)
        out.put(minOf(nodes.size, 2).toByte())
        for (i in 0 until 2) {
            text(nodes.getOrNull(i).orEmpty(), 33)
            out.put(0) // a node's own addresses are not named
            addresses(emptyList(), 2)
        }
        text(name, 64)
        text(user, 128)
        out.put(if (w != 0) 1.toByte() else 0.toByte())
        out.put(l.copyOf(8))
        return out.array()
    }

    companion object {
        fun unpack(packed: ByteArray): NetRecord? {
            if (packed.size != PACK) return null
            val buffer = ByteBuffer.wrap(packed)
            fun bytes(size: Int) = ByteArray(size).also(buffer::get)
            fun text(size: Int) = bytes(size).let { all -> String(all, 0, all.indexOf(0).let { if (it < 0) size else it }) }
            val t = text(6)
            val nonce = bytes(8)
            val id = text(33)
            val key = bytes(65)
            val at = buffer.long
            val count = buffer.get().toInt()
            val endpoints = List(6) { bytes(6) }.take(count.coerceIn(0, 6))
            val nodeCount = buffer.get().toInt()
            val nodes = List(2) { text(33).also { bytes(13) } }.take(nodeCount.coerceIn(0, 2))
            val name = text(64)
            val user = text(128)
            val w = buffer.get().toInt() and 0xFF
            val l = bytes(8)
            return NetRecord(t, nonce, id, key, at, endpoints, nodes, name, user, w, l)
        }
    }
}

/** A username folded as for the account secret. */
internal fun netFold(user: String): String = buildString { user.forEach { append(if (it in 'A'..'Z') it + 32 else it) } }

internal fun netKeys(user: String, code: String): ReachNative.FindKeys? = ReachNative.findKeys(netFold(user), code.take(16))

/** 16 hex digits, with or without dashes. */
internal fun netCode(text: String): String? = text.filterNot { it == '-' || it == ' ' }.lowercase()
    .takeIf { it.length == 16 && it.all { c -> c in '0'..'9' || c in 'a'..'f' } }

/** A search by hand, on a thread of its own. */
internal fun netFind(
    hub: NetHub, host: NetHost, people: NetPeople, user: String, code: String,
    /** What a code of R13 says of the device: taken until a lookup brings its own record; it proves nothing. */
    first: NetRecord?, ms: Long, done: (NetFound?, String) -> Unit
) {
    val name = nearbyUser(user)
    val digits = netCode(code)
    if (name.isNullOrEmpty() || digits == null) return done(null, "Enter a username and a device code.")
    if (host.user().isEmpty()) return done(null, "Set a username and passkey first.")
    if (!host.enabled()) return done(null, "Turn on \"Reach me over the internet\" first.")
    thread(name = "net-find", isDaemon = true) {
        val result = CompletableFuture<NetFound?>()
        hub.post { if (hub.active) people.search(name, digits, hub.clock(), first) { result.complete(it) } else result.complete(null) }
        val found = runCatching { result.get(ms, TimeUnit.MILLISECONDS) }.getOrElse {
            hub.post { people.searchEnded(name, digits) }
            runCatching { result.get(2, TimeUnit.SECONDS) }.getOrNull()
        }
        done(found, if (found == null) NOBODY_FOUND else "")
    }
}

internal class NetPeople(private val hub: NetHub, private val host: NetHost) {
    private class Target(val kind: NetKind, var id: String, val user: String, val code: String, val keys: ReachNative.FindKeys) {
        var person = ""
        var name = ""
        var present = true
        var looking = 0L
        var node = false
        var record: NetRecord? = null
        var lookupMs = 0L
        var wantedMs = 0L
        var knockMs = 0L
        var knockWaitMs = 0L
        var knockWaiting = false
        var delayMs = 0L
        var answeredMs = 0L
        /** A search by hand waits for this. */
        var found: ((NetFound?) -> Unit)? = null
        var missing = false
        /** [record] is what a pasted code says, not yet what the device itself does. */
        var given = false
    }

    private val targets = ArrayList<Target>()
    private val random = SecureRandom()
    private var sourcesMs = 0L
    private var lookMs = 0L
    private var token = 0L

    private fun byId(id: String) = targets.find { it.kind != NetKind.FIND && it.id == id }

    fun clear() {
        targets.forEach { it.found?.invoke(null) }
        targets.clear()
        sourcesMs = 0
        lookMs = 0
    }

    /** Another network: everybody is looked for again. */
    fun networkChanged() = targets.forEach {
        it.lookupMs = 0
        it.knockMs = 0
        it.delayMs = 0
    }

    private fun sources(now: Long) {
        targets.forEach { it.present = false }
        for (known in host.known()) {
            if (known.user.isEmpty() || known.id.length != 32 || known.id == host.id()) continue
            var target = byId(known.id)
            if (target?.present == true) continue // the first source counts: own, then friend, then asked
            if (target == null || target.kind != known.kind || target.user != known.user) {
                if (target == null && targets.size >= TARGETS_MAX) continue
                val keys = netKeys(known.user, known.id) ?: continue
                target?.let(targets::remove)
                target = Target(known.kind, known.id, known.user, known.id.take(16), keys).also(targets::add)
            }
            target.present = true
            target.person = known.person
            if (target.name.isEmpty()) target.name = known.name
            if (known.kind == NetKind.ASKS) target.wantedMs = now + WANTED_MS
        }
        targets.removeAll { if (it.kind == NetKind.FIND) now >= it.wantedMs else !it.present }
    }

    fun relayReady() { lookMs = 0 }

    /** Something waits for this device or person. False when it cannot be looked for. */
    fun want(id: String, now: Long): Boolean {
        sources(now)
        val found = targets.filter { it.kind != NetKind.FIND && (it.id == id || it.person == id) }
        found.forEach { it.wantedMs = now + WANTED_MS }
        if (found.isNotEmpty()) hub.relayNeed()
        lookMs = 0
        return found.isNotEmpty()
    }

    /** The first public address in the record of this device. */
    fun publicAddress(id: String): ByteArray? = byId(id)?.record?.endpoints?.firstOrNull { !InviteEp.of(it).near }

    fun search(user: String, code: String, now: Long, first: NetRecord? = null, found: (NetFound?) -> Unit) {
        targets.removeAll { it.kind == NetKind.FIND && it.code == code && it.user.equals(user, ignoreCase = true) }
        val keys = netKeys(user, code) ?: return found(null)
        targets.add(Target(NetKind.FIND, "", user, code, keys).also {
            it.wantedMs = now + SEARCH_MS
            it.found = found
            if (first != null) {
                it.id = first.id
                it.record = first
                it.given = true
                for (node in first.nodes) byId(node)?.let { known ->
                    known.node = true
                    known.wantedMs = it.wantedMs
                }
            }
        })
        lookMs = 0
    }

    /** The search by hand is over, without the listing: found by its record, or not at all. */
    fun searchEnded(user: String, code: String) {
        val t = targets.find { it.kind == NetKind.FIND && it.code == code && it.user == user } ?: return
        t.found?.invoke(t.record?.takeUnless { t.given }?.let { NetFound(t.id, t.name.ifEmpty { t.user }, t.user) })
        t.found = null
    }

    fun lookedUp(of: Long, value: ByteArray?, now: Long) {
        val t = targets.find { it.looking == of } ?: return
        t.looking = 0
        val record = value?.let { hub.open(it, t.keys.seal, null, false) }
            ?.takeIf { if (t.id.isNotEmpty()) it.id == t.id else it.id.startsWith(t.code) }
        if (record == null) {
            if (t.given) return // the search goes on with what the code says
            if (t.kind == NetKind.FIND) {
                t.missing = true
                t.found?.invoke(null)
                t.found = null
            } else if (t.wantedMs > now) t.lookupMs = now + LOOKUP_AGAIN_MS
            return
        }
        t.record = record
        t.given = false
        t.id = record.id
        for (node in record.nodes) {
            if (node == record.id) t.node = true else byId(node)?.node = true
        }
        lookMs = 0
    }

    private fun send(
        what: String, keys: ReachNative.FindKeys, id: String, nonce: ByteArray, item: Boolean,
        linkNonce: ByteArray = ByteArray(8)
    ) {
        val w = if (what == "knock" || what == "here") 1 else 0
        val record = NetRecord(
            what, nonce, host.id(), host.publicKey().takeLast(65).toByteArray(), hub.unixTime(), hub.endpoints(),
            emptyList(), host.name(), host.user(), w, if (what == "ways") linkNonce else ByteArray(8)
        )
        val sealed = hub.seal(record, id, keys.seal) ?: return
        hub.post(NET_KNOCK, keys.nostrPublic, sealed)
        if (item) hub.put(keys.signSeed, "knock", sealed, record.at)
    }

    fun sendWays(link: NetLink) {
        val keys = netKeys(link.user, link.id) ?: return
        send("ways", keys, link.id, ByteArray(8).also(random::nextBytes), false, link.nonce)
    }

    private fun knock(t: Target, now: Long) {
        hub.relayNeed()
        if (!hub.relayReady() && hub.relayWaiting()) {
            if (!t.knockWaiting) {
                t.knockWaiting = true
                t.knockWaitMs = now + RELAY_WAIT_MS
                return
            }
            if (now < t.knockWaitMs) return
        }
        t.knockWaiting = false
        val nonce = ByteArray(8).also(random::nextBytes)
        val link = hub.links.add(nonce, t.id, true, now) ?: return
        link.name = t.name
        link.user = t.user
        link.resendMs = now + RESEND_MS
        t.record?.let {
            hub.relayAllow(it.endpoints)
            hub.meetWays(link, it.endpoints)
            hub.meet(link, it.endpoints)
        }
        send("knock", t.keys, t.id, nonce, true)
        t.delayMs = if (t.delayMs == 0L) KNOCK_FIRST_MS else minOf(t.delayMs * 2, KNOCK_LONGEST_MS)
        t.knockMs = now + t.delayMs
    }

    /** Who may reach us: with `paired` our own devices and friends, with `nobody` none. */
    private fun answers(id: String): Boolean {
        val who = host.who()
        if (who == NearbyWho.NOBODY || host.blocked(id)) return false
        return who == NearbyWho.EVERYONE || byId(id) != null || host.friendly(id)
    }

    /** A knock, a here or a ways: sealed, as it came. */
    fun heard(sealed: ByteArray, own: ReachNative.FindKeys, now: Long) {
        val r = hub.open(sealed, own.seal, host.id(), true) ?: return
        val name = nearbyName(r.name)
        val user = nearbyUser(r.user) ?: return
        if (user.isEmpty() || r.id == host.id()) return
        hub.relayAllow(r.endpoints)
        if (r.t == "ways") {
            val wLink = hub.links.of(r.l) ?: return
            if (wLink.id != r.id || wLink.stream == 0L || !wLink.peerMany) return
            hub.meetWays(wLink, r.endpoints)
            return
        }
        val link = hub.links.of(r.nonce)
        if (r.t == "knock") {
            if (link != null || !answers(r.id)) return
            val keys = netKeys(user, r.id) ?: return
            host.awake()
            hub.relayNeed()
            val made = hub.links.add(r.nonce, r.id, false, now) ?: return
            made.name = name
            made.user = user
            made.peerMany = r.w == 1
            val answer = {
                hub.meetWays(made, r.endpoints)
                hub.meet(made, r.endpoints)
                send("here", keys, r.id, r.nonce, true)
            }
            // In the background our outside address (and relay) is asked for only now.
            val waitMs = maxOf(
                if (hub.askOutside()) STUN_WAIT_MS else 0L,
                if (!hub.relayReady() && hub.relayWaiting()) RELAY_WAIT_MS else 0L
            )
            if (waitMs > 0L) hub.later(waitMs, answer) else answer()
            return
        }
        if (link == null || !link.knocker || link.id != r.id) return
        link.name = name
        link.user = user
        link.answered = true
        hub.answered(link.id)
        if (r.w == 1) link.peerMany = true
        hub.meetWays(link, r.endpoints)
        if (link.stream == 0L) hub.meet(link, r.endpoints)
        targets.filter { it.id == r.id }.forEach {
            it.name = name
            if (it.answeredMs == 0L) it.answeredMs = now
        }
    }

    private fun look(plan: NetPlan, now: Long, sinceMs: Long, ready: Boolean, relays: Boolean, servers: Boolean) {
        val listed = host.listed().associateBy { it.id }
        host.nodes().forEach { byId(it)?.node = true }
        var looking = targets.count { it.looking != 0L }
        for (t in targets.toList()) {
            val device = if (t.id.isEmpty()) null else listed[t.id]
            if (t.kind == NetKind.FIND && t.found != null &&
                (device != null || t.answeredMs != 0L && now - t.answeredMs >= HERE_WAIT_MS)
            ) {
                t.found?.invoke(NetFound(t.id, device?.name?.ifEmpty { null } ?: t.name.ifEmpty { t.user }, t.user))
                t.found = null
            }
            if (device != null) { // a way there: nothing to do
                t.delayMs = 0
                t.knockMs = 0
                continue
            }
            if (t.kind == NetKind.FIND && t.missing) continue
            if (plan.dht && ready && t.looking == 0L && now >= t.lookupMs && looking < LOOKUPS_MAX) {
                if (hub.lookUp(t.keys.signPublic, "ep", ++token)) {
                    t.looking = token
                    looking++
                    t.lookupMs = now + LOOKUP_MS - LOOKUP_SPREAD_MS / 2 + Random.nextLong(LOOKUP_SPREAD_MS)
                }
            }
            val wanted = t.wantedMs > now || t.node
            val known = t.id.isNotEmpty() && (t.kind != NetKind.FIND || t.record != null)
            // The record says where to send; without one wait for DHT unless a server is connected (R23).
            val looked = t.record != null || !plan.dht || servers || ready && t.looking == 0L
            if (wanted && known && looked && (t.knockWaiting || now >= t.knockMs) && !hub.links.linking(t.id) &&
                (relays || servers || now - sinceMs > 5_000)
            ) {
                knock(t, now)
            }
        }
    }

    fun tick(plan: NetPlan, now: Long, sinceMs: Long, ready: Boolean, relays: Boolean, servers: Boolean = false) {
        if (now >= sourcesMs) {
            sourcesMs = now + SOURCES_MS
            sources(now)
        }
        for (link in hub.links.all) {
            if (link.dead || !link.knocker || link.stream != 0L || link.answered || now < link.resendMs ||
                now - link.madeMs >= MEETING_MS - 1_000
            ) continue
            link.resendMs = now + RESEND_MS
            targets.find { it.id == link.id }?.let { send("knock", it.keys, it.id, link.nonce, false) }
        }
        if (now >= lookMs) {
            lookMs = now + TICK_MS
            look(plan, now, sinceMs, ready, relays, servers)
        }
    }
}
