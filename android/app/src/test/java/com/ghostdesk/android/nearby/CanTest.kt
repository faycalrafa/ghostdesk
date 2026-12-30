package com.ghostdesk.android.nearby

import java.net.InetAddress
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class CanTest {
    private val ownAsk = NearbyServiceAsk(
        "a".repeat(32), "Host", "", "desktop", "", NearbyRelation.OWN, false, buildJsonObject {}
    )
    private val friendAsk = ownAsk.copy(relation = NearbyRelation.FRIEND)
    private val strangerAsk = ownAsk.copy(relation = NearbyRelation.STRANGER)

    @Test
    fun ownAndFriendAnsweredStrangerRefused() {
        val svc = CanService({ _, _, _, _, _ -> null }, { true }, { false }, "3.6.0")
        assertTrue(svc.judge(ownAsk) is NearbyVerdict.LetIn)
        assertTrue(svc.judge(friendAsk) is NearbyVerdict.LetIn)
        assertEquals(NearbyVerdict.TurnAway("unpaired"), svc.judge(strangerAsk))
    }

    @Test
    fun controlFalseWithoutHands() {
        val svc = CanService({ _, _, _, _, _ -> null }, { false }, { true }, "3.6.0")
        val v = svc.judge(ownAsk) as NearbyVerdict.LetIn
        assertFalse(v.args["control"]!!.jsonPrimitive.booleanOrNull!!)
        assertFalse(v.args["picture"]!!.jsonPrimitive.booleanOrNull!!)
        assertTrue(v.args["busy"]!!.jsonPrimitive.booleanOrNull!!)
    }

    @Test
    fun cachesForSixtySeconds() {
        var opens = 0
        var now = 1_000L
        val svc = CanService({ _, _, _, _, cb -> opens++; cb(null, "unavailable"); null }, { true }, { false }, "3.6.0") { now }
        val dev = NearbyDevice("b".repeat(32), "PC", "desktop", listOf(NearbyRoute(InetAddress.getByName("192.168.1.2"), 7445, NearbyRouteKind.LAN)))
        svc.look(dev)
        assertEquals(1, opens)
        assertTrue(svc.answerOf(dev.id)?.old == true)
        now += 30_000L
        svc.look(dev)
        assertEquals(1, opens)
        now += 31_000L
        assertNull(svc.answerOf(dev.id))
        svc.look(dev)
        assertEquals(2, opens)
    }

    @Test
    fun waysOfBuildsAllRouteKinds() {
        val via = "c".repeat(32)
        val dev = NearbyDevice(
            "d".repeat(32), "Peer", "desktop",
            listOf(
                NearbyRoute(InetAddress.getByName("192.168.1.10"), 7445, NearbyRouteKind.LAN),
                NearbyRoute(InetAddress.getByName("100.64.0.2"), 7445, NearbyRouteKind.TAILNET),
                NearbyRoute.reach(via = via, through = "RelayPC"),
                NearbyRoute.reach(wan = true),
                NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 128)
            )
        )
        val ways = waysOf(dev, netWay = "198.51.100.9:51234" to 42L)
        assertEquals(5, ways.size)
        assertEquals("192.168.1.10:7445", ways[0].address)
        assertTrue(ways[0].current)
        assertEquals("100.64.0.2:7445", ways[1].address)
        assertEquals("RelayPC", ways[2].through)
        assertTrue(ways[2].code.isNotEmpty())
        assertEquals("198.51.100.9:51234", ways[3].address)
        assertEquals(42L, ways[3].sinceMs)
        assertEquals("", ways[4].address)
    }

    @Test
    fun pruneDropsAbsentDevices() {
        val svc = CanService({ _, _, _, _, cb -> cb(null, "unavailable"); null }, { true }, { false }, "3.6.0")
        val dev = NearbyDevice("e".repeat(32), "Gone", "phone", listOf(NearbyRoute(InetAddress.getByName("10.0.0.2"), 7445, NearbyRouteKind.LAN)))
        svc.look(dev)
        assertTrue(svc.answers.value.containsKey(dev.id))
        svc.prune(emptySet())
        assertFalse(svc.answers.value.containsKey(dev.id))
    }
}
