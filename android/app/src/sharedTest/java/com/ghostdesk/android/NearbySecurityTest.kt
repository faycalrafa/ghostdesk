package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyFile
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyLink
import com.ghostdesk.android.nearby.NearbyOffer
import com.ghostdesk.android.nearby.NearbyReply
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbySubnet
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.announcedDevice
import com.ghostdesk.android.nearby.isNearbyAddress
import com.ghostdesk.android.nearby.nearbyAccept
import com.ghostdesk.android.nearby.nearbyAcceptOpensApp
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.nearbyCrowded
import com.ghostdesk.android.nearby.nearbyFileLines
import com.ghostdesk.android.nearby.nearbyId
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.nearbyRequestFacts
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.sendFiles
import com.ghostdesk.android.nearby.writeFrame
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.CompletableFuture
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

/** What a device that means harm can do to this one. Runs on this computer and on a phone. */
class NearbySecurityTest {
    private val sender = testIdentity()
    private val receiver = testIdentity()
    private val store = MemoryStore()
    private val here = InetAddress.getByName("127.0.0.1")
    private val listener = ServerSocket(0, 50, here)
    private val relay = Relay(listener.localPort)

    @After
    fun close() {
        relay.close()
        listener.close()
    }

    private fun ip(text: String) = InetAddress.getByName(text)

    private fun receive(
        events: Recorder, waits: NearbyWaits = NearbyWaits(), ticket: NearbyTicket = NearbyTicket(), visible: () -> Boolean = { true }
    ): CompletableFuture<NearbyResult?> = background {
        val socket = listener.accept()
        receiveFiles(socket, NearbyGuard().enter(socket.inetAddress)!!, receiver, visible, store, events, waits = waits, ticket = ticket)
    }

    private fun connect(port: Int = relay.port): NearbyLink = nearbyConnect(here, port, receiver.id, sender)
    private fun offer(files: String = """[{"name":"a","size":1000000}]""", rest: String = "") =
        """{"v":1,"type":"offer","name":"a","device":"phone","files":$files$rest}"""

    /** Milliseconds until [block] returns, which must not take long. */
    private fun took(block: () -> Unit): Long = System.nanoTime().let { start -> block(); (System.nanoTime() - start) / 1_000_000 }
    private fun <T> CompletableFuture<T>.within(what: String, ms: Long): T {
        lateinit var result: CompletableFuture<T>
        val took = took { runCatching { get(ms + 1_000, java.util.concurrent.TimeUnit.MILLISECONDS) }; result = this }
        assertTrue("$what took $took ms", took < ms && result.isDone)
        return result.get()
    }

    /* ---- nested JSON ---- */

    @Test
    fun deeplyNestedMessagesAreRefused() {
        val deep = "[".repeat(65_000)
        val bad = listOf(offer("""[{"name":"a","size":$deep}]"""), offer(rest = ""","new":$deep"""), offer(rest = ""","new":""" + "{\"a\":".repeat(10_000)))
        for (text in bad) assertEquals("invalid", assertThrows(NearbyException::class.java) { NearbyOffer.parse(text) }.reason)
        assertThrows(NearbyException::class.java) { NearbyReply.parse("""{"type":"done","saved":$deep""") }

        fun nested(levels: Int) = offer(rest = ""","new":""" + "[".repeat(levels) + "]".repeat(levels))
        NearbyOffer.parse(nested(7)) // eight with the message itself
        assertThrows(NearbyException::class.java) { NearbyOffer.parse(nested(8)) }
        assertEquals("[[[[[[[[[\"[\\", NearbyOffer.parse(offer("""[{"name":"[[[[[[[[[\"[\\","size":1}]""")).files.single().name)

        for (text in bad) {
            val received = receive(Recorder())
            val link = connect(listener.localPort)
            writeFrame(link.output, text)
            assertEquals(NearbyReply.refuse("invalid"), NearbyReply.parse(readFrame(link.input)))
            link.abort()
            assertNull(received.soon())
        }
    }

    @Test
    fun anErrorEndsOnlyItsConnection() {
        val received = receive(Recorder()) { throw StackOverflowError() }
        val link = connect(listener.localPort)
        writeFrame(link.output, offer())
        assertThrows(Exception::class.java) { readFrame(link.input) }
        assertNull(received.soon())

        store.crash = OutOfMemoryError()
        val events = Recorder { it.answer(true) }
        receive(events)
        val second = connect(listener.localPort)
        writeFrame(second.output, offer())
        assertEquals("accept", NearbyReply.parse(readFrame(second.input)).type)
        second.output.write(ByteArray(1000))
        assertEquals("the request does not stay open", NearbyState.FAILED, events.end.soon().state)
    }

    /* ---- device codes ---- */

    @Test
    fun theIdIsTheKeyAlone() {
        val id = nearbyId(storedCertificate)
        assertEquals("as in test_nearby_wire.c", "f5f02cbccd5d3ac08c1fda5872b21dc2", id)
        assertEquals("F5F0-2CBC-CD5D-3AC0", nearbyCode(id))
        assertNull(nearbyCode(id.uppercase()))
        assertNull(nearbyCode(id.take(16)))
        // The last byte of the signature, and the first of the serial number.
        val der = storedCertificate.encoded
        for (at in listOf(der.size - 1, 15)) {
            val changed = certificate(der.copyOf().also { it[at] = (it[at] + 1).toByte() })
            assertNotEquals(storedCertificate, changed)
            assertEquals(id, nearbyId(changed))
        }
    }

    @Test
    fun otherKeysAreRefused() {
        val refused = certificates("nearby-refused.pem")
        assertEquals(4, refused.size)
        refused.forEachIndexed { i, bytes ->
            // Desktop Java cannot even read the one with explicit parameters; Android can.
            val certificate = runCatching { certificate(bytes) }.getOrNull() ?: return@forEachIndexed
            val accepted = runCatching { nearbyId(certificate) }
            assertEquals("certificate $i: $accepted", "identity", (accepted.exceptionOrNull() as? NearbyException)?.reason)
        }
    }

    /* ---- too slow ---- */

    /** One byte now and then: a blocked read neither returns nor times out. */
    @Test
    fun aDripCannotHoldAConnection() {
        val short = NearbyWaits(handshake = 300, offer = 300, answer = 300, reply = 300, idle = 300)

        relay.drip = true
        val handshake = receive(Recorder(), short)
        val client = background { connect() }
        assertNull(handshake.within("handshake", 1_500))
        client.handle { link, _ -> link?.abort() }
        relay.reset()

        val offering = receive(Recorder(), short)
        connect().let { relay.drip = true; writeFrame(it.output, offer()) }
        assertNull(offering.within("offer", 1_500))
        relay.reset()

        val asked = Recorder()
        val waiting = receive(asked, short)
        connect().let { writeFrame(it.output, offer()); asked.request.soon(); relay.drip = true; it.output.write(ByteArray(10_000)) }
        assertNotEquals(NearbyState.DONE, waiting.within("answer", 1_500)!!.state)
        relay.reset()

        val saving = saving(Recorder { it.answer(true) }, short)
        assertEquals(NearbyResult(NearbyState.FAILED, "connection"), saving.within("saving", 1_500))
    }

    /** Has a transfer accepted, and then dripped. */
    private fun saving(events: Recorder, waits: NearbyWaits, ticket: NearbyTicket = NearbyTicket()): CompletableFuture<NearbyResult?> {
        val received = receive(events, waits, ticket)
        val link = connect()
        writeFrame(link.output, offer())
        assertEquals("accept", NearbyReply.parse(readFrame(link.input)).type)
        relay.drip = true
        link.output.write(ByteArray(10_000))
        return received
    }

    @Test
    fun cancellingAndStoppingEndADrip() {
        val ticket = NearbyTicket()
        val saving = saving(Recorder { it.answer(true) }, NearbyWaits(), ticket)
        Thread.sleep(100)
        ticket.cancel()
        assertEquals(NearbyResult(NearbyState.CANCELLED), saving.within("cancel", 1_000))
        assertEquals(listOf("a"), store.discarded)
        relay.reset()

        // Stopping before there is a request to cancel.
        for (handshake in listOf(true, false)) {
            val stopped = NearbyTicket()
            relay.drip = handshake
            val early = receive(Recorder(), ticket = stopped)
            val client = background { connect().also { relay.drip = true; writeFrame(it.output, offer()) } }
            Thread.sleep(500)
            stopped.cancel()
            assertNull(early.within("stop", 1_000))
            client.handle { link, _ -> link?.abort() }
            relay.reset()
        }
    }

    @Test
    fun aDripCannotHoldASender() {
        val peer = background { nearbyAccept(listener.accept(), receiver).also { readFrame(it.input); relay.drip = true; writeFrame(it.output, " ".repeat(5_000)) } }
        val sent = background {
            sendFiles(here, relay.port, receiver.id, sender, "a", listOf(source("a", ByteArray(5))), NearbyTicket(), Recorder(), waits = NearbyWaits(reply = 500))
        }
        peer.soon()
        assertEquals(NearbyState.FAILED, sent.within("reply", 1_500).state)
    }

    @Test
    fun lessThanOneKibibyteIsIdle() {
        val waits = NearbyWaits(idle = 400)
        fun send(piece: Int, every: Long, pieces: Int): NearbyResult {
            val events = Recorder { it.answer(true) }
            val received = receive(events, waits)
            val link = connect(listener.localPort)
            writeFrame(link.output, offer("""[{"name":"a","size":6000}]"""))
            assertEquals("accept", NearbyReply.parse(readFrame(link.input)).type)
            for (i in 1..pieces) {
                if (events.end.isDone || runCatching { link.output.write(ByteArray(piece)) }.isFailure) break
                Thread.sleep(every)
            }
            return events.end.within("the end", 100).also { link.abort(); received.soon() }
        }
        assertEquals(NearbyResult(NearbyState.DONE), send(600, 100, 10))
        assertEquals(NearbyResult(NearbyState.FAILED, "connection"), send(1, 50, 30))
    }

    /* ---- names ---- */

    /** Looks like the facts of the prompt, pushes them away and turns the rest around. */
    private val fake = "photo.jpg · 2.1 MB · Code 3F2A-91BC-44D0\u2028\u2028\u2028\u202Egpj.exe"
    private val fakeShown = "photo.jpg · 2.1 MB · Code …gpj.exe"

    /** The same cases as in test_nearby_notify.c. */
    @Test
    fun namesForDisplay() {
        val ten = "ghijklmnop"
        for ((name, shown) in mapOf(
            "Zoé's phone 😀.txt" to "Zoé's phone 😀.txt", fake to fakeShown,
            "a\u200B\u200E\u2060\uFEFFb\u2066c\u2029\u061Cd\u00ADe" to "abcde", "a\n\tb\u007F\u0085c" to "abc",
            "  a \u00A0\u2003\u3000   b  " to "a b", "\u200B\u2028" to "?", "" to "?", ten.repeat(6) to ten.repeat(6),
            ten.repeat(6) + "x" to ten.repeat(3) + "…ijklmnop" + ten.repeat(2) + "x",
            "é".repeat(10) + ten.repeat(5) + "ab.tar.gz" to "é".repeat(10) + ten.repeat(2) + "…" + ten.repeat(2) + "ab.tar.gz",
            "😀".repeat(63) to "😀".repeat(30) + "…" + "😀".repeat(29)
        )) assertEquals(shown, nearbyPlain(name))
    }

    @Test
    fun theRealCodeComesFirst() {
        val request = NearbyTransfer("1", true, "0123456789abcdef".repeat(2), "Bob", listOf(NearbyFile(fake, 2_000_000)))
        assertEquals("Code 0123-4567-89AB-CDEF · 2.0 MB", nearbyRequestFacts(request))
        assertEquals(listOf(fakeShown), nearbyFileLines(request.files))
    }

    /* ---- who may connect ---- */

    private val subnets = listOf(NearbySubnet(ip("192.168.1.51"), 24), NearbySubnet(ip("10.42.0.1"), 23), NearbySubnet(ip("fe80::1"), 64))

    @Test
    fun onlyDevicesOnTheSameNetwork() {
        for (good in listOf("192.168.1.1", "192.168.1.254", "10.42.1.9", "127.0.0.1")) assertTrue(good, isNearbyAddress(ip(good), subnets))
        for (bad in listOf("192.168.2.1", "10.42.2.1", "10.0.0.1", "172.17.0.2", "100.100.1.1", "8.8.8.8", "fe80::2")) {
            assertFalse(bad, isNearbyAddress(ip(bad), subnets))
            assertNull(bad, NearbyGuard { subnets }.enter(ip(bad)))
        }
        assertNotNull(NearbyGuard { subnets }.enter(ip("192.168.1.9")))
        assertNull("no network", NearbyGuard().enter(ip("192.168.1.9")))
        // One's own network, but with addresses of the internet or of Tailscale; and a single address
        val odd = listOf(NearbySubnet(ip("8.8.8.1"), 24), NearbySubnet(ip("100.64.0.1"), 10), NearbySubnet(ip("10.0.0.5"), 32), NearbySubnet(ip("10.0.0.5"), 0))
        for (bad in listOf("8.8.8.8", "100.100.1.1", "10.0.0.5", "10.0.0.6")) assertFalse(bad, isNearbyAddress(ip(bad), odd))
    }

    @Test
    fun announcedAddressesElsewhereAreIgnored() {
        val txt = mapOf("v" to "1", "id" to "0123456789abcdef".repeat(2), "name" to "PC").mapValues { it.value.toByteArray() }
        fun at(vararg addresses: String) = announcedDevice(txt, addresses.map(::ip), 7445, "", subnets)?.address
        assertNull(at("10.0.0.1"))
        assertNull(at("127.0.0.1"))
        assertEquals(ip("192.168.1.9"), at("10.0.0.1", "192.168.1.9"))
    }

    /* ---- fair limits ---- */

    @Test
    fun oneAddressLeavesRoomForOthers() {
        val guard = NearbyGuard { subnets }
        fun enter(host: Int) = guard.enter(ip("192.168.1.$host"))
        val first = List(3) { enter(1)!! }
        assertNull("three connections", enter(1))
        val (second, third) = List(2) { enter(2)!! }
        val fourth = enter(3)!!
        assertTrue(first[0].ask("a"))
        assertFalse("one request per address", first[1].ask("b"))
        assertFalse("and per device", second.ask("a"))
        assertTrue(second.ask("b"))
        assertFalse(third.ask("c"))
        assertTrue(fourth.ask("c"))
        val fifth = enter(4)!!
        assertFalse("three in all", fifth.ask("d"))
        fourth.answered(true, 0)
        assertTrue(fifth.ask("d"))
        assertNotNull(enter(5))
        assertNotNull("the oldest one that has said nothing gives way", enter(6))
        assertFalse(first[0].settle())
        first[2].close()
        assertNotNull(enter(1))
    }

    @Test
    fun oneAddressCannotFillTheList() {
        fun device(id: Int, host: Int) = NearbyDevice("%032x".format(id), "PC", "desktop", ip("192.168.1.$host"), 7445)
        val listed = List(8) { device(it, 1) }
        assertTrue(nearbyCrowded(device(9, 1), listed))
        assertFalse("another address", nearbyCrowded(device(9, 2), listed))
        assertFalse(nearbyCrowded(device(9, 1), listed.drop(1)))
    }

    /* ---- locked phone ---- */

    @Test
    fun olderPhonesAcceptOnlyInTheApp() {
        assertTrue(nearbyAcceptOpensApp(26) && nearbyAcceptOpensApp(30))
        assertFalse(nearbyAcceptOpensApp(31))
    }
}

/** Passes bytes on to [target], and lets only one through every 90 ms while it [drip]s. */
private class Relay(private val target: Int) {
    private val here = InetAddress.getByName("127.0.0.1")
    private val door = ServerSocket(0, 5, here)
    private val open = mutableListOf<Socket>()
    val port: Int get() = door.localPort

    @Volatile
    var drip = false

    init {
        daemon {
            while (true) {
                val near = door.accept()
                val far = Socket(here, target)
                synchronized(open) { open += listOf(near, far) }
                daemon { pass(near, far) }
                daemon { pass(far, near) }
            }
        }
    }

    private fun daemon(block: () -> Unit) = Thread { runCatching(block) }.apply { isDaemon = true }.start()

    private fun pass(from: Socket, to: Socket) {
        to.tcpNoDelay = true
        val buffer = ByteArray(65_536)
        while (true) {
            val got = from.getInputStream().read(buffer)
            if (got < 0) return to.close()
            var at = 0
            while (at < got) {
                val count = if (drip) 1 else got - at
                to.getOutputStream().write(buffer, at, count)
                at += count
                if (drip) Thread.sleep(90)
            }
        }
    }

    fun reset() {
        synchronized(open) { open.forEach { it.close() }; open.clear() }
        drip = false
    }

    fun close() {
        door.close()
        reset()
    }
}
