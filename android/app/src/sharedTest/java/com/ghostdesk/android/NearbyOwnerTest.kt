package com.ghostdesk.android

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyLink
import com.ghostdesk.android.nearby.NearbyPairAsk
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyReply
import com.ghostdesk.android.nearby.NearbySrp
import com.ghostdesk.android.nearby.NearbyStep
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.writeFrame
import java.net.InetAddress
import java.net.Socket
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** What the owner decides while others are already asking, and what strangers cannot use up. */
class NearbyOwnerTest : NearbyPairingPeers() {
    private fun NearbyLink.reason() = NearbyReply.parse(readFrame(input)).reason

    /** Asks [b] to pair as a stranger, who knows the secret if [right]. [meanwhile] runs before the proof. Returns the answer. */
    private fun guess(b: Peer, right: Boolean, meanwhile: () -> Unit = {}): String? {
        val key = testIdentity()
        val link = nearbyConnect(here, b.listener.localPort, b.identity.id, key)
        val side = NearbySrp()
        writeFrame(link.output, NearbyPairAsk("X", "phone", side.public, "karim").encode())
        val first = readFrame(link.input)
        val c = runCatching { NearbyStep.parse(first) }.getOrNull() ?: return NearbyReply.parse(first).reason.also { link.abort() }
        meanwhile()
        val secretOfAccount = testAccount("karim", secret).secret
        val proof = if (right) side.prove(key.id, b.identity.id, secretOfAccount, c.salt, c.b)!!.m1 else ByteArray(32)
        writeFrame(link.output, NearbyStep(NearbyStep.Kind.PROOF, proof).encode())
        return link.reason().also {
            link.abort()
            assertFalse(b.pairer.trusts(key.id))
        }
    }

    @Test
    fun theLatestDecisionCounts() {
        // Made before any connection is open: on a phone this takes longer than a connection waits.
        testAccount("karim", secret)
        testAccount("karim", "another horse")
        val b = peer("B")
        for ((reason, change) in listOf<Pair<String, () -> Unit>>(
            "passkey" to { b.trust.setAccount(null) }, "passkey" to { b.join("karim", "another horse") },
            "hidden" to { b.who = NearbyWho.PAIRED }, "hidden" to { b.who = NearbyWho.NOBODY }
        )) {
            b.who = NearbyWho.EVERYONE
            b.join()
            assertEquals(reason, guess(b, right = true, change))
        }
        assertTrue("a right one is no failure", b.pauses.get() == 0 && !b.guard.blocked(here, now()))
    }

    @Test
    fun aChangeWhileStoringStillCounts() {
        val b = peer("B").join()
        // The owner chooses at the moment the pairer has just looked: what it stored is undone.
        b.whoSource = {
            val now = b.who
            if (Thread.currentThread().stackTrace.any { it.methodName == "store" }) b.who = NearbyWho.PAIRED
            now
        }
        assertEquals("hidden", guess(b, right = true))
        assertTrue(b.paired().isEmpty())
    }

    @Test
    fun wrongPasskeysAreStrikesAndPauseOnlyFromManyAddresses() {
        val b = peer("B").join()
        repeat(3) { assertEquals("passkey", guess(b, right = false)) }
        assertEquals("this address is blocked", "limit", guess(b, right = true))
        assertEquals("but there is no pause", 0, b.pauses.get())
        repeat(2) {
            b.guard = NearbyGuard()
            assertEquals("passkey", guess(b, right = false))
        }
        b.guard = NearbyGuard()
        repeat(3) { assertEquals("limit", guess(b, right = true)) }
        assertEquals("told once", 1, b.pauses.get())
        b.join()
        assertEquals("a new passkey starts anew", "passkey", guess(b, right = false))
    }

    @Test
    fun silentConnectionsDoNotKeepAPairedDeviceOut() {
        val a = peer("A").join()
        val b = peer("B").join()
        b.trust.add(NearbyPaired(a.identity.id, "A", "phone", 1))
        var host = 0
        b.from = { InetAddress.getByAddress(byteArrayOf(127, 0, 0, (10 + host++ / 3).toByte())) }
        val crowd = List(8) { Socket(here, b.listener.localPort) }
        fun ended(socket: Socket) = runCatching { socket.soTimeout = 5_000; socket.getInputStream().read() }.getOrDefault(-1) == -1
        a.forget()
        a.pairer.start(b.device())
        assertEquals(paired, a.ended())
        assertTrue("the oldest gave way", ended(crowd[0]))
        crowd.forEach { it.close() }
    }

    @Test
    fun whoeverIsBusyKeepsItsPlace() {
        val guard = NearbyGuard()
        val dropped = mutableListOf<Int>()
        fun enter(host: Int) = guard.enter(InetAddress.getByAddress(byteArrayOf(127, 0, 0, host.toByte()))) { dropped += host }
        val visits = (1..8).map { enter(it)!! }
        assertTrue(visits[0].settle() && visits[2].settle())
        assertTrue(enter(9) != null && enter(10) != null)
        assertEquals("the oldest that have said nothing", listOf(2, 4), dropped)
        assertFalse("too late", visits[1].settle())
        visits.drop(4).forEach { assertTrue(it.settle()) }
        val more = List(2) { enter(11)!! }
        assertEquals(listOf(2, 4, 9, 10), dropped)
        more.forEach { assertTrue(it.settle()) }
        assertEquals("all are busy", null, enter(12))
        visits[0].close()
        assertTrue("one address has three at most", enter(11) != null && enter(11) == null)
        assertEquals(4, dropped.size)
    }
}
