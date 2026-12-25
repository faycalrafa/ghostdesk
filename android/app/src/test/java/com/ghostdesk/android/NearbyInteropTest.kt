package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyEvents
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.askHello
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.sendFiles
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assume.assumeTrue
import org.junit.Test

/**
 * Talks to a real Linux host. Skipped unless `.blocks/nearby-e2e.py --android` starts it: that script
 * answers on the Linux side, in the same order as here.
 */
class NearbyInteropTest {
    private val here = InetAddress.getByName("127.0.0.1")

    /** The script gives this address to its loopback interface, as if it were this phone's on Tailscale. */
    private val tailnet = InetAddress.getByName("100.64.0.1")
    private val done = NearbyResult(NearbyState.DONE)
    private val declined = NearbyResult(NearbyState.REFUSED, "declined")
    private val cancelled = NearbyResult(NearbyState.CANCELLED)

    @Test
    fun exchangesFilesWithTheLinuxHost() {
        val folder = System.getenv("GHOSTDESK_NEARBY_INTEROP")
        assumeTrue("started by nearby-e2e.py only", folder != null)
        val (peer, port) = File(folder, "host").readText().trim().split(" ")
        val phone = testIdentity()
        val big = File(folder, "big.bin").readBytes()

        for (hello in listOf(NearbyHello("Zoé's phone", "phone", 7445), NearbyHello())) {
            val answer = askHello("127.0.0.1", port.toInt(), phone, hello) { _, _ -> true }
            assertEquals(peer to "desktop", answer.id to answer.type)
        }

        fun send(ticket: NearbyTicket = NearbyTicket()) = sendFiles(
            here, port.toInt(), peer, phone, "Zoé's phone",
            listOf(source("from phone.bin", big), source("empty", ByteArray(0))), ticket, Recorder()
        )
        assertEquals(done, send())
        assertEquals(declined, send())
        assertEquals("cancelled there", cancelled, send())

        val listener = ServerSocket(0, 5)
        val guard = NearbyGuard({ tailnet })
        fun receive(events: Recorder, store: MemoryStore) = listener.accept().let {
            receiveFiles(it, guard.enter(it.inetAddress)!!, phone, { true }, store, events)
        }
        File(folder, "phone.tmp").apply { writeText("${phone.id} ${listener.localPort}") }.renameTo(File(folder, "phone"))
        val store = MemoryStore()
        val events = Recorder { it.answer(true) }
        assertEquals(done, receive(events, store))
        assertEquals(peer, events.request.soon().first)
        assertEquals(listOf("big.bin", "empty"), store.saved.keys.toList())
        assertArrayEquals(big, store.saved["big.bin"])
        assertEquals(declined, receive(Recorder { it.answer(false) }, store))
        lateinit var ticket: NearbyTicket
        val stopped = MemoryStore().apply { onWrite = { ticket.cancel() } }
        assertEquals(cancelled, receive(Recorder { ticket = it; it.answer(true) }, stopped))
        assertEquals(listOf("big.bin"), stopped.discarded)

        // A hello with the host's key, sent by the script, as the host itself asks only where Tailscale runs.
        File(folder, "ask").createNewFile()
        val heard = CopyOnWriteArrayList<Any>()
        val hellos = object : NearbyEvents {
            override fun onHello(peerId: String, hello: NearbyHello) { heard += peerId to hello }
        }
        listener.accept().let {
            assertEquals(tailnet, it.localAddress)
            receiveFiles(it, guard.enter(it.inetAddress, it.localAddress)!!, phone, { true }, store, hellos, name = { "Zoé's phone" })
        }
        assertEquals(listOf<Any>(peer to NearbyHello("Zoé's phone", "phone", 7445)), heard.toList())
        listener.close()
    }
}
