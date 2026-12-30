package com.ghostdesk.android.reach

/**
 * The shared reach library (icm/docs/reach.md). When `liblo.so` cannot be loaded, [available] is false and
 * every function returns null.
 */
object ReachNative {
    val available: Boolean = try {
        System.loadLibrary("lo")
        true
    } catch (_: UnsatisfiedLinkError) {
        false
    }

    class FindKeys(
        val f: ByteArray,
        val signSeed: ByteArray,
        val signPublic: ByteArray,
        val seal: ByteArray,
        val nostrSecret: ByteArray,
        val nostrPublic: ByteArray,
    )

    /** Keys from the folded username and the 16 lower-case hex digits of the device code. */
    fun findKeys(userFolded: String, code16: String): FindKeys? {
        if (!available) return null
        val all = nativeFindKeys(userFolded.encodeToByteArray(), code16.encodeToByteArray()) ?: return null
        fun part(i: Int) = all.copyOfRange(i * KEY, (i + 1) * KEY)
        return FindKeys(part(0), part(1), part(2), part(3), part(4), part(5)).also { all.fill(0) }
    }

    fun seal(key: ByteArray, nonce: ByteArray, data: ByteArray): ByteArray? =
        if (available) nativeSeal(key, nonce, data) else null

    fun open(key: ByteArray, sealed: ByteArray): ByteArray? = if (available) nativeOpen(key, sealed) else null

    fun wipe(data: ByteArray) = data.fill(0)

    /** Private router addresses at TTL 2 and 3, four bytes each; null when the sockets are refused. */
    fun traceOuter(timeoutMs: Int): List<ByteArray>? {
        if (!available) return null
        val all = nativeTraceOuter(timeoutMs) ?: return null
        return List(all.size / 4) { all.copyOfRange(it * 4, it * 4 + 4) }
    }

    /* ---- the network half: a handle of one thread; every callback comes inside a call of it ---- */

    external fun netNew(localOk: Boolean): Long
    external fun netFree(net: Long)
    external fun netInput(net: Long, calls: NetCallbacks, from: ByteArray, data: ByteArray, nowMs: Long)
    external fun netTick(net: Long, calls: NetCallbacks, nowMs: Long): Long
    external fun netStunServer(net: Long, at: ByteArray)
    external fun netStunAsk(net: Long, calls: NetCallbacks)
    external fun netOutside(net: Long): ByteArray?
    external fun netNat(net: Long): Int
    external fun netDhtAdd(net: Long, calls: NetCallbacks, at: ByteArray)
    external fun netDhtGood(net: Long): ByteArray
    external fun netDhtGet(net: Long, calls: NetCallbacks, key: ByteArray, salt: ByteArray, token: Long): Boolean
    external fun netDhtPut(net: Long, calls: NetCallbacks, seed: ByteArray, salt: ByteArray, value: ByteArray, seq: Long): Boolean
    external fun netRecordSeal(
        net: Long, calls: NetCallbacks, record: ByteArray, target: ByteArray?, key: ByteArray, nonce: ByteArray
    ): ByteArray?
    /** [nowMs] is the clock of [netInput] for a knock or here, else Unix milliseconds. */
    external fun netRecordOpen(
        net: Long, calls: NetCallbacks, sealed: ByteArray, key: ByteArray, own: ByteArray?, knock: Boolean, nowMs: Long
    ): ByteArray?
    external fun netMeet(net: Long, calls: NetCallbacks, nonce: ByteArray, peers: ByteArray, token: Long): Boolean
    external fun netStream(net: Long, calls: NetCallbacks, at: ByteArray, slot: Int, nonce: ByteArray, token: Long): Long
    external fun netStreamSend(net: Long, calls: NetCallbacks, stream: Long, data: ByteArray, from: Int): Int
    external fun netStreamRecv(net: Long, calls: NetCallbacks, stream: Long): ByteArray?
    external fun netStreamClose(net: Long, calls: NetCallbacks, stream: Long)
    external fun relaySet(
        net: Long, calls: NetCallbacks, slot: Int, server: ByteArray, tunnel: Boolean, user: ByteArray, pass: ByteArray
    ): Boolean
    external fun relayDrop(net: Long, calls: NetCallbacks, slot: Int)
    external fun relayAt(net: Long, slot: Int): ByteArray?
    external fun relayAllow(net: Long, peer: ByteArray)
    external fun tunnelInput(net: Long, calls: NetCallbacks, slot: Int, data: ByteArray, nowMs: Long)
    external fun streamWays(net: Long, calls: NetCallbacks, stream: Long, peers: ByteArray?, slots: ByteArray?)
    external fun streamWay(net: Long, stream: Long): ByteArray?
    external fun streamWaySlot(net: Long, stream: Long): Int

    external fun nostrEvent(
        random: ByteArray, kind: Int, created: Long, to: ByteArray, expiration: Long, content: ByteArray
    ): ByteArray?
    external fun nostrReq(own: ByteArray, now: Long, since: Long): ByteArray?
    external fun nostrRead(message: ByteArray): ByteArray?

    external fun rankNew(ids: Array<String>, addrs: ByteArray?, loads: IntArray): Long
    external fun rankFree(rank: Long)
    external fun rankRequest(rank: Long, idx: Int, which: Int, rnd: ByteArray, nowMs: Long): ByteArray?
    external fun rankAnswer(rank: Long, data: ByteArray, from: ByteArray, nowMs: Long): Boolean
    external fun rankMarkSent(rank: Long, idx: Int, which: Int, nowMs: Long)
    external fun rankNumber(rank: Long, idx: Int, which: Int, nowMs: Long): Boolean
    external fun rankOver(rank: Long, nowMs: Long): Boolean
    external fun rankSort(rank: Long, outIds: Array<String>): IntArray?

    private const val KEY = 32

    private external fun nativeFindKeys(user: ByteArray, code: ByteArray): ByteArray?
    private external fun nativeSeal(key: ByteArray, nonce: ByteArray, data: ByteArray): ByteArray?
    private external fun nativeOpen(key: ByteArray, sealed: ByteArray): ByteArray?
    private external fun nativeTraceOuter(timeoutMs: Int): ByteArray?
}

/** What the C side calls, by these names. Addresses are four bytes and the port, big end first. */
interface NetCallbacks {
    fun send(to: ByteArray, data: ByteArray)
    fun unixTime(): Long
    fun outside()
    fun dhtDone(token: Long, value: ByteArray?)
    fun met(token: Long, found: ByteArray?, slot: Int)
    fun ended(token: Long)
    fun sign(message: ByteArray): ByteArray?
    fun check(id: ByteArray, key: ByteArray, message: ByteArray, signature: ByteArray): Boolean
    fun relay(slot: Int, event: Int, code: Int)
    fun tunnel(slot: Int, data: ByteArray)
    fun wantWay(token: Long)
}
