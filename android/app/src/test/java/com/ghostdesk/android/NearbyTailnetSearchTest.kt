package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyTailnet
import java.net.InetAddress
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Test

/** Whom [NearbyTailnet] asks, when, and which address of a device it lists. */
class NearbyTailnetSearchTest {
    private fun ip(text: String) = InetAddress.getByName(text)
    private val own = ip("100.64.0.1")
    private val phone = testIdentity()
    private val worker = ScheduledThreadPoolExecutor(1)
    private val now = AtomicLong(1_000_000)
    private val asked = CopyOnWriteArrayList<String>()

    @Volatile private var address: InetAddress? = own
    @Volatile private var saved = listOf("pc.tail1.ts.net")
    @Volatile private var answers = mapOf<String, NearbyDevice>()
    @Volatile private var devices = emptyList<NearbyDevice>()

    private val tailnet = NearbyTailnet(worker, { address }, { saved }, { host, port, _ ->
        asked += "$host:$port"
        answers["$host:$port"] ?: throw NearbyException("unreachable")
    }, now::get) { devices = it }

    @After
    fun close() {
        worker.shutdownNow()
    }

    /** Who is asked when [seconds] have passed. */
    private fun after(seconds: Int): List<String> {
        asked.clear()
        now.addAndGet(seconds * 1000L)
        worker.submit { tailnet.look() }.get(5, TimeUnit.SECONDS)
        // The questions run on threads of their own and end on the worker.
        repeat(20) { Thread.sleep(5); worker.submit {}.get(5, TimeUnit.SECONDS) }
        return asked.toList()
    }

    private fun open() {
        worker.submit { tailnet.browse(true, phone.id) }.get(5, TimeUnit.SECONDS)
        after(0)
    }

    private fun names() = devices.map { it.name }

    @Test
    fun asksSavedComputers() {
        val pc = "pc.tail1.ts.net:7445"
        val answer = mapOf(pc to NearbyDevice("pc", "pc", "desktop", listOf(NearbyRoute(ip("100.64.0.9"), 7445, true))))
        open()
        assertEquals("not yet due", emptyList<String>(), after(14))
        assertEquals("until it answers", listOf(pc), after(1))
        answers = answer
        assertEquals(listOf(pc), after(15))
        assertEquals(listOf("pc"), names())
        assertEquals(emptyList<String>(), after(59))
        answers = emptyMap()
        assertEquals(listOf(pc), after(1))
        assertEquals("one miss is none", listOf("pc"), names())
        assertEquals(listOf(pc), after(15))
        assertEquals(emptyList<String>(), names())

        answers = answer
        after(15)
        assertEquals(listOf("pc"), names())
        address = ip("100.64.0.2")
        answers = emptyMap()
        assertEquals("another network", listOf(pc), after(1))
        assertEquals(emptyList<String>(), names())
        answers = answer
        after(15)
        assertEquals(listOf("pc"), names())
        saved = emptyList()
        assertEquals("removed", emptyList<String>(), after(60))
        assertEquals(emptyList<String>(), names())
        saved = listOf("100.64.0.2", "100.64.0.9")
        assertEquals("not itself", listOf("100.64.0.9:7445"), after(1))
        address = null
        assertEquals("Tailscale is off", emptyList<String>(), after(100))
    }

    private fun call(id: String, port: Int = 50_000, from: String = "100.64.0.7", to: InetAddress = own) {
        tailnet.heard(id, NearbyHello(id, "phone", port), ip(from), to)
        worker.submit {}.get(5, TimeUnit.SECONDS)
    }

    @Test
    fun keepsCallersUntilTwoChecksFail() {
        saved = emptyList()
        call("early")
        assertEquals("the app is closed", emptyList<String>(), names())
        open()
        call("zoe")
        call(phone.id)
        call("lan", to = ip("192.168.1.2"))
        call("silent", port = 0)
        call("another at the same port")
        assertEquals(listOf("zoe"), names())
        assertEquals(emptyList<String>(), after(59))
        assertEquals(listOf("100.64.0.7:50000"), after(1))
        assertEquals("one miss is none", listOf("zoe"), names())
        call("zoe") // which starts again
        after(60)
        assertEquals(listOf("zoe"), names())
        after(15)
        assertEquals(emptyList<String>(), names())
        assertEquals("not asked again", emptyList<String>(), after(100))

        for (port in 1..20) call("many $port", port, from = "100.64.0.8")
        assertEquals("one address leaves room for others", 8, devices.size)
        call("zoe")
        assertEquals(9, devices.size)
        worker.submit { tailnet.browse(false, phone.id) }.get(5, TimeUnit.SECONDS)
        assertEquals("closed", emptyList<String>(), names())
    }

    private fun told(id: String, host: String, port: Int) =
        "$host:$port" to NearbyDevice(id, id, "phone", listOf(NearbyRoute(ip(host), port, tailnet = true)))

    private fun hosts() = devices.single { it.id == "zoe" }.routes.map { it.address.hostAddress }

    @Test
    fun aRelayCannotTakeAWorkingRoute() {
        saved = emptyList()
        // At .8 somebody passes everything on to zoe, who is at .7.
        answers = mapOf(told("zoe", "100.64.0.8", 1), told("zoe", "100.64.0.7", 50_000))
        open()
        call("relay", 1, from = "100.64.0.8")
        call("zoe")
        repeat(5) {
            after(60)
            assertEquals(listOf("100.64.0.7"), hosts())
            call("zoe", 1, from = "100.64.0.8")
            call("relay", 1, from = "100.64.0.8")
            assertEquals(listOf("100.64.0.7"), hosts())
        }
        saved = listOf("100.64.0.8")
        answers = answers + told("zoe", "100.64.0.8", 7445)
        after(60)
        assertEquals("not even at a saved computer", listOf("100.64.0.7"), hosts())
    }

    @Test
    fun aDeviceThatMovedIsFoundAgain() {
        saved = emptyList()
        answers = mapOf(told("zoe", "100.64.0.7", 50_000))
        open()
        call("zoe")
        after(60)
        answers = mapOf(told("zoe", "100.64.0.9", 50_000))
        call("zoe", from = "100.64.0.9")
        assertEquals("not before a check", listOf("100.64.0.7"), hosts())
        after(60)
        assertEquals(listOf("100.64.0.9"), hosts())
        after(60)
        assertEquals(listOf("100.64.0.9"), hosts())
    }

    @Test
    fun theSavedNameOfTheSamePlaceIsKept() {
        answers = mapOf("pc.tail1.ts.net:7445" to NearbyDevice("zoe", "zoe", "phone", listOf(NearbyRoute(ip("100.64.0.7"), 7445, true, "pc.tail1.ts.net"))))
        open()
        worker.submit { tailnet.browse(false, phone.id); tailnet.browse(true, phone.id) }.get(5, TimeUnit.SECONDS)
        call("zoe", 7445)
        after(60)
        assertEquals("pc.tail1.ts.net", devices.single().routes.single().host)
    }
}
