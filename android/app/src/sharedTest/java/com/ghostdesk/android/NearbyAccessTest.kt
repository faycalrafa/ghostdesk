package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyAccess
import com.ghostdesk.android.nearby.NearbyAccessState
import com.ghostdesk.android.nearby.NearbyAccesses
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyOffer
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.applyNearbyGrant
import com.ghostdesk.android.nearby.nearbyAccept
import com.ghostdesk.android.nearby.nearbyAccessUrlOk
import com.ghostdesk.android.nearby.parseNearbyGrant
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.requestAccess
import com.ghostdesk.android.nearby.sendUnpair
import com.ghostdesk.android.nearby.writeFrame
import java.net.ServerSocket
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

/** Asking to control a computer, the messages that carry a username, and unpairing. */
class NearbyAccessTest : NearbyPairingPeers() {
    private val token = "0a".repeat(32)

    /** Answers one request with [answer] and returns what came of it, with what was asked. */
    private fun ask(answer: String?, ticket: NearbyTicket = NearbyTicket(), waits: NearbyWaits = NearbyWaits()): Pair<NearbyAccess, String> {
        val computer = testIdentity()
        ServerSocket(0, 5, here).use { server ->
            val asked = background {
                val link = nearbyAccept(server.accept(), computer)
                val text = readFrame(link.input)
                answer?.let { writeFrame(link.output, it) }
                if (answer == null) Thread.sleep(3_000)
                link.finish(500)
                text
            }
            val device = NearbyDevice(computer.id, "PC", "desktop", here, server.localPort)
            val access = requestAccess(NearbyAccess("1", device), { null }, testIdentity(), "Phone", "karim", ticket, waits = waits)
            return access to asked.soon()
        }
    }

    @Test
    fun aPermissionGivesTheAddressOfTheConnectionAndTheToken() {
        val (access, asked) = ask("""{"type":"access","port":7443,"token":"$token","url":"https://pc.tail.ts.net"}""")
        assertEquals("""{"v":1,"type":"connect","name":"Phone","device":"phone","user":"karim"}""", asked)
        assertEquals(
            Triple(NearbyAccessState.GRANTED, "http://127.0.0.1:7443", token), Triple(access.state, access.url, access.token)
        )
        assertFalse("never in a log", token in access.toString())
        assertEquals("https://pc.tail.ts.net", ask("""{"type":"access","url":"https://pc.tail.ts.net"}""").first.url)
    }

    @Test
    fun tailscaleGrantFallsBackToPortAndTokenWithoutUrl() {
        val tailnetAddr = java.net.InetAddress.getByName("100.64.0.10")
        val route = NearbyRoute(tailnetAddr, 7445, tailnet = true)
        val device = NearbyDevice(testIdentity().id, "PC", "desktop", listOf(route))
        val fallback = applyNearbyGrant(NearbyAccess("1", device), route, """{"type":"access","port":7443,"token":"$token"}""")!!
        assertEquals(
            Triple(NearbyAccessState.GRANTED, "http://100.64.0.10:7443", token),
            Triple(fallback.state, fallback.url, fallback.token)
        )
        val serve = applyNearbyGrant(
            NearbyAccess("2", device), route, """{"type":"access","port":7443,"token":"$token","url":"https://pc.tail.ts.net"}"""
        )!!
        assertEquals(
            Triple(NearbyAccessState.GRANTED, "https://pc.tail.ts.net", ""),
            Triple(serve.state, serve.url, serve.token)
        )
    }

    @Test
    fun refusedBrokenOffOrTooLate() {
        fun outcome(answer: String?) = ask(answer).first.let { it.state to it.reason }
        for (reason in listOf("declined", "timeout", "busy", "limit", "hidden", "unavailable", "invalid")) {
            assertEquals(NearbyAccessState.REFUSED to reason, outcome("""{"type":"refuse","reason":"$reason"}"""))
        }
        for (bad in listOf("{}", """{"type":"refuse"}""", """{"type":"access","port":1}""", "nonsense")) {
            assertEquals(bad, NearbyAccessState.FAILED to "invalid", outcome(bad))
        }
        val (late, _) = ask(null, waits = NearbyWaits(reply = 500))
        assertEquals(NearbyAccessState.FAILED to "timeout", late.state to late.reason)
        val ticket = NearbyTicket()
        background { Thread.sleep(500); ticket.cancel() }
        val (cancelled, _) = ask(null, ticket)
        assertEquals("cancelled", cancelled.reason)
    }

    @Test
    fun onlyAnAddressThatTailscaleServesIsOpened() {
        for (good in listOf("https://pc.tail-1.ts.net", "https://pc.ts.net:8443")) assertTrue(good, nearbyAccessUrlOk(good))
        for (bad in listOf(
            "http://pc.ts.net", "https://pc.example.com", "https://user@pc.ts.net", "https://pc.ts.net/x", "https://pc.ts.net/",
            "https://evil.ts.net.example", "https://.ts.net", "https://a..ts.net", "https://pc.ts.net:0", "https://pc.ts.net:65536",
            "https://pc.ts.net:", "https://ts.net"
        )) assertFalse(bad, nearbyAccessUrlOk(bad))
        for (bad in listOf(
            """{"type":"access"}""", """{"type":"access","port":0,"token":"$token"}""", """{"type":"access","port":1,"token":"x"}""",
            """{"type":"access","token":"$token","url":"https://pc.ts.net"}""", """{"type":"access","url":"http://pc.ts.net"}""",
            """{"type":"other","url":"https://pc.ts.net"}"""
        )) assertThrows(bad, NearbyException::class.java) { parseNearbyGrant(bad) }
    }

    @Test
    fun onlyComputersAreAskedAndOnlySoMany() {
        val accesses = NearbyAccesses()
        assertNull(accesses.add(NearbyDevice("a", "Phone", "phone", here, 1)))
        val computer = NearbyDevice("b", "PC", "desktop", here, 1)
        repeat(8) { assertTrue(accesses.add(computer) != null) }
        assertNull(accesses.add(computer))
        accesses.end(accesses.list.value.last().copy(state = NearbyAccessState.REFUSED))
        assertTrue(accesses.add(computer) != null)
        assertEquals(8, accesses.list.value.size)
    }

    @Test
    fun aUsernameThatIsNoneNeverSpoilsAMessage() {
        val long = "é".repeat(31) + "x" // 63 bytes
        fun offer(user: String) = NearbyOffer.parse("""{"v":1,"type":"offer","name":"X","device":"phone","files":[{"name":"a","size":1}]$user}""")
        assertEquals("", offer("").user)
        assertEquals(long, offer(""","user":"$long"""").user)
        for (bad in listOf("5", "null", "\"x\"", "\"${long}x\"", "\"a\\nb\"", "[]")) assertEquals(bad, "", offer(""","user":$bad""").user)
        val hello = NearbyHello("A", "phone", 7445, "karim")
        assertEquals(hello, NearbyHello.parse(hello.encode()))
        assertFalse("user" in NearbyHello(user = "karim").encode())
    }

    @Test
    fun anUnpairedDeviceIsForgotten() {
        val a = peer("A").join()
        val b = peer("B").join()
        assertEquals(paired to paired, pair(a, b))
        sendUnpair(b.device(), { null }, a.identity)
        assertEquals(listOf(a.identity.id), b.unpaired)
        assertTrue(b.paired().isEmpty())
        assertFalse("not marked as removed", b.trust.removed(a.identity.id))
    }
}
