package com.ghostdesk.android

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.askHello
import com.ghostdesk.android.nearby.askHelloIfPaired
import com.ghostdesk.android.nearby.sendFiles
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

/** What being paired means. */
class NearbyPairedTest : NearbyPairingPeers() {
    private fun send(a: Peer, b: Peer): NearbyResult = sendFiles(
        here, b.listener.localPort, b.identity.id, a.identity, "Sent by ${a.name}", listOf(source("a.txt", ByteArray(5))), NearbyTicket(), Recorder()
    )

    private fun trustEachOther(a: Peer, b: Peer) {
        a.trust.add(NearbyPaired(b.identity.id, "Stored B", "phone", 1))
        b.trust.add(NearbyPaired(a.identity.id, "Stored A", "phone", 1))
    }

    @Test
    fun filesFromAPairedDeviceStartAtOnce() {
        val a = peer("A")
        val b = peer("B")
        assertEquals("asked", NearbyResult(NearbyState.REFUSED, "declined"), send(a, b))
        trustEachOther(a, b)
        b.events = Recorder()
        assertEquals(NearbyResult(NearbyState.DONE), send(a, b))
        assertEquals(a.identity.id, b.events.direct.soon().first)
        assertFalse("nobody is asked", b.events.request.isDone)
        assertEquals(listOf("a.txt"), b.store.saved.keys.toList())
        b.events = Recorder()
        repeat(3) { b.guard.strike(here, now()) }
        assertEquals("a blocked address says nothing about a known key", NearbyResult(NearbyState.DONE), send(a, b))
        b.guard = NearbyGuard()
        b.store.free = 1
        assertEquals("space", send(a, b).reason)
        b.store.free = Long.MAX_VALUE
        b.trust.remove(a.identity.id)
        b.events = Recorder { it.answer(false) }
        assertEquals("asked again", "declined", send(a, b).reason)
    }

    @Test
    fun aPairedDeviceKeepsItsStoredName() {
        val a = peer("New name")
        val b = peer("B")
        trustEachOther(a, b)
        val (asker, asked) = compare(a, b)
        assertEquals("Stored B" to "Stored A", asker.name to asked.name)
        a.pairer.answer(asker.id, true); b.pairer.answer(asked.id, true)
        assertEquals(paired to paired, a.ended() to b.ended())
        assertEquals("Stored A", b.trust.devices.value.single().name)
    }

    @Test
    fun pairedDevicesOnly() {
        val a = peer("A")
        val b = peer("B").apply { who = NearbyWho.PAIRED }
        val port = b.listener.localPort
        val me = NearbyHello("A", "phone", 7445)
        assertEquals("hidden", send(a, b).reason)
        a.pairer.start(b.device(), null)
        assertEquals(failed("hidden"), a.ended())
        assertThrows(NearbyException::class.java) { askHello("127.0.0.1", port, a.identity, me) { _, _ -> true } }
        assertTrue(b.seen.isEmpty())
        trustEachOther(a, b)
        assertEquals("B", askHello("127.0.0.1", port, a.identity, me) { _, _ -> true }.name)
        assertEquals(NearbyState.DONE, send(a, b).state)

        fun ask() = askHelloIfPaired("127.0.0.1", port, a.identity, me, a.pairer::trusts) { _, _ -> true }
        assertEquals("both take only paired devices", "B", ask().name)
        a.trust.remove(b.identity.id)
        assertThrows("B hears only a stranger", NearbyException::class.java) { ask() }
        b.who = NearbyWho.NOBODY
        assertEquals("hidden", send(a, b).reason)
    }
}
