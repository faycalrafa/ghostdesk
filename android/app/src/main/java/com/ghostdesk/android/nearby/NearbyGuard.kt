package com.ghostdesk.android.nearby

import java.io.Closeable
import java.net.Inet4Address
import java.net.InetAddress
import java.nio.ByteBuffer

/** Private, link-local and loopback ranges only; the same list as on Linux. */
fun isLocalAddress(address: InetAddress): Boolean {
    if (address !is Inet4Address) return false
    val (a, b) = address.address.map { it.toInt() and 0xFF }
    return when (a) {
        10, 127 -> true
        172 -> b in 16..31
        192 -> b == 168
        169 -> b == 254
        else -> false
    }
}

/** In 100.64.0.0/10, the range Tailscale gives addresses from. Mobile networks use it too. */
fun isTailnetAddress(address: InetAddress?): Boolean =
    address is Inet4Address && address.address.let { it[0].toInt() == 100 && (it[1].toInt() and 0xC0) == 0x40 }

/** Whether a connection between [peer] and this device's address [local] runs through Tailscale, where this device is [own]. */
fun isOverTailnet(peer: InetAddress?, local: InetAddress?, own: InetAddress?): Boolean =
    own != null && local == own && isTailnetAddress(own) && isTailnetAddress(peer)

/** A network this device is on: its own address there, and how many bits all addresses share. */
class NearbySubnet(internal val address: InetAddress, private val prefix: Int) {
    internal operator fun contains(other: Inet4Address): Boolean {
        // A single address, as VPNs have, is no network.
        if (address !is Inet4Address || prefix !in 1..31) return false
        return (address.bits() xor other.bits()) ushr (32 - prefix) == 0
    }

    private fun InetAddress.bits(): Int = ByteBuffer.wrap(address).int
}

/** May files be exchanged with [address]? True for loopback and for an allowed range inside one of [subnets]. */
fun isNearbyAddress(address: InetAddress, subnets: List<NearbySubnet>): Boolean =
    address is Inet4Address && (address.isLoopbackAddress || isLocalAddress(address) && subnets.any { address in it })

/** Who may connect and ask, and how often. One per device; safe from any thread. */
class NearbyGuard(
    private val ownTailnet: () -> InetAddress? = { null }, private val subnets: () -> List<NearbySubnet> = { emptyList() }
) {
    internal sealed interface PeerKey {
        data class Ip(val address: InetAddress) : PeerKey
        data class Bluetooth(val address: String) : PeerKey
        /** A stream of the service `reach`: strikes count for the device, never for an address. */
        data class Reach(val id: String) : PeerKey
    }

    private class History {
        val strikes = ArrayDeque<Long>()
        var last = 0L
        var blockedUntil = Long.MIN_VALUE
    }

    private val histories = HashMap<PeerKey, History>()
    private val btGlobalStrikes = ArrayDeque<Long>()
    private var btBlockedUntil = Long.MIN_VALUE

    /** Oldest first. */
    private val visits = LinkedHashSet<Visit>()

    /**
     * Null when [address] is elsewhere, or too many connections are open. Close the visit with the connection.
     * [local] is this device's end of it, which tells Tailscale from other networks with such addresses.
     * When all are open, the oldest one that has not said anything yet gives way: [drop] must close the connection then.
     */
    fun enter(address: InetAddress, local: InetAddress? = null, drop: () -> Unit = {}): Visit? {
        val near = if (isTailnetAddress(address)) isOverTailnet(address, local, ownTailnet()) else isNearbyAddress(address, subnets())
        if (!near) return null
        val (visit, victim) = admit(PeerKey.Ip(address), drop)
        victim?.drop?.invoke()
        return visit
    }

    /** Admits a Bluetooth peer under a non-IP guard key. Close the visit with the connection. */
    fun enterBluetooth(btAddress: String, drop: () -> Unit = {}): Visit? {
        val normalized = btAddress.uppercase()
        if (normalized.isEmpty()) return null
        val (visit, victim) = admit(PeerKey.Bluetooth(normalized), drop)
        victim?.drop?.invoke()
        return visit
    }

    /** Admits a stream of the service `reach` under the id it claims. Close the visit with the connection. */
    fun enterReach(deviceId: String, drop: () -> Unit = {}): Visit? {
        val (visit, victim) = admit(PeerKey.Reach(deviceId), drop)
        victim?.drop?.invoke()
        return visit
    }

    /** The new visit, if any, and the one that gives way to it. */
    @Synchronized
    private fun admit(key: PeerKey, drop: () -> Unit): Pair<Visit?, Visit?> {
        // One device could take every connection, or push all others out.
        if (visits.count { it.peerKey == key } >= VISITS_PER_ADDRESS) return null to null
        val victim = if (visits.size < VISITS_MAX) null else visits.firstOrNull { !it.settled } ?: return null to null
        victim?.let(visits::remove)
        return Visit(key, drop).also(visits::add) to victim
    }

    @Synchronized
    fun blocked(address: InetAddress, now: Long): Boolean = blockedKey(PeerKey.Ip(address), now)

    @Synchronized
    fun bluetoothBlocked(now: Long): Boolean = btBlockedUntil > now

    @Synchronized
    fun blockedBluetooth(btAddress: String, now: Long): Boolean =
        bluetoothBlocked(now) || blockedKey(PeerKey.Bluetooth(btAddress.uppercase()), now)

    private fun blockedKey(key: PeerKey, now: Long): Boolean =
        (key is PeerKey.Bluetooth && btBlockedUntil > now) ||
            histories[key].let { it != null && it.blockedUntil > now }

    /** Records a request nobody accepted. The third within ten minutes blocks [address] for ten minutes. */
    @Synchronized
    fun strike(address: InetAddress, now: Long) = strikeKey(PeerKey.Ip(address), now)

    /** Records a strike in the global unpaired Bluetooth bucket (10 within 10 minutes blocks for 10 minutes). */
    @Synchronized
    fun strikeBluetooth(now: Long) {
        btGlobalStrikes.removeAll { now - it >= WINDOW_MS }
        btGlobalStrikes.add(now)
        if (btGlobalStrikes.size >= BT_GLOBAL_STRIKES_MAX) {
            btGlobalStrikes.clear()
            btBlockedUntil = now + WINDOW_MS
        }
    }

    /** Records a strike for a Bluetooth peer in both its per-key history and the global BT bucket. */
    @Synchronized
    fun strikeBluetooth(btAddress: String, now: Long) = strikeKey(PeerKey.Bluetooth(btAddress.uppercase()), now)

    private fun strikeKey(key: PeerKey, now: Long) {
        if (key is PeerKey.Bluetooth) strikeBluetooth(now)
        if (key !in histories && histories.size >= HISTORIES_MAX) forgetOne(now)
        val history = histories.getOrPut(key) { History() }
        history.last = now
        history.strikes.removeAll { now - it >= WINDOW_MS }
        history.strikes.add(now)
        if (history.strikes.size >= STRIKES_MAX) {
            history.strikes.clear()
            history.blockedUntil = now + WINDOW_MS
        }
    }

    /** The longest idle address that is not blocked, or else the one whose block ends first. */
    private fun forgetOne(now: Long) {
        val (blocked, free) = histories.entries.partition { it.value.blockedUntil > now }
        val victim = free.minByOrNull { it.value.last } ?: blocked.minByOrNull { it.value.blockedUntil }
        victim?.let { histories.remove(it.key) }
    }

    /** One open connection. */
    inner class Visit internal constructor(internal val peerKey: PeerKey, internal val drop: () -> Unit) : Closeable {
        internal val address: InetAddress? get() = (peerKey as? PeerKey.Ip)?.address
        internal val bluetooth: Boolean get() = peerKey is PeerKey.Bluetooth
        internal val reach: Boolean get() = peerKey is PeerKey.Reach
        private var waitingFor: String? = null
        internal var settled = false
            private set

        /**
         * The first message is complete, or the device is a paired one: from now on this visit keeps its place. False when
         * another one has it already.
         */
        internal fun settle(): Boolean = synchronized(this@NearbyGuard) {
            settled = true
            this in visits
        }

        internal fun blocked(now: Long) = synchronized(this@NearbyGuard) { blockedKey(peerKey, now) }

        /** Takes a place among the waiting requests, unless [peerId] or its address has one, or none is free. */
        internal fun ask(peerId: String): Boolean = synchronized(this@NearbyGuard) {
            val waiting = visits.filter { it.waitingFor != null }
            if (waiting.size >= WAITING_MAX || waiting.any { it.waitingFor == peerId || it.peerKey == peerKey }) return false
            waitingFor = peerId
            true
        }

        /** Ends the wait. A withdrawn request counts too, or repeating it would never be stopped. */
        internal fun answered(accepted: Boolean, now: Long) = synchronized(this@NearbyGuard) {
            waitingFor = null
            if (!accepted) strikeKey(peerKey, now)
        }

        /** A request to pair that its owner did not agree to, or a wrong passkey. */
        internal fun strike(now: Long) = synchronized(this@NearbyGuard) { strikeKey(peerKey, now) }

        internal fun withdraw() = synchronized(this@NearbyGuard) { waitingFor = null }

        override fun close() {
            synchronized(this@NearbyGuard) { visits.remove(this) }
        }
    }

    private companion object {
        const val VISITS_MAX = 8
        const val VISITS_PER_ADDRESS = 3
        const val WAITING_MAX = 3
        const val HISTORIES_MAX = 64
        const val STRIKES_MAX = 3
        const val BT_GLOBAL_STRIKES_MAX = 10
    }
}

/**
 * Counts failed attempts to pair over all addresses, as anybody can have many: five in ten minutes pause them for ten,
 * or for twice as long as a pause that ended less than a day ago, but at most for [longest]. One that still runs counts
 * as failed, or many at once would get more tries.
 */
internal class NearbyPause(private val longest: Long = WINDOW_MS) {
    private val failed = ArrayDeque<Long>()
    private var running = 0
    private var until = 0L

    /** Of the last pause; 0 when there was none. */
    private var length = 0L

    /** With a new passkey everything starts anew, as what was tried before says nothing about it. */
    @Synchronized
    fun forget() {
        failed.clear()
        length = 0
    }

    @Synchronized
    fun paused(now: Long): Boolean = length > 0 && now < until

    /** False during a pause. Otherwise [end] must follow. */
    @Synchronized
    fun begin(now: Long): Boolean {
        failed.removeAll { now - it >= WINDOW_MS }
        if (length > 0 && now < until || failed.size + running >= ATTEMPTS_MAX) return false
        running++
        return true
    }

    /** True when this failure starts a pause. */
    @Synchronized
    fun end(failure: Boolean, now: Long): Boolean {
        running--
        if (!failure) return false
        failed.removeAll { now - it >= WINDOW_MS }
        failed.add(now)
        if (failed.size < ATTEMPTS_MAX) return false
        failed.clear()
        length = minOf(longest, if (length > 0 && now - until < DAY_MS) length * 2 else WINDOW_MS)
        until = now + length
        return true
    }

    private companion object {
        const val ATTEMPTS_MAX = 5
    }
}

private const val WINDOW_MS = 10 * 60 * 1000L
internal const val DAY_MS = 24 * 60 * 60 * 1000L
