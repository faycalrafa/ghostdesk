package com.ghostdesk.android.reach

import com.ghostdesk.android.master.RelayLimit
import com.ghostdesk.android.master.TurnCred
import java.net.Inet4Address
import java.net.InetAddress

/* TURN relay allocation, UDP/WSS fallback, permissions, limits and state (R24, R25), as gd_net_relay.c. */

internal const val LO_RELAY_SLOTS = 2
internal const val LO_RELAY_READY = 0
internal const val LO_RELAY_LOST = 1
internal const val LO_RELAY_REFUSED = 2

private const val RELAY_IDLE_MS = 60_000L
private const val RELAY_CRED_ASK_MS = 10_000L
private const val RELAY_CRED_HURRY_MS = 2_000L // while a link waits for a relay
private const val RELAY_RETRY_MS = 2_000L
private const val RELAY_FRESH_MS = 8_000L
private const val RELAY_REFUSED_MS = 60_000L
private const val RELAY_UDP_RETRY_MS = 10L * 60 * 1000
private const val RELAY_UDP_MISS_MAX = 3
private const val TUN_QUEUE_MAX = 8
private const val TUN_PKT_MAX = 1500

data class NetRelayState(val state: String = "off", val tunnel: Boolean = false, val why: String = "", val till: Long = 0L)

internal fun isPublicIpv4(addr: ByteArray): Boolean {
    if (addr.size != 6) return false
    val port = ((addr[4].toInt() and 0xFF) shl 8) or (addr[5].toInt() and 0xFF)
    if (port == 0) return false
    val a = addr[0].toInt() and 0xFF
    val b = addr[1].toInt() and 0xFF
    if (a == 0 || a == 10 || a == 127 || a >= 224) return false
    if ((a == 172 && (b and 0xF0) == 16) || (a == 192 && b == 168)) return false
    return !(a == 169 && b == 254) && !(a == 100 && (b and 0xC0) == 64)
}

internal fun parseTurnServer(url: String): ByteArray? {
    if (!url.startsWith("turn:")) return null
    var body = url.removePrefix("turn:").substringBefore('?')
    var port = 3478
    val colon = body.lastIndexOf(':')
    if (colon >= 0) {
        port = body.substring(colon + 1).toIntOrNull() ?: return null
        if (port !in 1..65535) return null
        body = body.substring(0, colon)
    }
    if (body.isEmpty() || !body.all { it in '0'..'9' || it == '.' }) return null
    val ip = runCatching { InetAddress.getByName(body) as? Inet4Address }.getOrNull()?.address ?: return null
    return ip + byteArrayOf((port ushr 8).toByte(), port.toByte())
}

internal interface NetRelayNative {
    fun relaySet(slot: Int, server: ByteArray, tunnel: Boolean, user: String, pass: String): Boolean
    fun relayDrop(slot: Int)
    fun relayAt(slot: Int): ByteArray?
    fun relayAllow(peer: ByteArray)
    fun tunnelInput(slot: Int, data: ByteArray, nowMs: Long)
    fun streamWaySlot(stream: Long): Int
}

internal typealias NetTunnelMaker = (
    String, () -> Long, (RelayClient) -> Unit, (ByteArray) -> Unit, () -> Unit
) -> RelayClient

internal class NetRelay(
    private val native: NetRelayNative, private val postToOwner: (() -> Unit) -> Unit,
    private val clock: () -> Long,
    private val tunnelMaker: NetTunnelMaker = { url, ping, opened, binary, changed ->
        RelayClient(url, ping, opened, {}, changed, binary = binary)
    },
    private val pingMs: () -> Long = { 20_000L }
) {
    private class SlotCfg(
        var server: ByteArray = ByteArray(0), var user: String = "", var pass: String = "",
        var wss: String = "", var tunnel: Boolean = false, var have: Boolean = false
    )
    private val cfg = Array(LO_RELAY_SLOTS) { SlotCfg() }
    var slot = 0; private set
    var tunnel = false; private set
    var state = "off"; private set
    var why = ""; private set
    var till = 0L; private set
    private var wanted = false; private var lastUseMs = 0L; private var credAskMs = 0L; private var retryMs = 0L
    private var udpRetryMs = 0L; private var udpUnanswered = 0; private var needOther = false
    /** The same relay is tried again; another would do. */
    private var hunt = false
    private var fails = 0; private var readyMs = 0L
    private var badCred = "" // for the next tick to forget
    private var pendingDrop = 0; private var pendingTunnel = 0; private var pendingUdp = 0; private var pendingRestart = 0
    private var tunClient: RelayClient? = null; private var tunSlot = 0; private var tunOpen = false
    private val tunQueue = ArrayDeque<ByteArray>()

    fun snapshot() = NetRelayState(state, tunnel, why, till)
    fun ready(): Boolean = slot > 0 && native.relayAt(slot) != null
    fun addr(): ByteArray? = if (slot > 0) native.relayAt(slot) else null
    fun waiting(hasTurnDirNode: Boolean): Boolean =
        !ready() && state != "refused" && (slot > 0 || cfg[0].have || cfg[1].have || hasTurnDirNode)

    fun need(nowMs: Long) {
        lastUseMs = nowMs
        wanted = true
    }

    fun other(nowMs: Long) {
        lastUseMs = nowMs
        wanted = true
        // One that has just come, or is on its way, is given its time.
        if (slot != 0 && (!ready() || nowMs - readyMs < RELAY_FRESH_MS)) return
        needOther = slot != 0
    }

    fun allowEps(eps: List<ByteArray>, localOk: Boolean) {
        for (ep in eps) {
            if (ep.size != 6) continue
            val port = ((ep[4].toInt() and 0xFF) shl 8) or (ep[5].toInt() and 0xFF)
            if (port == 0) continue
            if (!localOk && !isPublicIpv4(ep)) continue
            native.relayAllow(ep)
        }
    }

    fun onLimit(limit: RelayLimit, nowMs: Long) {
        if (limit.what != "month" && limit.what != "allocations" && limit.what != "server") return
        why = limit.what
        till = limit.till
        state = "refused"
        retryMs = nowMs + RELAY_REFUSED_MS
        if (slot > 0) pendingDrop = slot
    }

    fun stop(keepRefused: Boolean = true) {
        clearTunnel()
        native.relayDrop(1)
        native.relayDrop(2)
        val keepWhy = if (keepRefused && state == "refused") why else ""
        val keepTill = if (keepRefused && state == "refused") till else 0L
        val keepRetry = if (keepRefused && state == "refused") retryMs else 0L
        val keepState = if (keepRefused && state == "refused") "refused" else "off"
        cfg.forEach { it.have = false; it.user = ""; it.pass = ""; it.wss = ""; it.tunnel = false; it.server = ByteArray(0) }
        slot = 0; tunnel = false; wanted = false; lastUseMs = 0L; credAskMs = 0L
        udpRetryMs = 0L; udpUnanswered = 0; needOther = false; hunt = false; fails = 0; badCred = ""
        pendingDrop = 0; pendingTunnel = 0; pendingUdp = 0; pendingRestart = 0
        state = keepState; why = keepWhy; till = keepTill; retryMs = keepRetry
    }

    fun networkChanged() {
        udpRetryMs = 0L
        udpUnanswered = 0
        if (slot > 0) pendingRestart = slot
    }

    fun udpOut(to: ByteArray) {
        if (slot == 0 || tunnel || state == "ready" || to.size != 6) return
        val c = cfg[slot - 1]
        if (!to.contentEquals(c.server)) return
        if (++udpUnanswered >= RELAY_UDP_MISS_MAX && c.wss.isNotEmpty()) pendingTunnel = slot
    }

    fun udpIn(from: ByteArray) {
        if (slot == 0 || tunnel || from.size != 6) return
        if (from.contentEquals(cfg[slot - 1].server)) udpUnanswered = 0
    }

    fun onTunnelOut(outSlot: Int, data: ByteArray) {
        val c = tunClient ?: return
        if (outSlot != tunSlot || data.isEmpty() || data.size > TUN_PKT_MAX) return
        if (tunOpen) c.sendBinary(data)
        else if (tunQueue.size < TUN_QUEUE_MAX) tunQueue.addLast(data.copyOf())
    }

    fun onEvent(evSlot: Int, event: Int, code: Int, nowMs: Long) {
        when (event) {
            LO_RELAY_READY -> { state = "ready"; slot = evSlot; udpUnanswered = 0; fails = 0; hunt = false; readyMs = nowMs; why = ""; till = 0L }
            LO_RELAY_LOST -> {
                val c = cfg.getOrNull(evSlot - 1)
                if (code == 0 && c != null && !c.tunnel && c.wss.isNotEmpty()) pendingTunnel = evSlot
                else slotFailed(evSlot, nowMs)
            }
            LO_RELAY_REFUSED -> if (code == 403 && evSlot in 1..LO_RELAY_SLOTS && cfg[2 - evSlot].have) {
                slotFailed(evSlot, nowMs) // it does not let us in; another one may
            } else {
                pendingDrop = evSlot; state = "refused"; retryMs = nowMs + RELAY_REFUSED_MS
                if (why.isEmpty()) why = if (code == 486) "allocations" else ""
            }
        }
    }

    /** This relay does not answer, or not to this credential. */
    private fun slotFailed(s: Int, nowMs: Long) {
        pendingDrop = s; state = "lost"
        val c = cfg.getOrNull(s - 1) ?: return
        badCred = c.pass; c.have = false; credAskMs = 0L
        retryMs = if (cfg[2 - s].have) 0L else nowMs + (RELAY_RETRY_MS shl fails)
        if (fails < 3) fails++
    }

    fun linkWay(stream: Long): String {
        val s = native.streamWaySlot(stream)
        if (s <= 0 || s > LO_RELAY_SLOTS) return ""
        return if (cfg[s - 1].tunnel) "relay443" else "relay"
    }

    fun tick(nowMs: Long, links: List<NetLink>, creds: () -> List<TurnCred>, wantCreds: () -> Unit, sendWays: (NetLink) -> Unit, forget: (String) -> Unit = {}) {
        if (badCred.isNotEmpty()) { forget(badCred); badCred = "" }
        if (pendingDrop != 0) {
            val s = pendingDrop; pendingDrop = 0
            if (s == tunSlot) clearTunnel()
            native.relayDrop(s); if (slot == s) { slot = 0; tunnel = false }
        }
        if (pendingRestart != 0) { val s = pendingRestart; pendingRestart = 0; if (s in 1..LO_RELAY_SLOTS && cfg[s - 1].have) startSlot(s, false, nowMs) }
        if (pendingTunnel != 0) { val s = pendingTunnel; pendingTunnel = 0; if (s in 1..LO_RELAY_SLOTS && cfg[s - 1].have && cfg[s - 1].wss.isNotEmpty()) startSlot(s, true, nowMs) }
        if (pendingUdp != 0) { val s = pendingUdp; pendingUdp = 0; if (s in 1..LO_RELAY_SLOTS && cfg[s - 1].have) startSlot(s, false, nowMs) }
        if (wanted && links.none { !it.dead } && nowMs - lastUseMs >= RELAY_IDLE_MS) { stop(); return }
        if (!wanted) return
        refreshCreds(creds(), nowMs, links.any { !it.dead }, wantCreds)
        if (tunnel && slot > 0 && udpRetryMs != 0L && nowMs >= udpRetryMs) {
            udpRetryMs = 0L; startSlot(slot, false, nowMs)
        }
        if (slot != 0 && (needOther || (hunt && cfg[2 - slot].have))) {
            val was = slot; val move = cfg[2 - was].have
            needOther = false; hunt = !move; credAskMs = 0L // the only one is made anew, which also shows whether it still answers
            if (move || cfg[was - 1].have) { native.relayDrop(was); startSlot(if (move) 3 - was else was, false, nowMs) }
        } else if (slot == 0 && state != "refused" && nowMs >= retryMs) {
            when {
                cfg[0].have -> startSlot(1, false, nowMs)
                cfg[1].have -> startSlot(2, false, nowMs)
            }
        }
        for (link in links) {
            val ready = ready()
            if (link.dead || link.stream == 0L || !(link.wantWay || (link.wayRelay && ready))) continue
            if (!ready && nowMs < link.wayMs && state != "refused") continue
            link.wantWay = false
            if (ready) link.wayRelay = false
            sendWays(link)
        }
    }

    /** A relay keeps its place: the list moves up when a credential ends, the slots must not. */
    private fun refreshCreds(list: List<TurnCred>, nowMs: Long, linked: Boolean, wantCreds: () -> Unit) {
        val left = list.mapNotNull { c ->
            parseTurnServer(c.urls)?.takeIf { c.username.isNotEmpty() && c.credential.isNotEmpty() }?.let { it to c }
        }.toMutableList()
        fun put(i: Int, item: Pair<ByteArray, TurnCred>) = cfg[i].apply {
            server = item.first; user = item.second.username; pass = item.second.credential; wss = item.second.wss; have = true
        }
        for (i in 0 until LO_RELAY_SLOTS) {
            val same = if (cfg[i].have) left.find { it.first.contentEquals(cfg[i].server) } else null
            if (same == null) cfg[i].have = false else { put(i, same); left.remove(same) }
        }
        for (i in 0 until LO_RELAY_SLOTS) if (!cfg[i].have && i != slot - 1 && left.isNotEmpty()) put(i, left.removeAt(0))
        val hurry = linked && (slot == 0 || hunt)
        val needMore = list.isEmpty() || (list.size < LO_RELAY_SLOTS && (hurry || fails > 0 || needOther))
        if (needMore && nowMs >= credAskMs) {
            wantCreds()
            credAskMs = nowMs + if (hurry) RELAY_CRED_HURRY_MS else RELAY_CRED_ASK_MS
        }
    }

    private fun startSlot(s: Int, useTunnel: Boolean, nowMs: Long) {
        val c = cfg.getOrNull(s - 1) ?: return
        if (!c.have) return
        clearTunnel()
        c.tunnel = useTunnel
        slot = s; tunnel = useTunnel; udpUnanswered = 0
        pendingDrop = 0; pendingTunnel = 0; pendingRestart = 0
        if (state == "ready") state = "lost" // until this one answers
        if (useTunnel) {
            udpRetryMs = nowMs + RELAY_UDP_RETRY_MS
            tunSlot = s
            lateinit var made: RelayClient
            made = tunnelMaker(
                c.wss, pingMs,
                { client -> postToOwner { if (tunClient === client && tunSlot == s) flushTunnel() } },
                { data -> postToOwner { if (tunClient === made && tunSlot == s && data.size in 1..TUN_PKT_MAX) native.tunnelInput(s, data, clock()) } },
                { postToOwner { if (tunClient === made && tunOpen && !made.open) onTunnelClosed(s, clock()) } }
            )
            tunClient = made
            made.start()
        }
        native.relaySet(s, c.server, useTunnel, c.user, c.pass)
    }

    private fun flushTunnel() {
        val c = tunClient ?: return
        tunOpen = true
        while (tunQueue.isNotEmpty()) c.sendBinary(tunQueue.removeFirst())
    }

    private fun onTunnelClosed(s: Int, nowMs: Long) {
        clearTunnel()
        slotFailed(s, nowMs)
    }

    private fun clearTunnel() {
        tunClient?.close(); tunClient = null; tunSlot = 0; tunOpen = false; tunQueue.clear()
    }
}
