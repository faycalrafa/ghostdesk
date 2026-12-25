package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyLink
import com.ghostdesk.android.nearby.NearbyPairAsk
import com.ghostdesk.android.nearby.NearbyPairState
import com.ghostdesk.android.nearby.NearbyReply
import com.ghostdesk.android.nearby.NearbyStep
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.nearbyAccept
import com.ghostdesk.android.nearby.nearbyCommit
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.nearbyNumber
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.writeFrame
import java.net.ServerSocket
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Pairing between two devices, and with hostile and old ones. */
class NearbyPairingTest : NearbyPairingPeers() {
    @Test
    fun byNumber() {
        val a = peer("A")
        val b = peer("B")
        val (asker, asked) = compare(a, b)
        assertTrue(asker.number, Regex("\\d{3} \\d{3}").matches(asker.number))
        assertEquals(asker.number, asked.number)
        assertEquals(listOf(false, true), listOf(asker.incoming, asked.incoming))
        assertEquals("B" to a.identity.id, asker.name to asked.peerId)
        assertFalse("another pairing", a.pairer.answer(asked.id, true))
        assertTrue(a.pairer.answer(asker.id, true))
        a.wait(NearbyPairState.CONFIRMED)
        assertFalse("answered", a.pairer.answer(asker.id, true))
        Thread.sleep(300)
        assertTrue("one side is not enough", a.trust.devices.value.isEmpty() && b.trust.devices.value.isEmpty())
        assertTrue(b.pairer.answer(asked.id, true))
        assertEquals(paired to paired, a.ended() to b.ended())
        assertEquals(listOf(b.identity.id to "B"), a.trust.devices.value.map { it.id to it.name })
        assertEquals(listOf(a.identity.id to "A"), b.trust.devices.value.map { it.id to it.name })
        assertEquals("phone", b.trust.devices.value.single().type)
    }

    @Test
    fun byNumberRefusedCancelledOrTooLate() {
        val b = peer("B", waits = NearbyWaits(answer = 1_000, step = 400))
        val a = peer("A", waits = NearbyWaits(answer = 1_000, step = 400))
        compare(a, b).let { b.pairer.answer(it.second.id, false) }
        assertEquals(failed("declined") to failed("declined"), a.ended() to b.ended())
        compare(a, b).let { (first, _) -> a.pairer.cancel { it.id == first.id } }
        assertEquals(failed("cancelled") to failed("declined"), a.ended() to b.ended())
        b.guard = NearbyGuard()
        compare(a, b).let { a.pairer.answer(it.first.id, true) }
        assertEquals("one-sided", failed("timeout") to failed("timeout"), a.ended() to b.ended())
        assertFalse("too late", b.pairer.answer(b.last()!!.id, true))
        assertTrue(a.trust.devices.value.isEmpty() && b.trust.devices.value.isEmpty())
        repeat(2) { b.guard.strike(here, now()) }
        a.forget(); b.forget(); a.pairer.start(b.device(), null)
        assertEquals("three refusals block the address", failed("limit"), a.ended())
        assertNull("nothing is shown", b.last())
    }

    @Test
    fun byPasskey() {
        val a = peer("A")
        val b = peer("B")
        fun attempt(passkey: String): Pair<NearbyPairState, String> {
            a.forget(); b.forget()
            assertNull(a.pairer.start(b.device(), passkey))
            return a.ended()
        }
        assertEquals("A passkey needs 6 to 64 characters.", a.pairer.start(b.device(), "short"))
        assertEquals(failed("nopasskey"), attempt(secret))
        assertTrue(b.trust.setPasskey(secret))
        assertEquals(failed("passkey"), attempt("wrong horse"))
        assertNull("nothing is shown", b.last())
        assertEquals(paired, attempt(secret))
        assertEquals(paired, b.ended())
        assertTrue(b.last()!!.incoming && b.last()!!.number.isEmpty())
        assertTrue(a.pairer.trusts(b.identity.id) && b.pairer.trusts(a.identity.id))

        // Whoever breaks off after the challenge had a guess as well.
        repeat(4) {
            b.guard = NearbyGuard() // as if from another address
            val link = nearbyConnect(here, b.listener.localPort, b.identity.id, testIdentity())
            writeFrame(link.output, NearbyPairAsk("X", "phone", a = ByteArray(384) { 9 }).encode())
            assertEquals(NearbyStep.Kind.CHALLENGE, NearbyStep.parse(readFrame(link.input)).kind)
            link.abort()
        }
        Thread.sleep(500)
        b.guard = NearbyGuard()
        assertEquals("the right one, but during the pause", failed("limit"), attempt(secret))
        ahead += 10 * 60_000L
        assertEquals(paired, attempt(secret))
    }

    /** A device that answers with a number that would make the secret 0, or without knowing the verifier. */
    @Test
    fun aDeviceThatDoesNotKnowThePasskeyIsNotStored() {
        val a = peer("A")
        val other = testIdentity()
        for ((b, reason) in listOf(ByteArray(384) to "invalid", ByteArray(384) { 9 } to "passkey")) {
            ServerSocket(0, 5, here).use { fake ->
                background {
                    val link = nearbyAccept(fake.accept(), other)
                    readFrame(link.input)
                    writeFrame(link.output, NearbyStep(NearbyStep.Kind.CHALLENGE, salt = ByteArray(16), b = b).encode())
                    readFrame(link.input)
                    writeFrame(link.output, NearbyStep(NearbyStep.Kind.PAIRED, ByteArray(32)).encode())
                    link.finish(1_000)
                }
                a.forget()
                a.pairer.start(NearbyDevice(other.id, "X", "desktop", here, fake.localPort), secret)
                assertEquals(failed(reason), a.ended())
            }
        }
        assertTrue(a.trust.devices.value.isEmpty())
    }

    /* ---- hostile and old devices ---- */

    private fun asStranger(b: Peer, key: NearbyIdentity = testIdentity(), block: (NearbyLink, String) -> Unit) {
        val link = nearbyConnect(here, b.listener.localPort, b.identity.id, key)
        block(link, key.id)
        link.abort()
    }

    private fun NearbyLink.reason() = NearbyReply.parse(readFrame(input)).reason

    @Test
    fun aNonceOtherThanTheCommittedOneIsRefused() {
        val b = peer("B")
        fun tryNumber(expected: String) = asStranger(b) { link, id ->
            writeFrame(link.output, NearbyPairAsk("X", "phone", commit = nearbyCommit(id, b.identity.id, ByteArray(32))).encode())
            val answer = readFrame(link.input)
            if (expected == "limit") return@asStranger assertEquals("limit", NearbyReply.parse(answer).reason)
            assertEquals(NearbyStep.Kind.NONCE, NearbyStep.parse(answer).kind)
            writeFrame(link.output, NearbyStep(NearbyStep.Kind.REVEAL, ByteArray(32) { 1 }).encode())
            assertEquals(expected, link.reason())
        }
        repeat(5) {
            b.guard = NearbyGuard()
            tryNumber("invalid")
        }
        b.guard = NearbyGuard()
        Thread.sleep(200)
        tryNumber("limit") // over all addresses
        assertTrue("nothing was shown", b.seen.isEmpty())
    }

    @Test
    fun aConfirmationMustComeInItsPlace() {
        val b = peer("B")
        asStranger(b) { link, id ->
            val nonce = ByteArray(32) { 5 }
            writeFrame(link.output, NearbyPairAsk("X", "desktop", commit = nearbyCommit(id, b.identity.id, nonce)).encode())
            val theirs = NearbyStep.parse(readFrame(link.input)).hash
            writeFrame(link.output, NearbyStep(NearbyStep.Kind.REVEAL, nonce).encode())
            assertEquals(nearbyNumber(id, b.identity.id, nonce, theirs), b.wait(NearbyPairState.COMPARE).number)
            asStranger(b) { second, _ ->
                writeFrame(second.output, NearbyPairAsk("Y", "phone", commit = ByteArray(32)).encode())
                assertEquals("one at a time", "busy", second.reason())
            }
            repeat(2) { writeFrame(link.output, NearbyStep(NearbyStep.Kind.CONFIRM).encode()) }
            assertEquals("twice", "invalid", link.reason())
        }
        assertEquals(failed("invalid"), b.ended())
        asStranger(b) { link, _ ->
            writeFrame(link.output, """{"v":1,"type":"pair","name":"X"}""")
            assertEquals("invalid", link.reason())
        }
        assertTrue(b.trust.devices.value.isEmpty())
    }

    @Test
    fun lostConnectionsAndOldVersions() {
        val a = peer("A")
        val old = testIdentity()
        ServerSocket(0, 5, here).use { fake ->
            for ((answer, reason) in listOf(NearbyReply.refuse("invalid").encode() to "version", null to "connection", "{}" to "invalid")) {
                background {
                    val link = nearbyAccept(fake.accept(), old)
                    readFrame(link.input)
                    answer?.let { writeFrame(link.output, it) }
                    link.finish(200)
                }
                a.forget()
                a.pairer.start(NearbyDevice(old.id, "Old", "desktop", here, fake.localPort), null)
                assertEquals(failed(reason), a.ended())
            }
        }
        a.forget()
        a.pairer.start(NearbyDevice(old.id, "Old", "desktop", here, 1), null)
        assertEquals(failed("unreachable"), a.ended())
        val b = peer("B")
        a.forget()
        a.pairer.start(b.device().copy(id = old.id), null)
        assertEquals(failed("identity"), a.ended())
    }

    @Test
    fun bothOwnersAskAtOnce() {
        val (low, high) = listOf(testIdentity(), testIdentity()).sortedBy { it.id }
        val a = peer("A", low)
        val b = peer("B", high)
        // B's request arrives first and is turned away, as A has started its own.
        val gate = ServerSocket(0, 5, here)
        assertNull(a.pairer.start(b.device(gate.localPort), null))
        val waiting = gate.accept() // A is connecting
        assertNull(b.pairer.start(a.device(), null))
        assertEquals("Another pairing is running. Try again when it ends.", b.pairer.start(a.device(), null))
        val own = b.wait(NearbyPairState.CONNECTING).id
        Thread.sleep(500)
        background { nearbyRelay(waiting, b.listener.localPort) }
        val here = a.wait(NearbyPairState.COMPARE)
        val there = b.wait(NearbyPairState.COMPARE)
        assertEquals(here.number, there.number)
        assertEquals("the owner of B still sees one pairing", own, there.id)
        assertFalse(there.incoming)
        assertTrue(a.pairer.answer(here.id, true) && b.pairer.answer(own, true))
        assertEquals(paired to paired, a.ended() to b.ended())
        assertFalse(b.seen.any { it.state == NearbyPairState.FAILED })
        gate.close()
    }

    private fun nearbyRelay(from: java.net.Socket, port: Int) {
        val to = java.net.Socket(here, port)
        background { from.getInputStream().copyTo(to.getOutputStream()) }
        to.getInputStream().copyTo(from.getOutputStream())
    }
}
