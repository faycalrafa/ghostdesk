package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyLanMesh
import com.ghostdesk.android.nearby.NearbyScan
import com.ghostdesk.android.nearby.NearbySubnet
import com.ghostdesk.android.nearby.parseBeacon
import com.ghostdesk.android.nearby.probeVerdict
import java.net.Inet4Address
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class NearbyBeaconTest {
    private val id = "0123456789abcdef0123456789abcdef"

    private fun parse(text: String) = parseBeacon(text.toByteArray())

    @Test
    fun beaconIsReadAndEveryBreachRefused() {
        val good = """{"v":1,"t":"here","id":"$id","port":7445}"""
        assertEquals(id, parse(good)?.id)
        assertEquals(7445, parse(good)?.port)
        assertNull(parse(good + " ".repeat(513 - good.length)))
        assertNull(parse(good.replace("\"v\":1", "\"v\":2")))
        assertNull(parse(good.replace("here", "there")))
        assertNull(parse(good.replace(id, "abc")))
        assertNull(parse(good.replace("7445", "0")))
        assertNull(parse(good.replace("7445", "65536")))
        assertNull(parse("not json"))
    }

    @Test
    fun heardAddressIsAskedAtOnceButNotWithinTenSeconds() {
        val worker = Executors.newSingleThreadScheduledExecutor()
        var time = 100_000L
        val asked = LinkedBlockingQueue<String>()
        val mesh = NearbyLanMesh(
            worker, { listOf(NearbySubnet(InetAddress.getByName("192.168.1.2"), 24)) },
            { host, port, _ -> asked.add(host); NearbyDevice(id, "a", "desktop", InetAddress.getByName(host), port) },
            { time }
        ) {}
        fun hear() {
            mesh.addHints(listOf("192.168.1.3" to 7445), now = true).let { worker.submit {}.get() }
        }
        try {
            worker.submit { mesh.browse(true, "own") }.get()
            hear()
            assertNotNull(asked.poll(2, TimeUnit.SECONDS))
            Thread.sleep(100)
            time += 9_000
            hear()
            assertNull(asked.poll(200, TimeUnit.MILLISECONDS))
            time += 2_000
            hear()
            assertNotNull(asked.poll(2, TimeUnit.SECONDS))
        } finally {
            worker.shutdownNow()
        }
    }

    @Test
    fun scanFindsTheOpenPorts() {
        val first = ServerSocket(0, 5, InetAddress.getByName("127.0.0.2"))
        val second = ServerSocket(first.localPort, 5, InetAddress.getByName("127.0.0.3"))
        first.use {
            second.use {
                val open = ConcurrentHashMap.newKeySet<String>()
                NearbyScan().run(InetAddress.getByName("127.0.0.1") as Inet4Address, first.localPort) { address, _ ->
                    open.add(address.hostAddress.orEmpty())
                }
                assertEquals(setOf("127.0.0.2", "127.0.0.3"), open.toSet())
            }
        }
    }

    @Test
    fun aDeviceSurvivesOneFailedProbe() {
        val once = probeVerdict(0, false)
        assertEquals(true, once.reachable)
        assertEquals(false, probeVerdict(once.misses, false).reachable)
        assertEquals(0, probeVerdict(once.misses, true).misses)
    }
}
