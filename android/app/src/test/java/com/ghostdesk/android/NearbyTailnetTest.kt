package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyEvents
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbySubnet
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.askHello
import com.ghostdesk.android.nearby.isTailnetAddress
import com.ghostdesk.android.nearby.mergedDevices
import com.ghostdesk.android.nearby.nearbyAccept
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.sendFiles
import com.ghostdesk.android.nearby.tailnetAddress
import com.ghostdesk.android.nearby.tailnetHost
import com.ghostdesk.android.nearby.writeFrame
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class NearbyTailnetTest {
    private fun ip(text: String) = InetAddress.getByName(text)
    private val here = ip("127.0.0.1")
    private val own = ip("100.64.0.1")
    private val phone = testIdentity()
    private val desktop = testIdentity()
    private val listener = ServerSocket(0, 20, here)

    /* ---- the message ---- */

    @Test
    fun readsTheHelloSharedWithLinux() {
        val (full, anonymous) = javaClass.getResource("/nearby-hello.json")!!.readText().trim().lines()
        val hello = NearbyHello("Zoé's phone", "phone", 7445)
        assertEquals(hello, NearbyHello.parse(full))
        assertEquals(full, hello.encode())
        assertEquals(NearbyHello(), NearbyHello.parse(anonymous))
        assertEquals(anonymous, NearbyHello().encode())
        assertEquals("""{"type":"hello","name":"PC","device":"desktop"}""", NearbyHello("PC", "desktop").encode(answer = true))
    }

    @Test
    fun helloLimits() {
        fun asked(rest: String) = NearbyHello.parse("""{"v":1,"type":"hello"$rest}""")
        for (part in listOf("", ""","name":"a"""", ""","device":"phone","port":1""", ""","name":"a","port":7""", ""","new":[1]""")) {
            assertEquals(part, NearbyHello(), asked(part))
        }
        assertEquals(NearbyHello("a_b", "desktop", 65535), asked(""","name":"a\nb","device":"tv","port":65535"""))
        for (bad in listOf(
            ""","name":""""", ""","name":"${"n".repeat(64)}"""", ""","name":5""", ""","name":null""", ""","device":1""", ""","port":0""",
            ""","port":65536""", ""","port":"7"""", ""","port":7e0""", ""","port":-1""", ""","port":null""", ""","name":"\ud800""""
        )) assertThrows(bad, NearbyException::class.java) { asked(bad) }
        for (bad in listOf("", "[]", "{}", """{"type":"hello"}""", """{"v":2,"type":"hello"}""", """{"v":1,"type":"offer"}""")) {
            assertThrows(bad, NearbyException::class.java) { NearbyHello.parse(bad) }
        }
        for (bad in listOf("""{"type":"hello","name":"a"}""", """{"type":"refuse","reason":"invalid"}""")) {
            assertThrows(bad, NearbyException::class.java) { NearbyHello.parse(bad, answer = true) }
        }
    }

    /* ---- addresses ---- */

    @Test
    fun tailscaleIsKnownByBothEnds() {
        for (good in listOf("100.64.0.0", "100.100.1.1", "100.127.255.255")) assertTrue(good, isTailnetAddress(ip(good)))
        for (bad in listOf("100.63.255.255", "100.128.0.0", "101.64.0.1", "192.168.1.1", "fd7a:115c:a1e0::1")) {
            assertFalse(bad, isTailnetAddress(ip(bad)))
        }
        val peer = ip("100.100.1.1")
        val guard = NearbyGuard({ own }) { listOf(NearbySubnet(ip("192.168.1.2"), 24)) }
        assertNotNull(guard.enter(peer, own))
        assertNotNull(guard.enter(ip("192.168.1.9"), ip("192.168.1.2")))
        assertNull("another network with such addresses", guard.enter(peer, ip("100.64.0.2")))
        assertNull(guard.enter(peer, ip("192.168.1.2")))
        assertNull(guard.enter(peer))
        assertNull("a stranger", guard.enter(ip("8.8.8.8"), own))
        assertNull("Tailscale is off", NearbyGuard().enter(peer, own))
    }

    @Test
    fun otherVpnsWithSuchAddressesAreNotTailscale() {
        val far = ip("100.96.1.2")
        val six = ip("fd7a:115c:a1e0::ab12:4843:cd96:6260")
        assertEquals(far, tailnetAddress(listOf(listOf(far, six))))
        assertEquals(far, tailnetAddress(listOf(listOf(ip("10.8.0.2")), listOf(ip("100.70.0.1")), listOf(ip("fe80::1"), six, far))))
        assertNull("IPv4 only", tailnetAddress(listOf(listOf(far))))
        assertNull("another IPv6 range", tailnetAddress(listOf(listOf(far, ip("fd7a:115c:a1e1::1")))))
        assertNull("two networks", tailnetAddress(listOf(listOf(far), listOf(six))))
        assertNull("another IPv4 range", tailnetAddress(listOf(listOf(ip("10.8.0.2"), six))))
        assertNull(tailnetAddress(emptyList()))
    }

    @Test
    fun savedComputersOnTailscale() {
        for ((url, host) in mapOf(
            "http://100.101.1.2:7442" to "100.101.1.2", "https://PC.tail1.ts.net" to "pc.tail1.ts.net",
            "https://pc.tail1.ts.net.:443" to "pc.tail1.ts.net", "http://192.168.1.9:7442" to null, "http://100.128.0.1" to null,
            "http://100.64.0.300" to null, "https://ts.net.example.com" to null, "https://evilts.net" to null,
            "http://[fd7a:115c:a1e0::1]:7442" to null, "not a url" to null, "" to null
        )) assertEquals(url, host, tailnetHost(url))
    }

    /* ---- hello over a real connection ---- */

    private fun answering(visible: Boolean = true) = background {
        val heard = CopyOnWriteArrayList<Any>()
        val socket = listener.accept()
        val events = object : NearbyEvents {
            override fun onHello(peerId: String, hello: NearbyHello) { heard += peerId to hello }
        }
        receiveFiles(socket, NearbyGuard().enter(socket.inetAddress)!!, desktop, { visible }, MemoryStore(), events, name = { "Desk" })
        heard.toList()
    }

    private fun ask(hello: NearbyHello, allowed: Boolean = true) =
        askHello("127.0.0.1", listener.localPort, phone, hello) { _, _ -> allowed }

    @Test
    fun aHelloIsAnswered() {
        val me = NearbyHello("Zoé's phone", "phone", 7445)
        var server = answering()
        val route = NearbyRoute(here, listener.localPort, tailnet = true, host = "127.0.0.1")
        assertEquals(NearbyDevice(desktop.id, "Desk", "phone", listOf(route)), ask(me))
        assertEquals(listOf<Any>(phone.id to me), server.soon())

        server = answering()
        assertEquals("Desk", ask(NearbyHello()).name)
        assertEquals("anonymous", emptyList<Any>(), server.soon())

        server = answering(visible = false)
        assertThrows(NearbyException::class.java) { ask(me) }
        assertEquals("hidden", emptyList<Any>(), server.soon())

        server = answering()
        assertEquals("unreachable", assertThrows(NearbyException::class.java) { ask(me, allowed = false) }.reason)
        assertEquals("nothing is said on another network", emptyList<Any>(), server.soon())
    }

    @Test
    fun aHiddenPhoneAsksWithAThrowawayKey() {
        fun asker(hello: NearbyHello): String {
            val server = background {
                val link = nearbyAccept(listener.accept(), desktop)
                assertEquals(hello, NearbyHello.parse(readFrame(link.input)))
                writeFrame(link.output, NearbyHello("Desk", "desktop").encode(answer = true))
                link.finish(1_000)
                link.peerId
            }
            assertEquals("it still learns who is there", desktop.id, ask(hello).id)
            return server.soon()
        }
        assertEquals(phone.id, asker(NearbyHello("Zoé's phone", "phone", 7445)))
        val hidden = List(2) { asker(NearbyHello()) }
        assertEquals("a new one each time", 3, (hidden + phone.id).toSet().size)
    }

    /* ---- routes ---- */

    @Test
    fun mergesBothWays() {
        val near = NearbyRoute(ip("192.168.1.9"), 7445)
        val far = NearbyRoute(ip("100.64.0.9"), 7445, tailnet = true)
        val merged = mergedDevices(
            listOf(NearbyDevice("a", "announced", "phone", listOf(near)), NearbyDevice("b", "Zoé", "phone", listOf(near))),
            listOf(NearbyDevice("c", "Mum", "desktop", listOf(far)), NearbyDevice("a", "Told", "desktop", listOf(far)))
        )
        assertEquals(listOf("Mum", "Told", "Zoé"), merged.map { it.name })
        assertEquals(listOf(near, far), merged[1].routes)
        assertEquals("desktop", merged[1].type)
    }

    private fun send(vararg routes: NearbyRoute, ticket: NearbyTicket = NearbyTicket()) = background {
        val device = NearbyDevice(desktop.id, "Desk", "desktop", routes.toList())
        sendFiles(device, { null }, phone, "Pixel", listOf(source("a", ByteArray(5))), ticket, Recorder())
    }

    private fun receiving() = background {
        val socket = listener.accept()
        receiveFiles(socket, NearbyGuard().enter(socket.inetAddress)!!, desktop, { true }, MemoryStore(), Recorder { it.answer(true) })
    }

    @Test
    fun fallsBackToTheSecondRoute() {
        val good = NearbyRoute(here, listener.localPort)
        val done = NearbyResult(NearbyState.DONE)
        val dead = ServerSocket(0, 1, here).run { close(); NearbyRoute(here, localPort) }
        receiving()
        assertEquals("a closed port", done, send(dead, good).soon())

        ServerSocket(0, 5, here).use { silent ->
            receiving()
            val start = System.nanoTime()
            assertEquals("a silent one", done, send(NearbyRoute(here, silent.localPort), good).soon())
            val ms = (System.nanoTime() - start) / 1_000_000
            assertTrue("$ms ms", ms in 1_900..5_000)
        }

        ServerSocket(0, 5, here).use { other ->
            fun stranger() = background {
                receiveFiles(other.accept(), NearbyGuard().enter(here)!!, testIdentity(), { true }, MemoryStore(), Recorder())
            }
            val wrong = NearbyRoute(here, other.localPort)
            stranger()
            assertEquals("another device, then nobody", "identity", send(wrong, dead).soon().reason)
            stranger()
            receiving()
            assertEquals("another device, then the right one", done, send(wrong, good).soon())
        }
        assertEquals("Tailscale is off", "unreachable", send(good.copy(kind = NearbyRouteKind.TAILNET)).soon().reason)
        assertEquals(NearbyState.CANCELLED, send(dead, good, ticket = NearbyTicket().apply { cancel() }).soon().state)
    }

    @After
    fun close() = listener.close()
}
