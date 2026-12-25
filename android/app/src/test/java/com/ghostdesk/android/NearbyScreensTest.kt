package com.ghostdesk.android

import com.ghostdesk.android.data.MachineRepository
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFile
import com.ghostdesk.android.nearby.NearbyPairState
import com.ghostdesk.android.nearby.NearbyPairing
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTailnet
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.nearby.nearbyCodeLine
import com.ghostdesk.android.nearby.nearbyRequestLine
import com.ghostdesk.android.nearby.savedTailnetHosts
import com.ghostdesk.android.ui.hub.shownTransfers
import com.ghostdesk.android.ui.hub.nearbyOf
import com.ghostdesk.android.ui.hub.nearbyWithoutSaved
import com.ghostdesk.android.ui.nearby.nextPairing
import com.ghostdesk.android.ui.nearby.offersPasskey
import com.ghostdesk.android.ui.nearby.removalQuestion
import com.ghostdesk.android.ui.nearby.transferTitle
import java.net.InetAddress
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Test

class NearbyScreensTest {
    private fun device(address: String) = NearbyDevice("0123456789abcdef".repeat(2), "PC", "desktop", InetAddress.getByName(address), 7445)
    private fun saved(url: String) = SavedMachine("m", "PC", url)

    @Test
    fun aSavedComputerIsListedOnce() {
        val devices = listOf(device("192.168.1.20"), device("fd00::20"), device("192.168.1.21"))
        assertEquals(devices, nearbyWithoutSaved(devices, emptyList()))
        assertEquals(devices.drop(1), nearbyWithoutSaved(devices, listOf(saved("http://192.168.1.20:7442"))))
        assertEquals(
            devices.drop(2), nearbyWithoutSaved(devices, listOf(saved("https://192.168.1.20"), saved("http://[fd00:0::20]:7442")))
        )
        assertEquals(devices, nearbyWithoutSaved(devices, listOf(saved("https://pc.example.ts.net"), saved("not a url"), saved("http://192.168.1.2"))))
    }

    private val lan = NearbyRoute(InetAddress.getByName("192.168.1.20"), 7445)
    private fun far(host: String = "") = NearbyRoute(InetAddress.getByName("100.64.0.9"), 7445, tailnet = true, host = host)
    private fun reached(vararg routes: NearbyRoute) = NearbyDevice("0123456789abcdef".repeat(2), "PC", "desktop", routes.toList())

    @Test
    fun aSavedComputerIsKnownByEveryRouteAndByItsHello() {
        fun hidden(device: NearbyDevice, url: String) = nearbyWithoutSaved(listOf(device), listOf(saved(url))).isEmpty()
        val both = reached(lan, far())
        assertEquals("either address", listOf(true, true), listOf("192.168.1.20", "100.64.0.9").map { hidden(both, "http://$it:7442") })
        assertEquals("another address", false, hidden(both, "http://100.64.0.10:7442"))
        val answered = reached(lan, far("pc.tail1.ts.net"))
        assertEquals("the name that was asked", true, hidden(answered, "https://PC.tail1.ts.net.:7442"))
        assertEquals("another name", false, hidden(answered, "https://mum.tail1.ts.net"))
        assertEquals("nobody asked it", false, hidden(both, "https://pc.tail1.ts.net"))
        assertEquals("no host at all", false, hidden(both, "not a url"))
    }

    @Test
    fun tailscaleIsNamedWhenItIsTheOnlyWay() {
        val code = "0123-4567-89AB-CDEF"
        assertEquals(code, nearbyCodeLine(reached(lan)))
        assertEquals(code, nearbyCodeLine(reached(lan, far())))
        assertEquals("$code · Tailscale", nearbyCodeLine(reached(far())))
        val request = NearbyTransfer("1", true, "0123456789abcdef".repeat(2), "PC", listOf(NearbyFile("a", 2_000_000)))
        assertEquals("Code $code · 2.0 MB", nearbyRequestLine(request))
        assertEquals("Code $code · Tailscale · 2.0 MB", nearbyRequestLine(request.copy(overTailnet = true)))
    }

    /** The only test that may take the shared repository, which lasts as long as the process. */
    @Test
    fun aComputerSavedLaterIsAsked() {
        var written = ""
        val store = object : MachineRepository.Store {
            override fun read(): ByteArray? = null
            override fun write(bytes: ByteArray) { written = String(bytes) }
        }
        val repository = MachineRepository.shared { store }
        assertSame(repository, MachineRepository.shared { throw AssertionError("a second one") })

        val worker = ScheduledThreadPoolExecutor(1)
        val asked = LinkedBlockingQueue<String>()
        val own = InetAddress.getByName("100.64.0.1")
        val tailnet = NearbyTailnet(worker, { own }, { savedTailnetHosts(MachineRepository.shared { store }) }, { host, _, _ ->
            asked += host
            throw IllegalStateException("nobody there")
        }) {}
        try {
            worker.submit { tailnet.look() }.get(5, TimeUnit.SECONDS)
            repository.upsert("Home", "http://192.168.1.20:7442", "")
            repository.upsert("PC", "https://pc.tail1.ts.net/", "")
            assertEquals("saved", true, "https://pc.tail1.ts.net" in written)
            worker.submit { tailnet.look() }.get(5, TimeUnit.SECONDS)
            assertEquals("pc.tail1.ts.net", asked.poll(5, TimeUnit.SECONDS))
            assertEquals(null, asked.poll(50, TimeUnit.MILLISECONDS))
        } finally {
            worker.shutdownNow()
        }
    }

    @Test
    fun whichTransfersAreShown() {
        fun transfer(id: String, incoming: Boolean, state: NearbyState?, reason: String = "") =
            NearbyTransfer(id, incoming, "0123456789abcdef".repeat(2), "PC", state = state, reason = reason)
        val all = listOf(
            transfer("request", true, null), transfer("sending", false, null), transfer("a", false, NearbyState.DONE),
            transfer("own refusal", true, NearbyState.REFUSED, "declined"), transfer("b", false, NearbyState.REFUSED, "declined"),
            transfer("c", true, NearbyState.FAILED, "connection"), transfer("d", true, NearbyState.DONE),
            transfer("active", true, NearbyState.ACTIVE)
        )
        assertEquals(listOf("sending", "a", "b", "c", "active"), shownTransfers(all).map { it.id })
    }

    @Test
    fun aSavedComputerNearbyIsFoundForPairing() {
        val devices = listOf(device("192.168.1.20"), device("192.168.1.21"))
        assertSame(devices[1], nearbyOf(saved("http://192.168.1.21:7442"), devices))
        assertNull(nearbyOf(saved("http://192.168.1.22:7442"), devices))
    }

    private val asked = NearbyPairing("1", "0123456789abcdef".repeat(2), "PC", "desktop", true, NearbyPairState.COMPARE, "123 456")

    @Test
    fun aRequestToPairNeverReplacesAnother() {
        val other = asked.copy(id = "2", peerId = "fedcba9876543210".repeat(2), number = "654 321")
        assertSame(asked, nextPairing(null, asked, null, true))
        assertNull("another dialog is open", nextPairing(null, asked, null, false))
        for (state in listOf(NearbyPairState.FAILED, NearbyPairState.PAIRED)) {
            val ended = asked.copy(state = state)
            assertSame("$state", ended, nextPairing(asked, ended, null, false))
            assertSame("$state stays until it is closed", ended, nextPairing(ended, other, null, true))
        }
        val lost = nextPairing(asked, other, null, true)
        assertEquals("its end was missed", asked.copy(state = NearbyPairState.FAILED), lost)
        assertSame(lost, nextPairing(lost, other, null, true))
        assertSame("after it was closed", other, nextPairing(null, other, null, true))
    }

    @Test
    fun whichPairingsOpenTheDialog() {
        for (state in NearbyPairState.entries.filter { it != NearbyPairState.COMPARE }) {
            assertNull("$state", nextPairing(null, asked.copy(state = state), null, true))
        }
        assertNull("started here, shown by its own tap", nextPairing(null, asked.copy(incoming = false), null, true))
        assertNull("given up", nextPairing(null, asked, "1", true))
        assertNull("given up in time", nextPairing(null, asked.copy(state = NearbyPairState.FAILED), "1", true))
        val paired = asked.copy(incoming = false, state = NearbyPairState.PAIRED)
        assertSame("given up too late", paired, nextPairing(null, paired, "1", true))
    }

    @Test
    fun whoeverPairedByPasskeyIsShownOnce() {
        val paired = asked.copy(state = NearbyPairState.PAIRED, number = "")
        assertSame(paired, nextPairing(null, paired, null, true))
        assertNull("another dialog is open", nextPairing(null, paired, null, false))
        assertNull("closed before", nextPairing(null, paired, null, true, closed = "1"))
        assertSame("after another one", paired, nextPairing(null, paired, null, true, closed = "0"))
        val failed = asked.copy(id = "2", state = NearbyPairState.FAILED)
        assertSame("it waits", failed, nextPairing(failed, paired, null, true))
        assertNull("started here", nextPairing(null, paired.copy(incoming = false), null, true))
        assertNull("compared elsewhere", nextPairing(null, asked.copy(state = NearbyPairState.PAIRED), null, true))
        assertEquals("Remove this device? It can pair again with your passkey. Change that too to keep it out.", removalQuestion(true))
        assertEquals("Remove this device?", removalQuestion(false))
    }

    @Test
    fun whenTheirPasskeyIsOffered() {
        val own = asked.copy(incoming = false)
        fun failed(reason: String) = own.copy(state = NearbyPairState.FAILED, reason = reason)
        assertEquals(false, offersPasskey(asked, false))
        assertEquals(true, offersPasskey(own, false))
        assertEquals(true, offersPasskey(own.copy(state = NearbyPairState.CONNECTING), false))
        assertEquals("being checked", false, offersPasskey(own.copy(state = NearbyPairState.CONNECTING), true))
        assertEquals(false, offersPasskey(own.copy(state = NearbyPairState.CONFIRMED), false))
        assertEquals(false, offersPasskey(own.copy(state = NearbyPairState.PAIRED), false))
        assertEquals("typed wrong", true, offersPasskey(failed("passkey"), true))
        for (reason in listOf("nopasskey", "version")) assertEquals(reason, false, offersPasskey(failed(reason), true))
    }

    @Test
    fun titles() {
        val sending = NearbyTransfer("1", false, "", "Li\u202Ena")
        assertEquals("Sending files to Lina", transferTitle(sending))
        val one = sending.copy(files = listOf(NearbyFile("a", 1)), state = NearbyState.DONE)
        assertEquals("Sent 1 file to Lina", transferTitle(one))
        assertEquals("Received 1 file from Lina", transferTitle(one.copy(incoming = true)))
        assertEquals("Files were not sent to Lina", transferTitle(one.copy(state = NearbyState.REFUSED)))
    }
}
