package com.ghostdesk.android

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.NearbyAccount
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyPairState
import com.ghostdesk.android.nearby.NearbyPairer
import com.ghostdesk.android.nearby.NearbyPairing
import com.ghostdesk.android.nearby.NearbyTrust
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.reach
import com.ghostdesk.android.nearby.receiveFiles
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.nio.file.Files
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.atomic.AtomicInteger
import org.junit.After
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue

/** Deriving an account takes seconds on a phone, so each is made once, also when two devices ask at the same time. */
private val accounts = ConcurrentHashMap<Pair<String, String>, NearbyAccount>()

internal fun testAccount(user: String, passkey: String) =
    accounts.computeIfAbsent(user to passkey) { NearbyAccount.make(user, passkey)!! }

/** Two or more devices that all run this code, over real connections. */
abstract class NearbyPairingPeers {
    protected val here = InetAddress.getByName("127.0.0.1")
    protected val folder: File = Files.createTempDirectory("nearby-pairing").toFile()
    protected val secret = "correct horse é"

    protected inner class Peer(val name: String, val identity: NearbyIdentity = testIdentity(), waits: NearbyWaits = NearbyWaits()) {
        val listener = ServerSocket(0, 50, here)
        val trust = NearbyTrust(File(folder, identity.id))
        val seen = CopyOnWriteArrayList<NearbyPairing>()
        val store = MemoryStore()
        val pauses = AtomicInteger()
        val unpaired = CopyOnWriteArrayList<String>()

        @Volatile
        var who = NearbyWho.EVERYONE

        /** What the pairer reads; a test may change [who] at the moment it is read. */
        @Volatile
        var whoSource: () -> NearbyWho = { who }

        @Volatile
        var events = Recorder { it.answer(false) }
        var guard = NearbyGuard()

        /** Whose address the next connection has. */
        @Volatile
        var from: () -> InetAddress = { here }
        val pairer = NearbyPairer(
            { identity }, trust, { whoSource() }, { name }, { device, ticket -> reach(device, { null }, identity, ticket, ::now, waits) }, ::now, waits,
            onPause = { pauses.incrementAndGet() }, onUnpaired = { unpaired += it }
        ) { seen += it }

        init {
            background {
                while (true) {
                    val socket = listener.accept()
                    // Every device here has the same address.
                    val visit = guard.enter(from(), drop = { socket.close() })
                    if (visit == null) socket.close()
                    else background {
                        visit.use {
                            receiveFiles(socket, it, identity, { true }, store, events, ::now, waits, name = { name }, pairing = pairer)
                        }
                    }
                }
            }
        }

        fun device(port: Int = listener.localPort) =
            NearbyDevice(identity.id, name, "phone", here, port).copy(user = pairer.user())
        fun join(user: String = "karim", passkey: String = secret) = apply {
            assertTrue(pairer.setAccount(testAccount(user, passkey)))
        }

        /** What the hub does when the list of devices changes. */
        fun look(vararg others: Peer) = pairer.autoStep(others.map { it.device() })
        fun paired() = trust.devices.value.map { it.id }
        fun last() = seen.lastOrNull()
        private fun until(what: String, check: (NearbyPairing) -> Boolean): NearbyPairing {
            val end = System.nanoTime() + 20_000_000_000
            while (last()?.let(check) != true) {
                assertTrue("$name: $what, not $seen", System.nanoTime() < end)
                Thread.sleep(5)
            }
            return last()!!
        }
        fun wait(state: NearbyPairState) = until("$state") { it.state == state }
        fun ended(): Pair<NearbyPairState, String> = until("the end") { it.finished }.let { it.state to it.reason }
        fun forget() = seen.clear()
    }

    /** Milliseconds that every clock here runs ahead. */
    @Volatile
    protected var ahead = 0L
    protected fun now() = System.nanoTime() / 1_000_000 + ahead
    private val peers = mutableListOf<Peer>()
    protected fun peer(name: String, identity: NearbyIdentity = testIdentity(), waits: NearbyWaits = NearbyWaits()) =
        Peer(name, identity, waits).also(peers::add)

    @After
    fun close() {
        peers.forEach { it.listener.close() }
        folder.deleteRecursively()
    }

    protected fun failed(reason: String) = NearbyPairState.FAILED to reason
    protected val paired = NearbyPairState.PAIRED to ""

    /** [a] asks [b]. How it ended for both; the asked side shows only a pairing that reached its end. */
    protected fun pair(a: Peer, b: Peer): Pair<Pair<NearbyPairState, String>, Pair<NearbyPairState, String>?> {
        a.forget(); b.forget()
        assertNull(a.pairer.start(b.device()))
        val mine = a.ended()
        return mine to if (mine == paired) b.ended() else null
    }
}
