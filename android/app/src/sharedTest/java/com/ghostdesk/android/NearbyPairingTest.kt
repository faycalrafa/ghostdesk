package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyLink
import com.ghostdesk.android.nearby.NearbyPairAsk
import com.ghostdesk.android.nearby.NearbyPairState
import com.ghostdesk.android.nearby.NearbyReply
import com.ghostdesk.android.nearby.NearbyStep
import com.ghostdesk.android.nearby.nearbyAccept
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.writeFrame
import java.net.ServerSocket
import java.net.Socket
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Pairing between two devices, and with hostile and old ones. */
class NearbyPairingTest : NearbyPairingPeers() {
    @Test
    fun byTheAccountWithoutAnyQuestion() {
        val a = peer("A").join()
        val b = peer("B").join("Karim") // the case of ASCII letters does not matter
        assertEquals(paired to paired, pair(a, b))
        assertEquals(listOf(b.identity.id), a.paired())
        assertEquals(listOf(a.identity.id), b.paired())
        assertEquals("Karim" to "karim", a.trust.devices.value.single().user to b.trust.devices.value.single().user)
        assertEquals("phone", b.trust.devices.value.single().type)
        assertEquals(listOf(false, true), listOf(a.last()!!.incoming, b.last()!!.incoming))
    }

    @Test
    fun anotherPasskeyOrNoAccount() {
        val a = peer("A")
        val b = peer("B")
        assertEquals("Set a username and passkey first.", a.pairer.start(b.device()))
        a.join()
        a.forget()
        assertNull(a.pairer.start(b.device()))
        assertEquals(failed("nopasskey"), a.ended())
        b.join(passkey = "another horse")
        assertEquals(failed("passkey") to null, pair(a, b))
        assertNull("nothing is shown", b.last())
        assertTrue(a.paired().isEmpty() && b.paired().isEmpty())
    }

    @Test
    fun theSameSecretProvesTheSameUsername() {
        val a = peer("A").join()
        val b = peer("B").join()
        a.forget(); b.forget()
        assertNull(a.pairer.start(b.device().copy(user = "somebody else")))
        assertEquals(paired to paired, a.ended() to b.ended())
        assertEquals("karim", a.trust.devices.value.single().user)
    }

    /** A device that answers with a number that would make the secret 0, or without knowing the verifier. */
    @Test
    fun aDeviceThatDoesNotKnowThePasskeyIsNotStored() {
        val a = peer("A").join()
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
                a.pairer.start(NearbyDevice(other.id, "X", "desktop", here, fake.localPort))
                assertEquals(failed(reason), a.ended())
            }
        }
        assertTrue(a.paired().isEmpty())
    }

    /* ---- hostile and old devices ---- */

    private fun asStranger(b: Peer, key: NearbyIdentity = testIdentity(), block: (NearbyLink, String) -> Unit) {
        val link = nearbyConnect(here, b.listener.localPort, b.identity.id, key)
        block(link, key.id)
        link.abort()
    }

    private fun NearbyLink.reason() = NearbyReply.parse(readFrame(input)).reason

    @Test
    fun theMethodsOfTheLastVersionAreRefused() {
        val b = peer("B").join()
        asStranger(b) { link, _ ->
            writeFrame(link.output, """{"v":1,"type":"pair","name":"X","device":"phone","method":"compare","commit":"${"00".repeat(32)}"}""")
            assertEquals("hidden", link.reason())
        }
        asStranger(b) { link, _ ->
            writeFrame(link.output, """{"v":1,"type":"pair","name":"X"}""")
            assertEquals("invalid", link.reason())
        }
        assertTrue(b.paired().isEmpty())
    }

    @Test
    fun oneAtATimeAndOnlyOneOfTheStepsInItsPlace() {
        val b = peer("B").join()
        asStranger(b) { link, _ ->
            writeFrame(link.output, NearbyPairAsk("X", "phone", ByteArray(384) { 9 }, "karim").encode())
            assertEquals(NearbyStep.Kind.CHALLENGE, NearbyStep.parse(readFrame(link.input)).kind)
            writeFrame(link.output, NearbyStep(NearbyStep.Kind.PAIRED, ByteArray(32)).encode())
            assertEquals("invalid", link.reason())
        }
        assertTrue(b.paired().isEmpty())
    }

    @Test
    fun lostConnectionsAndOldVersions() {
        val a = peer("A").join()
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
                a.pairer.start(NearbyDevice(old.id, "Old", "desktop", here, fake.localPort))
                assertEquals(failed(reason), a.ended())
            }
        }
        a.forget()
        a.pairer.start(NearbyDevice(old.id, "Old", "desktop", here, 1))
        assertEquals(failed("unreachable"), a.ended())
        val b = peer("B").join()
        a.forget()
        a.pairer.start(b.device().copy(id = old.id))
        assertEquals(failed("identity"), a.ended())
    }

    @Test
    fun bothAskAtOnce() {
        val (low, high) = listOf(testIdentity(), testIdentity()).sortedBy { it.id }
        val a = peer("A", low).join()
        val b = peer("B", high).join()
        // B's request arrives first and is turned away, as A has started its own.
        val gate = ServerSocket(0, 5, here)
        assertNull(a.pairer.start(b.device(gate.localPort)))
        val waiting = gate.accept() // A is connecting
        assertNull(b.pairer.start(a.device()))
        assertEquals("Another pairing is running. Try again when it ends.", b.pairer.start(a.device()))
        val own = b.wait(NearbyPairState.CONNECTING).id
        Thread.sleep(500)
        background { relay(waiting, b.listener.localPort) }
        assertEquals(paired to paired, a.ended() to b.ended())
        assertEquals("the owner of B still sees one pairing", own, b.last()!!.id)
        gate.close()
    }

    private fun relay(from: Socket, port: Int) {
        val to = Socket(here, port)
        background { from.getInputStream().copyTo(to.getOutputStream()) }
        to.getInputStream().copyTo(from.getOutputStream())
    }

    @Test
    fun aBlockedAddressGetsNoMoreGuesses() {
        val a = peer("A").join(passkey = "another horse")
        val b = peer("B").join()
        repeat(3) { assertEquals(failed("passkey"), pair(a, b).first) }
        a.forget()
        a.pairer.start(b.device())
        assertEquals(failed("limit"), a.ended())
        b.guard = NearbyGuard()
        assertEquals(failed("passkey"), pair(a, b).first)
    }
}
