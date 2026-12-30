package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyAuto
import com.ghostdesk.android.nearby.NearbyCandidate
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyStep
import com.ghostdesk.android.nearby.nearbyAccept
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.writeFrame
import java.net.ServerSocket
import java.util.concurrent.atomic.AtomicInteger
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** The devices of one account pair by themselves. The rules are those of test_nearby_auto.c. */
class NearbyAutoTest : NearbyPairingPeers() {
    private fun candidate(id: String, seen: Long?) = NearbyCandidate(id).apply { this.seen = seen }

    @Test
    fun whoAsksAndWhen() {
        val b = candidate("b", 1_000)
        assertEquals("the smaller id at once", "b", NearbyAuto.next(listOf(b), "a", 1_000))
        assertNull(NearbyAuto.next(listOf(b), "c", 15_999))
        assertEquals("b", NearbyAuto.next(listOf(b), "c", 16_000))
        assertNull("absent", NearbyAuto.next(listOf(candidate("b", null)), "a", 1_000))
    }

    @Test
    fun howAnAttemptEndedSaysWhenToTryAgain() {
        fun after(reason: String, proof: Boolean = false, times: Int = 1): NearbyCandidate =
            candidate("b", 0).also { c -> repeat(times) { c.result(reason, proof, 100) } }
        assertEquals(5_100, after("busy").notBefore)
        assertEquals(5_100, after("cancelled").notBefore)
        for (reason in listOf("unreachable", "connection", "timeout", "hidden")) assertEquals(60_100, after(reason).notBefore)
        assertEquals(240_100, after("hidden", times = 3).notBefore)
        assertEquals("15 minutes at most", 900_100, after("hidden", times = 9).notBefore)
        for (reason in listOf("passkey", "nopasskey", "identity", "version")) assertTrue(reason, after(reason).stopped)
        assertTrue("anything once the proof left", after("connection", proof = true).stopped)
        assertTrue(after("passkey").mismatch)
        assertFalse(after("nopasskey").mismatch)
        assertFalse(after("", proof = true).stopped)
    }

    @Test
    fun pairsWithoutACall() {
        val (low, high) = listOf(testIdentity(), testIdentity()).sortedBy { it.id }
        val a = peer("A", low).join()
        val b = peer("B", high).join()
        assertTrue("B waits", b.look(a))
        assertTrue(b.seen.isEmpty())
        a.look(b)
        assertEquals(paired to paired, a.ended() to b.ended())
        assertFalse("nothing left", a.look(b))
    }

    @Test
    fun theLargerIdAsksAfterAWhile() {
        val (low, high) = listOf(testIdentity(), testIdentity()).sortedBy { it.id }
        val a = peer("A", high).join()
        val b = peer("B", low).join()
        a.look(b)
        assertNull(a.last())
        ahead += 15_000
        a.look(b)
        assertEquals(paired, a.ended())
    }

    @Test
    fun noAccountOrAnotherUsernameMeansNoAttempt() {
        val a = peer("A")
        val b = peer("B").join()
        assertFalse(a.look(b))
        a.join("mum")
        assertFalse(a.look(b))
        assertNull(a.last())
    }

    @Test
    fun anotherPasskeyIsTriedOnce() {
        val (low, high) = listOf(testIdentity(), testIdentity()).sortedBy { it.id }
        val a = peer("A", low).join()
        val b = peer("B", high).join(passkey = "another horse")
        a.look(b)
        assertEquals(failed("passkey"), a.ended())
        assertTrue(a.pairer.mismatched(b.identity.id))
        a.forget()
        ahead += 24 * 60 * 60_000L
        assertFalse(a.look(b))
        assertNull(a.last())
        a.join(passkey = "a third horse")
        assertFalse("forgotten", a.pairer.mismatched(b.identity.id))
        assertTrue(a.look(b))
    }

    /** One that knows no passkey gets one guess at ours from the one proof, and it counts. */
    @Test
    fun aFalseDeviceGetsOneProofAndFivePauseBothDirections() {
        val a = peer("A").join()
        val proofs = AtomicInteger()
        fun fake(drop: Boolean) {
            val other = testIdentity()
            ServerSocket(0, 5, here).use { server ->
                background {
                    val link = nearbyAccept(server.accept(), other)
                    readFrame(link.input)
                    writeFrame(link.output, NearbyStep(NearbyStep.Kind.CHALLENGE, salt = ByteArray(16), b = ByteArray(384) { 9 }).encode())
                    readFrame(link.input)
                    proofs.incrementAndGet()
                    if (!drop) writeFrame(link.output, NearbyStep(NearbyStep.Kind.PAIRED, ByteArray(32)).encode())
                    link.finish(200)
                }
                val device = NearbyDevice(other.id, "X", "desktop", here, server.localPort).copy(user = "karim")
                a.forget()
                a.pairer.autoStep(listOf(device))
                // It waits its turn when its id is the larger one. Once it pairs, the clock must not jump: its limits run on it too.
                if (a.last() == null) {
                    ahead += 15_000
                    a.pairer.autoStep(listOf(device))
                }
                a.ended()
                a.forget()
                ahead += 15_000
                assertFalse("not again", a.pairer.autoStep(listOf(device)))
            }
        }
        repeat(5) { fake(drop = it % 2 == 0) }
        assertEquals(5, proofs.get())
        for (i in 0 until 1000) if (a.pauses.get() == 0) Thread.sleep(5) // it is told just after the end is shown
        assertEquals("told once", 1, a.pauses.get())
        val b = peer("B").join()
        assertEquals("Several devices tried a wrong passkey. Automatic pairing is paused.", a.pairer.start(b.device()))
        b.forget()
        assertNull(b.pairer.start(a.device()))
        assertEquals("asked during the pause", failed("limit"), b.ended())
    }

    @Test
    fun threeDevices() {
        val all = listOf(testIdentity(), testIdentity(), testIdentity()).sortedBy { it.id }
            .mapIndexed { i, id -> peer("P$i", id).join() }
        for (peer in all) {
            val others = all.filter { it !== peer }
            while (peer.look(*others.toTypedArray())) {
                Thread.sleep(50)
                // The limits of a connection run on this clock too: it may only jump while nobody pairs, however slow the device.
                if (all.all { it.last()?.finished != false }) ahead += 1_000
            }
        }
        for (peer in all) assertEquals(2, peer.paired().size)
    }

    @Test
    fun aRemovedDeviceStaysAwayUntilItIsPairedAgain() {
        val (low, high) = listOf(testIdentity(), testIdentity()).sortedBy { it.id }
        val a = peer("A", low).join()
        val b = peer("B", high).join()
        assertEquals(paired to paired, pair(a, b))
        assertTrue(a.trust.block(b.identity.id))
        assertFalse(a.look(b))
        assertEquals("and it cannot pair from there", failed("hidden"), pair(b, a).first)
        a.forget(); b.forget()
        assertNull(a.pairer.pairAgain(b.device()))
        assertEquals(paired to paired, a.ended() to b.ended())
        assertTrue(a.trust.removedDevices.value.isEmpty())
    }

    @Test
    fun aNewAccountEndsEveryPairing() {
        val a = peer("A").join()
        val b = peer("B").join()
        assertEquals(paired to paired, pair(a, b))
        a.join("mum", "another horse")
        assertTrue(a.paired().isEmpty())
        assertTrue(a.pairer.setAccount(null))
        assertEquals("", a.pairer.user())
    }
}
