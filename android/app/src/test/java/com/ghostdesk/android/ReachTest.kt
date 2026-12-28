package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.NearbySubnet
import com.ghostdesk.android.nearby.isNearbyAddress
import com.ghostdesk.android.nearby.mergedDevices
import com.ghostdesk.android.nearby.outerSubnets
import com.ghostdesk.android.reach.ReachService
import com.ghostdesk.android.reach.ReachWire
import com.ghostdesk.android.ui.hub.hubBadge
import java.net.InetAddress
import java.net.Socket
import java.util.concurrent.Executors
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import kotlin.concurrent.thread
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ReachTest {
    private val ids = listOf("a".repeat(32), "b".repeat(32), "c".repeat(32))
    private val threads = Executors.newCachedThreadPool()

    private class Side(val id: String) {
        val incoming = LinkedBlockingQueue<Pair<Socket, String>>()

        @Volatile
        var listed = emptyList<NearbyDevice>()
        val service = ReachService(
            { id }, { true }, { false }, { false }, { true }, { emptyList() }, { emptyList() }, { _, _, _ -> false },
            { socket, from -> incoming.add(socket to from) }, { _, _ -> null }
        ) { listed = it }
    }

    /** One end of a channel in memory: packets arrive in order on a thread of the far end. */
    private inner class Wire(private val to: Side) : ReachWire {
        lateinit var far: Wire
        val inbox = Executors.newSingleThreadExecutor()
        val dataBytes = AtomicInteger()
        override val backlog = 0

        override fun send(kind: Int, data: ByteArray): Boolean {
            if (kind == 0x80) dataBytes.addAndGet(data.size - 4)
            val copy = data.copyOf()
            inbox.execute { to.service.packet(far, kind, copy) }
            return true
        }

        override fun close(why: String) = Unit
    }

    private val a = Side(ids[0])
    private val b = Side(ids[1])
    private val toB = Wire(b)
    private val toA = Wire(a)

    private fun connect() {
        toB.far = toA
        toA.far = toB
        val args = buildJsonObject { put("v", 1); put("node", false); put("all", true) }
        a.service.attach(toB, b.id, "Bee", "", "desktop", false, args)
        b.service.attach(toA, a.id, "Ay", "", "phone", true, args)
    }

    @After
    fun stop() {
        threads.shutdownNow()
        toA.inbox.shutdownNow()
        toB.inbox.shutdownNow()
    }

    private fun open(): Pair<Socket, Socket> {
        connect()
        val near = a.service.dial("", b.id)!!
        val (far, from) = b.incoming.poll(5, TimeUnit.SECONDS)!!
        assertEquals(a.id, from)
        return near to far
    }

    @Test
    fun streamCarriesBothWaysAndEndsWithTheChannel() {
        val (near, far) = open()
        near.outputStream.write("there".toByteArray())
        far.outputStream.write("back".toByteArray())
        assertEquals("there", String(far.inputStream.readNBytes(5)))
        assertEquals("back", String(near.inputStream.readNBytes(4)))
        assertEquals(NearbyRouteKind.REACH, a.listed.single().routes.single().kind)
        assertEquals(false, a.listed.single().routes.single().wan)
        a.service.closed(toB, b.id, false)
        assertEquals(-1, near.inputStream.read())
        assertTrue(a.listed.isEmpty())
        assertNull(a.service.dial("", b.id))
    }

    @Test
    fun aChannelMadeOverTheInternetIsSaidSo() {
        toB.far = toA
        a.service.attach(toB, b.id, "Bee", "", "desktop", false, buildJsonObject { put("v", 1) }, wan = true)
        assertEquals("Internet", hubBadge(a.listed.single()))
    }

    @Test
    fun writerStopsAtTheWindowUntilMoreIsTaken() {
        val (near, far) = open()
        val sent = ByteArray(3 shl 20) { (it % 251).toByte() }
        val writer = threads.submit { near.outputStream.write(sent) }
        val end = System.nanoTime() + 5_000_000_000
        while (toB.dataBytes.get() < 1 shl 20 && System.nanoTime() < end) Thread.sleep(5)
        Thread.sleep(100)
        assertEquals(1 shl 20, toB.dataBytes.get())
        assertEquals(false, writer.isDone)
        val got = far.inputStream.readNBytes(sent.size)
        writer.get(5, TimeUnit.SECONDS)
        assertArrayEquals(sent, got)
    }

    @Test
    fun aDeviceThatIsGoneEndsTheStreamAndAPhonePassesNothingOn() {
        connect()
        // The phone is asked to pass on: it never does.
        assertNull(a.service.dial(b.id, ids[2]))
        assertTrue(b.incoming.isEmpty())
        // The far side says `gone`.
        val wire = object : ReachWire {
            override val backlog = 0
            override fun send(kind: Int, data: ByteArray): Boolean {
                val s = Regex("\"t\":\"open\",\"s\":(\\d+)").find(String(data))?.groupValues?.get(1) ?: return true
                thread { a.service.packet(this, 1, """{"t":"shut","s":$s,"why":"gone"}""".toByteArray()) }
                return true
            }
            override fun close(why: String) = Unit
        }
        a.service.attach(wire, ids[2], "Cee", "", "desktop", false, buildJsonObject { put("v", 1) })
        assertNull(a.service.dial("", ids[2]))
    }

    @Test
    fun routeStandsBeforeBluetoothAndIncomingRulesStay() {
        val lan = NearbyRoute(InetAddress.getByName("192.168.1.10"), 7445)
        val through = NearbyRoute.reach(ids[1], "Bee")
        val bluetooth = NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 129)
        fun device(route: NearbyRoute) = NearbyDevice(ids[0], "x", "desktop", listOf(route))
        val merged = mergedDevices(
            listOf(device(through), device(lan)), emptyList(), bluetooth = listOf(device(bluetooth))
        ).single()
        assertEquals(listOf(lan, through, bluetooth), merged.routes)
        assertEquals("Through Bee", hubBadge(device(through)))
        assertEquals("Behind the router", hubBadge(device(NearbyRoute.reach())))

        val own = listOf(NearbySubnet(InetAddress.getByName("192.168.1.5"), 24))
        val routers = listOf(byteArrayOf(192.toByte(), 168.toByte(), 1, 1), byteArrayOf(192.toByte(), 168.toByte(), 0, 1),
            byteArrayOf(8, 8, 8, 8))
        val outer = outerSubnets(routers, own)
        val behind = InetAddress.getByName("192.168.0.20")
        assertEquals(1, outer.size)
        assertTrue(isNearbyAddress(behind, own + outer))
        assertNull(NearbyGuard(subnets = { own }).enter(behind))
        assertNotNull(NearbyGuard(subnets = { own }).enterReach(ids[0]))
    }
}
