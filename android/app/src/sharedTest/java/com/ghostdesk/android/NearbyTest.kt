package com.ghostdesk.android

import com.ghostdesk.android.nearby.NEARBY_SIZE_MAX
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyFile
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyLink
import com.ghostdesk.android.nearby.NearbyOffer
import com.ghostdesk.android.nearby.NearbyReply
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbySource
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.isLocalAddress
import com.ghostdesk.android.nearby.nearbyAccept
import com.ghostdesk.android.nearby.nearbyClock
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.nearbyFileName
import com.ghostdesk.android.nearby.nearbyName
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.sendFiles
import com.ghostdesk.android.nearby.writeFrame
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.EOFException
import java.net.InetAddress
import java.net.ServerSocket
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class NearbyTest {
    private val phone = testIdentity()
    private val desktop = testIdentity()
    private val guard = NearbyGuard()
    private val store = MemoryStore()
    private val here = InetAddress.getByName("127.0.0.1")
    private val listener = ServerSocket(0, 50, here)
    private val done = NearbyResult(NearbyState.DONE)

    @After
    fun close() = listener.close()

    /* ---- messages ---- */

    private fun reason(block: () -> Unit) = assertThrows(NearbyException::class.java) { block() }.reason
    private fun offer(files: String, name: String = "a", rest: String = "") =
        """{"v":1,"type":"offer","name":"$name","device":"phone","files":$files$rest}"""
    private fun refused(text: String) = assertEquals(text.take(200), "invalid", reason { NearbyOffer.parse(text) })

    @Test
    fun readsTheOfferSharedWithLinux() {
        val text = javaClass.getResource("/nearby-offer.json")!!.readText().trim()
        val offer = NearbyOffer.parse(text)
        assertEquals("Zoé's phone", offer.name)
        assertEquals("phone", offer.device)
        assertEquals(listOf(NearbyFile("photo 1.jpg", 5), NearbyFile("vide.txt", 0)), offer.files)
        assertEquals(offer, NearbyOffer.parse(offer.encode()))
        assertTrue(offer.encode().contains("\"v\":1") && offer.encode().contains("\"type\":\"offer\""))
    }

    @Test
    fun offerLimits() {
        fun files(count: Int, size: Any = 0, name: String = "f") = List(count) { """{"name":"$name","size":$size}""" }.toString()
        assertEquals(256, NearbyOffer.parse(offer(files(256))).files.size)
        assertEquals(NEARBY_SIZE_MAX, NearbyOffer.parse(offer(files(1, NEARBY_SIZE_MAX))).total)
        assertEquals("other", "desktop", NearbyOffer.parse(offer(files(1)).replace("phone", "tv")).device)
        assertEquals("a_b__", NearbyOffer.parse(offer(files(1), "a\\nb\\u0000\\u0085", ""","new":[{}]""")).name)
        NearbyOffer.parse(offer(files(1, name = "é".repeat(127) + "x"), "n".repeat(63)))
        for (bad in listOf(
            offer("[]"), offer(files(257)), offer(files(1, NEARBY_SIZE_MAX + 1)), offer(files(2, NEARBY_SIZE_MAX)),
            offer(files(1, -1)), offer(files(1, 1.5)), offer(files(1, "\"5\"")), offer(files(1, "1e3")), offer(files(1, "null")),
            offer(files(1, "99999999999999999999")), offer(files(1, name = "")), offer(files(1, name = "é".repeat(128))),
            offer(files(1), "n".repeat(64)), offer(files(1), ""), offer(files(1), "\\ud800"), offer("""[{"name":"f"}]"""),
            offer(files(1)).replace("\"v\":1", "\"v\":2"), offer(files(1)).replace("\"v\":1,", ""),
            offer(files(1)).replace("\"type\":\"offer\",", ""), offer(files(1)).replace("\"device\":\"phone\",", ""),
            offer(files(1)) + "x", "[]", "{", ""
        )) refused(bad)
        val long = NearbyOffer("a", "phone", List(256) { NearbyFile("n".repeat(255), 1) })
        assertEquals("over 64 KiB", "invalid", reason { long.encode() })
    }

    @Test
    fun replies() {
        for (reply in listOf(NearbyReply.accept, NearbyReply.refuse("busy"), NearbyReply.error("space"), NearbyReply.done(2))) {
            assertEquals(reply, NearbyReply.parse(reply.encode()))
        }
        assertEquals("""{"type":"accept"}""", NearbyReply.accept.encode())
        assertEquals("", NearbyReply.parse("""{"type":"refuse","reason":"new"}""").reason)
        for (bad in listOf("""{"type":"done"}""", """{"type":"done","saved":-1}""", """{"type":"other"}""", "{}")) {
            assertEquals("invalid", reason { NearbyReply.parse(bad) })
        }
    }

    @Test
    fun frames() {
        fun read(vararg bytes: Int) = readFrame(ByteArrayInputStream(ByteArray(bytes.size) { bytes[it].toByte() }))
        val out = ByteArrayOutputStream()
        writeFrame(out, "é".repeat(32768))
        assertEquals("é".repeat(32768), readFrame(ByteArrayInputStream(out.toByteArray())))
        assertEquals("invalid", reason { writeFrame(out, "é".repeat(32768) + "x") })
        assertEquals("invalid", reason { read(0, 0, 0, 0) })
        assertEquals("invalid", reason { read(0, 1, 0, 1) })
        assertEquals("invalid", reason { read(255, 255, 255, 255) })
        assertEquals("not UTF-8", "invalid", reason { read(0, 0, 0, 2, 0xC0, 0x80) })
        assertThrows(EOFException::class.java) { read(0, 0, 0, 2, 65) }
    }

    @Test
    fun namesAndCodes() {
        assertEquals("é".repeat(31), nearbyName("é".repeat(40)))
        assertEquals("😀".repeat(15), nearbyName("😀".repeat(16)))
        assertEquals("GhostDesk", nearbyName(""))
        assertEquals("passwd", nearbyFileName("../../etc/passwd"))
        assertEquals("b.txt", nearbyFileName("a\\\u202Eb.txt "))
        for (empty in listOf("..", ".", " ", "a/", "\u200F")) assertEquals("file", nearbyFileName(empty))
    }

    /* ---- who may ask ---- */

    @Test
    fun localAddressesOnly() {
        fun ip(text: String) = InetAddress.getByName(text)
        for (good in listOf("10.1.2.3", "172.16.0.1", "172.31.9.9", "192.168.1.9", "169.254.1.1", "127.0.0.1")) {
            assertTrue(good, isLocalAddress(ip(good)))
        }
        for (bad in listOf("8.8.8.8", "172.32.0.1", "172.15.0.1", "192.169.0.1", "100.64.0.1", "100.127.1.1", "::1", "fe80::1")) {
            assertFalse(bad, isLocalAddress(ip(bad)))
            assertNull(guard.enter(ip(bad)))
        }
    }

    @Test
    fun threeStrikesBlockForTenMinutes() {
        val minute = 60_000L
        guard.strike(here, 0); guard.strike(here, minute)
        guard.strike(here, 10 * minute)
        assertFalse("the first is too old", guard.blocked(here, 10 * minute))
        guard.strike(here, 10 * minute + 1)
        assertTrue(guard.blocked(here, 20 * minute))
        assertFalse(guard.blocked(here, 20 * minute + 1))
        assertFalse(guard.blocked(InetAddress.getByName("10.0.0.1"), 11 * minute))
        for (i in 0..200) guard.strike(InetAddress.getByName("10.0.1.$i"), 11 * minute)
        assertTrue("blocked ones are kept", guard.blocked(here, 11 * minute))
    }

    /* ---- transfers ---- */

    private fun receive(events: Recorder, visible: Boolean = true, waits: NearbyWaits = NearbyWaits()) = background {
        val socket = listener.accept()
        receiveFiles(socket, guard.enter(socket.inetAddress)!!, desktop, { visible }, store, events, waits = waits)
    }

    private fun send(
        vararg files: NearbySource, events: Recorder = Recorder(), ticket: NearbyTicket = NearbyTicket(),
        to: String = desktop.id, waits: NearbyWaits = NearbyWaits()
    ) = background { sendFiles(here, listener.localPort, to, phone, "Pixel", files.toList(), ticket, events, waits = waits) }

    private fun connect(): NearbyLink = nearbyConnect(here, listener.localPort, desktop.id, phone)
    private fun acceptAll() = Recorder { it.answer(true) }

    @Test
    fun sendsAndSaves() {
        val big = ByteArray(5_000_000) { (it * 31 shr 3).toByte() }
        val receiver = acceptAll()
        val sender = Recorder()
        val received = receive(receiver)
        assertEquals(done, send(source("a/b.bin", big), source("empty", ByteArray(0)), source("c", big, 100), events = sender).soon())
        assertEquals(done, received.soon())
        val (id, offer) = receiver.request.soon()
        assertEquals(phone.id to "Pixel", id to offer.name)
        assertEquals(listOf("b.bin", "empty", "c"), store.saved.keys.toList())
        assertArrayEquals(big, store.saved["b.bin"])
        assertArrayEquals("only what was announced", big.copyOf(100), store.saved["c"])
        assertEquals(big.size + 100L to big.size + 100L, sender.bytes to receiver.bytes)
        assertEquals(done to done, sender.end.soon() to receiver.end.soon())
    }

    @Test
    fun refusals() {
        val file = source("a", ByteArray(10))
        fun outcome(events: Recorder, visible: Boolean = true, waits: NearbyWaits = NearbyWaits()): Pair<NearbyResult, NearbyResult?> {
            val received = receive(events, visible, waits)
            return send(file).soon() to received.soon()
        }
        fun refused(reason: String) = NearbyResult(NearbyState.REFUSED, reason)
        assertEquals(refused("hidden") to null, outcome(Recorder(), visible = false))
        store.free = (64L shl 20) + 10
        assertEquals(refused("space") to null, outcome(Recorder()))
        store.free++
        lateinit var late: NearbyTicket
        assertEquals(refused("timeout") to refused("timeout"), outcome(Recorder { late = it }, waits = NearbyWaits(answer = 300)))
        assertFalse("too late", late.answer(true))
        repeat(2) { assertEquals(refused("declined") to refused("declined"), outcome(Recorder { it.answer(false) })) }
        assertEquals(refused("limit") to null, outcome(acceptAll()))
        assertTrue(store.saved.isEmpty())
    }

    @Test
    fun oneRequestPerSender() {
        fun ask(): Pair<NearbyLink, Recorder> {
            val events = Recorder()
            receive(events)
            return connect().also { writeFrame(it.output, offer("""[{"name":"a","size":1}]""")) } to events
        }
        val (link, events) = ask()
        events.request.soon()
        assertEquals("busy", NearbyReply.parse(readFrame(ask().first.input)).reason)
        repeat(2) { guard.strike(here, nearbyClock()) }
        link.abort()
        assertEquals(NearbyState.CANCELLED, events.end.soon().state)
        assertTrue("withdrawing counts", guard.blocked(here, nearbyClock()))
    }

    @Test
    fun wrongSizes() {
        val short = acceptAll()
        receive(short)
        assertEquals(NearbyResult(NearbyState.FAILED, "size"), send(source("a", ByteArray(5)), source("b", ByteArray(5), 9)).soon())
        assertEquals(NearbyResult(NearbyState.FAILED, "size"), short.end.soon())
        assertEquals(setOf("a") to listOf("b"), store.saved.keys to store.discarded)

        val long = acceptAll()
        receive(long)
        val link = connect()
        writeFrame(link.output, offer("""[{"name":"long","size":3}]"""))
        assertEquals("accept", NearbyReply.parse(readFrame(link.input)).type)
        link.output.write(ByteArray(4))
        assertEquals(NearbyReply.error("size"), NearbyReply.parse(readFrame(link.input)))
        assertFalse("long" in store.saved)
    }

    @Test
    fun badRequests() {
        for (text in listOf("{}", offer("[]"))) {
            val received = receive(Recorder())
            val link = connect()
            writeFrame(link.output, text)
            assertEquals(NearbyReply.refuse("invalid"), NearbyReply.parse(readFrame(link.input)))
            link.abort()
            assertNull(received.soon())
        }
        val early = Recorder()
        receive(early)
        val link = connect()
        writeFrame(link.output, offer("""[{"name":"a","size":3}]"""))
        early.request.soon()
        link.output.write(1)
        assertEquals("spoke before the answer", NearbyReply.refuse("invalid"), NearbyReply.parse(readFrame(link.input)))
        val silent = receive(Recorder(), waits = NearbyWaits(offer = 300))
        connect()
        assertNull(silent.soon())
    }

    @Test
    fun storageProblemsReachTheSender() {
        val big = source("a", ByteArray(3_000_000))
        for ((problem, reason) in listOf(IllegalStateException() to "storage", NearbyException("space") to "space")) {
            store.problem = problem
            receive(acceptAll())
            assertEquals(NearbyResult(NearbyState.FAILED, reason), send(big).soon())
        }
        assertEquals(listOf("a", "a"), store.discarded)
        store.problem = null
        receive(acceptAll())
        assertEquals("storage", send(NearbySource("a", 5) { throw SecurityException() }).soon().reason)
    }

    @Test
    fun cancelling() {
        val cancelled = NearbyResult(NearbyState.CANCELLED)
        val endless = NearbySource("a", 1L shl 40) { object : java.io.InputStream() {
            override fun read() = 0
            override fun read(b: ByteArray, off: Int, len: Int) = len
        } }
        val asked = Recorder()
        receive(asked)
        val first = NearbyTicket()
        val waiting = send(endless, ticket = first)
        asked.request.soon(); first.cancel()
        assertEquals(cancelled to cancelled, waiting.soon() to asked.end.soon())

        val receiving = acceptAll()
        receive(receiving)
        val second = NearbyTicket()
        val sending = send(endless, ticket = second)
        while (receiving.bytes == 0L) Thread.sleep(5)
        second.cancel()
        assertEquals(cancelled, sending.soon())
        assertEquals(NearbyState.FAILED, receiving.end.soon().state)
        assertEquals(listOf("a"), store.discarded)

        lateinit var third: NearbyTicket
        val stopping = Recorder { third = it; it.answer(true) }
        receive(stopping)
        val stopped = send(endless)
        while (stopping.bytes == 0L) Thread.sleep(5)
        third.cancel()
        assertEquals(cancelled to cancelled, stopped.soon() to stopping.end.soon())
    }

    @Test
    fun wrongDeviceAndDeadPeers() {
        receive(Recorder())
        assertEquals("identity", send(source("a", ByteArray(1)), to = phone.id).soon().reason)

        val stuck = background { nearbyAccept(listener.accept(), desktop).also { readFrame(it.input); writeFrame(it.output, NearbyReply.accept.encode()) } }
        val sending = send(source("a", ByteArray(50_000_000)), waits = NearbyWaits(idle = 500))
        stuck.soon()
        assertEquals("a blocked write ends", NearbyResult(NearbyState.FAILED, "connection"), sending.soon())

        val quiet = background { nearbyAccept(listener.accept(), desktop) }
        assertEquals("timeout", send(source("a", ByteArray(1)), waits = NearbyWaits(reply = 300)).soon().reason)
        quiet.soon()
        listener.close()
        assertEquals("unreachable", send(source("a", ByteArray(1))).soon().reason)
    }
}
