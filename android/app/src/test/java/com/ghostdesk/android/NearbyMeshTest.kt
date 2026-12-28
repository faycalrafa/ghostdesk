package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyLanMesh
import com.ghostdesk.android.nearby.NearbyPeerHint
import com.ghostdesk.android.nearby.NearbyPeerIpStore
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.NearbySubnet
import com.ghostdesk.android.nearby.collectPeerHints
import com.ghostdesk.android.nearby.isShareableIpv4
import com.ghostdesk.android.nearby.splitMeshHints
import java.io.IOException
import java.net.InetAddress
import java.nio.file.Files
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.atomic.AtomicReference
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class NearbyMeshTest {
    @Test
    fun helloMeshFieldsRoundTripAndFilterDisallowedIps() {
        assertTrue(isShareableIpv4("192.168.1.51"))
        assertTrue(isShareableIpv4("10.0.0.5"))
        assertTrue(isShareableIpv4("100.96.202.23"))
        assertFalse(isShareableIpv4("127.0.0.1"))
        assertFalse(isShareableIpv4("8.8.8.8"))
        assertFalse(isShareableIpv4("not-an-ip"))

        val hello = NearbyHello(
            name = "Pixel 5",
            device = "phone",
            port = 7445,
            user = "faycal",
            ips = listOf("192.168.1.18", "100.96.202.23", "127.0.0.1", "8.8.8.8", "192.168.1.18"),
            peers = listOf(
                NearbyPeerHint(7445, listOf("192.168.1.8", "100.119.245.75", "1.1.1.1")),
                NearbyPeerHint(0, listOf("192.168.1.9"))
            )
        )
        val encoded = hello.encode()
        val parsed = NearbyHello.parse(encoded)
        assertEquals(listOf("192.168.1.18", "100.96.202.23"), parsed.ips)
        assertEquals(listOf(NearbyPeerHint(7445, listOf("192.168.1.8", "100.119.245.75"))), parsed.peers)

        val (tailnet, lan) = splitMeshHints(7445, parsed)
        assertEquals(listOf("100.96.202.23" to 7445, "100.119.245.75" to 7445), tailnet)
        assertEquals(listOf("192.168.1.18" to 7445, "192.168.1.8" to 7445), lan)
    }

    @Test
    fun backwardCompatibleHelloWithoutMeshFieldsParsesCleanly() {
        val parsed = NearbyHello.parse("""{"type":"hello","name":"Old","device":"desktop"}""", answer = true)
        assertEquals("Old", parsed.name)
        assertTrue(parsed.ips.isEmpty())
        assertTrue(parsed.peers.isEmpty())
    }

    @Test
    fun aDeviceThatLeftIsNotKeptByWhatOthersTell() {
        val worker = Executors.newSingleThreadScheduledExecutor()
        val now = AtomicLong(0)
        val alive = AtomicBoolean(true)
        val asked = AtomicInteger()
        val shown = AtomicReference(emptyList<NearbyDevice>())
        val address = InetAddress.getByName("192.168.1.8")
        val mesh = NearbyLanMesh(worker, { listOf(NearbySubnet(address, 24)) }, { _, port, _ ->
            asked.incrementAndGet()
            if (!alive.get()) throw IOException("gone")
            NearbyDevice("b".repeat(32), "phone", "phone", address, port)
        }, now::get) { shown.set(it) }
        fun soon(what: String, test: () -> Boolean) {
            val end = System.nanoTime() + 5_000_000_000
            while (!test()) assertTrue(what, System.nanoTime() < end).also { Thread.sleep(10) }
        }
        try {
            mesh.browse(true, "a".repeat(32))
            mesh.addHints(listOf("192.168.1.8" to 7000), now = true)
            soon("listed") { shown.get().size == 1 }
            alive.set(false)
            for (round in 2..3) {
                now.addAndGet(60_000)
                mesh.addHints(listOf("192.168.1.8" to 7000)) // another device still tells of it
                worker.submit { mesh.tick() }.get()
                soon("asked again") { asked.get() >= round }
                worker.submit {}.get()
            }
            soon("gone") { shown.get().isEmpty() }
        } finally {
            worker.shutdownNow()
        }
    }

    @Test
    fun collectPeerHintsExcludesRecipientAndBluetoothOnlyRoutes() {
        val devices = listOf(
            NearbyDevice("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "Skip", "phone", InetAddress.getByName("192.168.1.2"), 7445),
            NearbyDevice(
                "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "Keep", "phone",
                listOf(
                    NearbyRoute(InetAddress.getByName("192.168.1.8"), 7445, NearbyRouteKind.LAN),
                    NearbyRoute(InetAddress.getByName("100.119.245.75"), 7445, NearbyRouteKind.TAILNET)
                )
            ),
            NearbyDevice("cccccccccccccccccccccccccccccccc", "BT", "phone", listOf(NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 129)))
        )
        val hints = collectPeerHints(devices, excludeId = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa")
        assertEquals(listOf(NearbyPeerHint(7445, listOf("192.168.1.8", "100.119.245.75"))), hints)
    }

    @Test
    fun peerIpStorePersistsOnlyTailnetIpsAndPrunes() {
        val dir = Files.createTempDirectory("gd-peer-ips").toFile()
        try {
            val id1 = "11111111111111111111111111111111"
            val id2 = "22222222222222222222222222222222"
            val store = NearbyPeerIpStore(dir)
            store.record(id1, "192.168.1.8", 7445) // LAN ignored
            store.record(id1, "100.119.245.75", 7445)
            store.record(id2, "100.96.202.23", 7445)
            assertEquals(listOf("100.119.245.75"), store.hosts(setOf(id1)))
            val reloaded = NearbyPeerIpStore(dir)
            assertEquals(listOf("100.119.245.75", "100.96.202.23"), reloaded.hosts(setOf(id1, id2)))
            reloaded.prune(setOf(id2))
            assertEquals(listOf("100.96.202.23"), NearbyPeerIpStore(dir).hosts(setOf(id1, id2)))
        } finally {
            dir.deleteRecursively()
        }
    }
}
