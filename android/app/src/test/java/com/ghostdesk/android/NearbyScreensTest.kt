package com.ghostdesk.android

import com.ghostdesk.android.data.MachineRepository
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFile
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
