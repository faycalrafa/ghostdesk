package com.ghostdesk.android

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyLink
import com.ghostdesk.android.nearby.NearbyPairAsk
import com.ghostdesk.android.nearby.NearbyPairState
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyReply
import com.ghostdesk.android.nearby.NearbySrp
import com.ghostdesk.android.nearby.NearbyStep
import com.ghostdesk.android.nearby.nearbyCommit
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

    /** Asks [b] by passkey as a stranger, who knows it if [right]. [meanwhile] runs before the proof. Returns the answer. */
    private fun guess(b: Peer, right: Boolean, meanwhile: () -> Unit = {}): String? {
        val key = testIdentity()
        val link = nearbyConnect(here, b.listener.localPort, b.identity.id, key)
        val side = NearbySrp()
        writeFrame(link.output, NearbyPairAsk("X", "phone", a = side.public).encode())
        val first = readFrame(link.input)
        val c = runCatching { NearbyStep.parse(first) }.getOrNull() ?: return NearbyReply.parse(first).reason.also { link.abort() }
        meanwhile()
        val proof = if (right) side.prove(key.id, b.identity.id, secret, c.salt, c.b)!!.m1 else ByteArray(32)
        writeFrame(link.output, NearbyStep(NearbyStep.Kind.PROOF, proof).encode())
        return link.reason().also {
            link.abort()
            assertFalse(b.pairer.trusts(key.id))
        }
    }

    @Test
    fun theLatestDecisionCountsForAPasskey() {
        val b = peer("B")
        for ((reason, change) in listOf<Pair<String, () -> Unit>>(
            "passkey" to { b.trust.setPasskey(null) }, "passkey" to { b.trust.setPasskey(secret) },
            "hidden" to { b.who = NearbyWho.PAIRED }, "hidden" to { b.who = NearbyWho.NOBODY }
        )) {
            b.who = NearbyWho.EVERYONE
            assertTrue(b.trust.setPasskey(secret))
            assertEquals(reason, guess(b, right = true, change))
        }
        assertTrue("a right one is no failure", b.pauses.get() == 0 && !b.guard.blocked(here, now()))
    }

    @Test
    fun aChangeWhileStoringStillCounts() {
        val b = peer("B")
        assertTrue(b.trust.setPasskey(secret))
        // The owner chooses at the moment the pairer has just looked: what it stored is undone.
        b.whoSource = {
            val now = b.who
            if (Thread.currentThread().stackTrace.any { it.methodName == "store" }) b.who = NearbyWho.PAIRED
            now
        }
        assertEquals("hidden", guess(b, right = true))
        assertTrue(b.trust.devices.value.isEmpty())
    }

    @Test
    fun theLatestDecisionCountsForANumber() {
        val a = peer("A")
        val b = peer("B")
        // Before anything is shown
        val key = testIdentity()
        val link = nearbyConnect(here, b.listener.localPort, b.identity.id, key)
        val nonce = ByteArray(32) { 5 }
        writeFrame(link.output, NearbyPairAsk("X", "phone", commit = nearbyCommit(key.id, b.identity.id, nonce)).encode())
        readFrame(link.input)
        b.who = NearbyWho.PAIRED
        writeFrame(link.output, NearbyStep(NearbyStep.Kind.REVEAL, nonce).encode())
        assertEquals("hidden", link.reason())
        link.abort()
        assertTrue(b.seen.isEmpty())

        for (who in listOf(NearbyWho.PAIRED, NearbyWho.NOBODY)) {
            b.guard = NearbyGuard()
            b.who = NearbyWho.EVERYONE
            compare(a, b).let { a.pairer.answer(it.first.id, true) }
            b.who = who
            b.pairer.cancelUnwelcome()
            assertEquals(failed("declined") to failed("cancelled"), a.ended() to b.ended())
        }
        // Even if nothing ended it: it is not stored.
        b.guard = NearbyGuard()
        b.who = NearbyWho.EVERYONE
        val (_, asked) = compare(a, b)
        b.who = NearbyWho.NOBODY
        b.pairer.answer(asked.id, true)
        a.pairer.answer(a.last()!!.id, true)
        assertEquals(failed("hidden"), b.ended())
        assertTrue(b.trust.devices.value.isEmpty())

        // The owner's own request goes on.
        val (own, theirs) = compare(b, a)
        b.pairer.cancelUnwelcome()
        assertTrue(b.pairer.answer(own.id, true) && a.pairer.answer(theirs.id, true))
        assertEquals(paired to paired, a.ended() to b.ended())
    }

    @Test
    fun wrongPasskeysAreStrikesAndPauseOnlyFromManyAddresses() {
        val b = peer("B")
        assertTrue(b.trust.setPasskey(secret))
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
        assertTrue(b.trust.setPasskey(secret))
        assertEquals("a new passkey starts anew", "passkey", guess(b, right = false))
    }

    @Test
    fun silentConnectionsDoNotKeepAPairedDeviceOut() {
        val a = peer("A")
        val b = peer("B")
        b.trust.add(NearbyPaired(a.identity.id, "A", "phone", 1))
        var host = 0
        b.from = { InetAddress.getByAddress(byteArrayOf(127, 0, 0, (10 + host++ / 3).toByte())) }
        val crowd = List(8) { Socket(here, b.listener.localPort) }
        fun ended(socket: Socket) = runCatching { socket.soTimeout = 5_000; socket.getInputStream().read() }.getOrDefault(-1) == -1
        b.trust.setPasskey(secret)
        a.forget()
        a.pairer.start(b.device(), secret)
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
