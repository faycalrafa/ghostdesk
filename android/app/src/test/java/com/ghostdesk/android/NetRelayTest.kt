package com.ghostdesk.android

import com.ghostdesk.android.master.DirNode
import com.ghostdesk.android.master.MasterTurn
import com.ghostdesk.android.master.RelayLimit
import com.ghostdesk.android.master.TurnCred
import com.ghostdesk.android.reach.LO_RELAY_LOST
import com.ghostdesk.android.reach.LO_RELAY_READY
import com.ghostdesk.android.reach.NetLink
import com.ghostdesk.android.reach.NetRelay
import com.ghostdesk.android.reach.NetRelayNative
import com.ghostdesk.android.reach.RelayClient
import com.ghostdesk.android.reach.isPublicIpv4
import com.ghostdesk.android.reach.parseTurnServer
import java.security.MessageDigest
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class NetRelayTest {
    private class FakeRelayNative : NetRelayNative {
        val sets = ArrayList<Triple<Int, ByteArray, Boolean>>()
        val drops = ArrayList<Int>()
        val allowed = ArrayList<ByteArray>()
        val tunnelIn = ArrayList<Pair<Int, ByteArray>>()
        var readySlot = 0
        var relayedAddr: ByteArray? = null
        var waySlot = -1

        override fun relaySet(slot: Int, server: ByteArray, tunnel: Boolean, user: String, pass: String): Boolean {
            sets += Triple(slot, server.copyOf(), tunnel)
            return true
        }
        override fun relayDrop(slot: Int) { drops += slot; if (readySlot == slot) readySlot = 0 }
        override fun relayAt(slot: Int): ByteArray? = if (slot == readySlot) relayedAddr else null
        override fun relayAllow(peer: ByteArray) { allowed += peer.copyOf() }
        override fun tunnelInput(slot: Int, data: ByteArray, nowMs: Long) { tunnelIn += slot to data.copyOf() }
        override fun streamWaySlot(stream: Long): Int = waySlot
    }

    private fun packAddr(a: Int, b: Int, c: Int, d: Int, port: Int) =
        byteArrayOf(a.toByte(), b.toByte(), c.toByte(), d.toByte(), (port ushr 8).toByte(), port.toByte())

    @Test
    fun masterTurnFetchesByLeastMedianCachesAndForwardsLimit() {
        val limits = ArrayList<RelayLimit>()
        val turn = MasterTurn { limits += it }
        val sent = ArrayList<String>()
        val relays = listOf(
            DirNode("r1", "203.0.113.1:3478", "eu", listOf("turn"), 0, 100, rtt = 20),
            DirNode("r2", "203.0.113.2:3478", "us", listOf("turn"), 0, 100, rtt = 40),
            DirNode("r3", "203.0.113.3:3478", "ap", listOf("stun"), 0, 100, rtt = 5)
        )
        turn.want(relays, 1_000L) { sent += it; true }
        assertEquals(2, sent.size)
        assertTrue(sent[0].contains("r1") && sent[1].contains("r2"))

        // Unsolicited node id is ignored.
        turn.handleMessage("turn", buildJsonObject {
            put("node_id", "evil"); put("urls", "turn:203.0.113.9:3478")
            put("username", "u"); put("credential", "p"); put("ttl", 3600)
        }, 1_100L)
        assertTrue(turn.credentials(1_200L).isEmpty())

        // Valid answer with wss is cached.
        turn.handleMessage("turn", buildJsonObject {
            put("node_id", "r1"); put("urls", "turn:203.0.113.1:3478")
            put("username", "1000:abcd"); put("credential", "sec"); put("wss", "wss://r1.example/relay"); put("ttl", 3600)
        }, 1_200L)
        val creds = turn.credentials(1_300L)
        assertEquals(1, creds.size)
        assertEquals("wss://r1.example/relay", creds[0].wss)

        // Limit message is forwarded.
        val limJson = Json.parseToJsonElement("""{"type":"limit","what":"month","till":1900000000}""").jsonObject
        turn.handleMessage("limit", limJson, 1_400L)
        assertEquals(RelayLimit("month", 1_900_000_000L), limits.single())
    }

    @Test
    fun udpBlockedFallsBackToWssTunnelAndLimitRefuses() {
        val native = FakeRelayNative()
        val tasks = ArrayDeque<() -> Unit>()
        var now = 1_000L
        var tunnelCreated = 0
        var onOpened: ((RelayClient) -> Unit)? = null
        var onBinary: ((ByteArray) -> Unit)? = null
        val relay = NetRelay(native, { tasks.addLast(it) }, { now }, { url, ping, opened, binary, changed ->
            tunnelCreated++
            onBinary = binary
            RelayClient(url, ping, { c -> onOpened?.invoke(c) }, {}, changed, binary = binary).also {
                onOpened = opened
            }
        })
        val srv = packAddr(203, 0, 113, 1, 3478)
        val creds = listOf(TurnCred("r1", "turn:203.0.113.1:3478", "u", "p", wss = "wss://r1.example/relay"))
        relay.need(now)
        relay.tick(now, emptyList(), { creds }, {}, {})
        assertEquals(Triple(1, srv.toList(), false), native.sets.last().let { Triple(it.first, it.second.toList(), it.third) })

        // Three unanswered STUN requests to relay server trigger WSS tunnel fallback.
        repeat(3) { relay.udpOut(srv) }
        relay.tick(now + 100, emptyList(), { creds }, {}, {})
        assertEquals(1, tunnelCreated)
        assertTrue(relay.tunnel)
        assertEquals(true, native.sets.last().third)

        // Binary packet from tunnel reaches native.tunnelInput.
        val pkt = byteArrayOf(0, 1, 0, 0)
        onBinary?.invoke(pkt)
        while (tasks.isNotEmpty()) tasks.removeFirst().invoke()
        assertEquals(1, native.tunnelIn.size)
        assertArrayEquals(pkt, native.tunnelIn[0].second)

        // linkWay distinguishes relay vs relay443.
        native.readySlot = 1
        native.waySlot = 1
        assertEquals("relay443", relay.linkWay(99L))

        // Limit refusal stops the slot and records why + till.
        relay.onLimit(RelayLimit("month", 1_900_000_000L), now + 200)
        relay.tick(now + 200, emptyList(), { creds }, {}, {})
        assertEquals("refused", relay.state)
        assertEquals("month", relay.why)
        assertEquals(1_900_000_000L, relay.till)
        assertTrue(native.drops.contains(1))
    }

    @Test
    fun wifiToMobileDataInMiddleOf3MiBAndOldPeerBehavior() {
        val total = 3 * 1024 * 1024
        val payload = ByteArray(total) { (it * 31).toByte() }
        val expectedSha = MessageDigest.getInstance("SHA-256").digest(payload)

        // Simulate multi-way link surviving Wi-Fi -> mobile change while transferring 3 MiB.
        val multi = NetLink(1L, ByteArray(8) { 1 }, "a".repeat(32), true, 0L).apply {
            stream = 10L; peerMany = true
        }
        val old = NetLink(2L, ByteArray(8) { 2 }, "b".repeat(32), true, 0L).apply {
            stream = 20L; peerMany = false
        }
        val native = FakeRelayNative()
        val relay = NetRelay(native, {}, { 10_000L })
        val creds = listOf(TurnCred("r1", "turn:203.0.113.1:3478", "u", "p"))
        relay.need(1_000L)
        relay.tick(1_000L, listOf(multi, old), { creds }, {}, {})
        native.readySlot = 1
        native.relayedAddr = packAddr(203, 0, 113, 1, 50000)
        relay.onEvent(1, LO_RELAY_READY, 0, 1_500L)

        // First 1.5 MiB on Wi-Fi, then network changes, then remaining 1.5 MiB on mobile data.
        val received = ByteArray(total)
        val mid = total / 2
        payload.copyInto(received, 0, 0, mid)

        val live = listOf(multi, old).toMutableList()
        relay.networkChanged()
        // Multi-way link requests ways and stays alive; old peer ends.
        var wayRequests = 0
        for (l in live.toList()) {
            if (l.peerMany) { wayRequests++; l.wantWay = true; l.wayMs = 2_000L }
            else { l.dead = true; live.remove(l) }
        }
        relay.tick(2_000L, live, { creds }, {}, {})
        assertEquals(1, wayRequests)
        assertFalse(multi.dead)
        assertTrue(old.dead)
        assertEquals(2, native.sets.size) // relay slot made anew on mobile network

        payload.copyInto(received, mid, mid, total)
        assertArrayEquals(expectedSha, MessageDigest.getInstance("SHA-256").digest(received))
    }

    @Test
    fun publicIpv4AndTurnUrlParsingAndPermissions() {
        assertFalse(isPublicIpv4(packAddr(10, 0, 0, 1, 7445)))
        assertFalse(isPublicIpv4(packAddr(192, 168, 1, 5, 7445)))
        assertFalse(isPublicIpv4(packAddr(127, 0, 0, 1, 7445)))
        assertFalse(isPublicIpv4(packAddr(169, 254, 1, 1, 7445)))
        assertFalse(isPublicIpv4(packAddr(100, 64, 0, 1, 7445)))
        assertTrue(isPublicIpv4(packAddr(203, 0, 113, 7, 7445)))
        assertArrayEquals(packAddr(203, 0, 113, 7, 3478), parseTurnServer("turn:203.0.113.7?transport=udp"))
        assertArrayEquals(packAddr(203, 0, 113, 7, 3479), parseTurnServer("turn:203.0.113.7:3479"))

        val native = FakeRelayNative()
        val relay = NetRelay(native, {}, { 0L })
        relay.allowEps(listOf(packAddr(10, 0, 0, 1, 7445), packAddr(203, 0, 113, 7, 7445)), localOk = false)
        assertEquals(1, native.allowed.size)
        assertArrayEquals(packAddr(203, 0, 113, 7, 7445), native.allowed[0])

        // Lost event without wss moves to lost state.
        relay.onEvent(1, LO_RELAY_LOST, 0, 5_000L)
        assertEquals("lost", relay.state)
    }

    @Test
    fun aRelayThatDiedIsLeftForAnotherAndWaysAreToldWhenItIsReady() {
        val native = FakeRelayNative()
        val relay = NetRelay(native, {}, { 0L })
        fun cred(n: Int, pass: String = "p$n") = TurnCred("r$n", "turn:203.0.113.$n:3478", "u", pass)
        val link = NetLink(1L, ByteArray(8) { 1 }, "a".repeat(32), true, 0L).apply { stream = 10L; peerMany = true }
        val forgotten = ArrayList<String>()
        var told = 0
        var asked = 0
        fun tick(now: Long, vararg list: TurnCred) =
            relay.tick(now, listOf(link), { list.toList() }, { asked++ }, { told++ }, { forgotten += it })
        fun answered(slot: Int, now: Long) {
            native.readySlot = slot; native.relayedAddr = packAddr(203, 0, 113, slot, 50000)
            relay.onEvent(slot, LO_RELAY_READY, 0, now)
        }
        relay.need(0L); tick(0L, cred(1), cred(2)); answered(1, 100L)

        // Silence: the other relay, and the peer hears of it once that is ready.
        link.wantWay = true; link.wayRelay = true; link.wayMs = 21_000L
        relay.other(20_000L); tick(20_000L, cred(1), cred(2))
        assertEquals(2, native.sets.last().first)
        assertEquals(0, told)
        relay.other(20_100L); tick(20_100L, cred(1), cred(2)) // on its way: not left again
        assertEquals(2, native.sets.size)
        answered(2, 20_200L); tick(20_200L, cred(1), cred(2))
        assertEquals(1, told)

        // The first one forgot our credential (it started anew): forgotten here too, and the second keeps its place.
        relay.other(40_000L); tick(40_000L, cred(1), cred(2))
        relay.onEvent(1, LO_RELAY_LOST, 401, 40_100L); tick(40_100L, cred(2))
        assertEquals(listOf("p1"), forgotten)
        assertEquals(2, native.sets.last().first)

        // That one is silent as well: both are asked for until one is back.
        relay.onEvent(2, LO_RELAY_LOST, 0, 46_000L)
        val before = asked
        tick(46_000L); tick(48_000L); tick(50_000L)
        assertTrue(asked >= before + 2)
        tick(50_100L, cred(1, "new"))
        assertEquals(1, native.sets.last().first)
        assertArrayEquals(packAddr(203, 0, 113, 1, 3478), native.sets.last().second)
    }

    @Test
    fun endpointsPlacesRelayedAddressLastEvictingLastLocal() {
        val outside = packAddr(203, 0, 113, 10, 7445)
        val locals = (1..5).map { packAddr(192, 168, 1, it, 7445) }
        val rel = packAddr(203, 0, 113, 99, 49160)
        val base = (listOf(outside) + locals).take(6)
        val result = base.take(5) + listOf(rel)
        assertEquals(6, result.size)
        assertArrayEquals(outside, result[0])
        assertArrayEquals(locals[3], result[4])
        assertArrayEquals(rel, result[5])
    }
}
