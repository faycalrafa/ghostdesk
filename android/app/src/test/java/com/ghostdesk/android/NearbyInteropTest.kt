package com.ghostdesk.android

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.NearbyAccess
import com.ghostdesk.android.nearby.NearbyAccessState
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyEvents
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyPairState
import com.ghostdesk.android.nearby.NearbyPairer
import com.ghostdesk.android.nearby.NearbyPairing
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyTrust
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.askHello
import com.ghostdesk.android.nearby.nearbyClock
import com.ghostdesk.android.nearby.reach
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.requestAccess
import com.ghostdesk.android.nearby.sendUnpair
import com.ghostdesk.android.nearby.sendFiles
import java.io.File
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.ServerSocket
import java.net.URL
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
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
        pairing(File(folder), peer, port.toInt(), phone, listener, guard)
        listener.close()
    }

    /** What /api/status answers at [url] with the permission [token]. */
    private fun status(url: String, token: String): Int = (URL("$url/api/status").openConnection() as HttpURLConnection).run {
        setRequestProperty("Cookie", "tr_auth=$token")
        responseCode.also { disconnect() }
    }

    /** One account, asked from both sides, direct files, control and removal; another passkey; then a stranger. */
    private fun pairing(folder: File, peer: String, port: Int, phone: NearbyIdentity, listener: ServerSocket, guard: NearbyGuard) {
        val secret = "correct horse \u0065\u0301" // the script types the accent in one piece
        val trust = NearbyTrust(File(folder, "trust"))
        val seen = CopyOnWriteArrayList<NearbyPairing>()
        val host = NearbyDevice(peer, "PC", "desktop", here, port).copy(user = "karim")
        val pairer = NearbyPairer(
            { phone }, trust, { NearbyWho.EVERYONE }, { "Zoé's phone" },
            { device, ticket -> reach(device, { null }, phone, ticket, ::nearbyClock, NearbyWaits()) }
        ) { seen += it }
        val store = MemoryStore()
        val events = Recorder()
        background {
            while (true) listener.accept().let { receiveFiles(it, guard.enter(it.inetAddress)!!, phone, { true }, store, events, pairing = pairer) }
        }
        fun until(what: String, check: () -> Boolean) {
            val end = System.nanoTime() + 45_000_000_000
            while (!check()) {
                assertTrue("$what: $seen", System.nanoTime() < end)
                Thread.sleep(20)
            }
        }
        fun tell(what: String) = File(folder, what).run { createNewFile() }
        fun told(what: String) = until(what) { File(folder, what).exists() }
        fun join(user: String, passkey: String) = assertTrue(pairer.setAccount(testAccount(user, passkey)))
        fun ask(): Pair<NearbyPairState, String> {
            seen.clear()
            assertEquals(null, pairer.start(host))
            until("the end") { seen.lastOrNull()?.finished == true }
            return seen.last().run { state to reason }
        }
        fun connect() = requestAccess(NearbyAccess("1", host), { null }, phone, "Zoé's phone", pairer.user(), NearbyTicket())
        fun unpair() {
            assertTrue(trust.block(peer))
            sendUnpair(host, { null }, phone)
        }

        join("karim", secret)
        told("account")
        assertEquals(NearbyPairState.PAIRED to "", ask())
        tell("paired 1")
        assertEquals("direct", done, sendFiles(
            here, port, peer, phone, "Other name", listOf(source("direct from phone.txt", ByteArray(9))), NearbyTicket(), Recorder()
        ))
        tell("sent 1")
        until("a direct file") { events.end.isDone }
        assertEquals(done to false, events.end.soon() to events.request.isDone)
        assertEquals(peer, events.direct.soon().first)
        assertEquals(listOf("direct.txt"), store.saved.keys.toList())
        val access = connect()
        assertEquals(NearbyAccessState.GRANTED, access.state)
        assertEquals(200, status(access.url, access.token))
        unpair()
        until("the permission ends") { status(access.url, access.token) == 401 }
        tell("removed 1")

        told("removed there")
        assertTrue(trust.allow(peer))
        tell("allowed")
        until("the host asks") { pairer.trusts(peer) }
        told("paired there")
        unpair()
        tell("removed 2")

        join("karim", "another horse")
        told("go 3")
        assertEquals(NearbyPairState.FAILED to "passkey", ask())
        assertFalse(pairer.trusts(peer))
        tell("wrong")

        join("mum", "$secret 2")
        told("go 4")
        val allowed = connect()
        assertEquals(NearbyAccessState.GRANTED to 200, allowed.state to status(allowed.url, allowed.token))
        val refused = connect()
        assertEquals(NearbyAccessState.REFUSED to "declined", refused.state to refused.reason)
    }
}
