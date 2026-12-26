package com.ghostdesk.android

import com.ghostdesk.android.nearby.NEARBY_IDLE_MS
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.receiveFiles
import java.net.InetAddress
import java.net.ServerSocket
import java.nio.ByteBuffer
import java.util.concurrent.CountDownLatch
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

private fun <T> LinkedBlockingQueue<T>.next(): T = checkNotNull(poll(20, TimeUnit.SECONDS)) { "nothing came" }

private class Service(override val name: String = "chat") : NearbyServiceHandler {
    @Volatile var verdict: NearbyVerdict = NearbyVerdict.LetIn()
    @Volatile var hold: CountDownLatch? = null
    @Volatile var judged = 0
    @Volatile override var quietMs = 0L
    val opened = LinkedBlockingQueue<Pair<NearbyChannel, NearbyServiceAsk>>()
    val packets = LinkedBlockingQueue<ByteArray>()
    val closed = LinkedBlockingQueue<String>()
    override fun judge(ask: NearbyServiceAsk) = verdict.also { judged++ }
    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) { opened.add(channel to ask) }
    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        hold?.await(20, TimeUnit.SECONDS)
        packets.add(data)
    }
    override fun onClose(channel: NearbyChannel, reason: String) { closed.add(reason) }
}

class NearbyChannelTest {
    private val here = InetAddress.getByName("127.0.0.1")
    private val listener = ServerSocket(0, 50, here)
    private val askerId = testIdentity()
    private val hostId = testIdentity()
    private val guard = NearbyGuard()
    private val asking = Service()
    private val hosting = Service()

    @Volatile private var paired = false
    @Volatile private var visible = true

    private fun services(service: Service, idleMs: Long = NEARBY_IDLE_MS) = NearbyServices(
        { "Desk" }, { "" },
        { device, _, _ -> nearbyConnect(here, device.port, device.id, askerId) },
        { id -> if (paired) NearbyPaired(id, "Known", "phone", 0) else null }, { false }, { true }, { visible }, idleMs = idleMs
    ).also { it.register(service) }

    @Volatile private var asker = services(asking)
    @Volatile private var host = services(hosting)
    private val device = NearbyDevice(hostId.id, "Host", "phone", here, listener.localPort)

    init {
        background {
            while (true) {
                val socket = listener.accept()
                background {
                    val visit = guard.enter(socket.inetAddress, socket.localAddress)!!
                    receiveFiles(socket, visit, hostId, { visible }, MemoryStore(), Recorder(), services = host)
                }
            }
        }
    }

    @After
    fun close() {
        asker.closeAll()
        host.closeAll()
        listener.close()
    }

    private val results = LinkedBlockingQueue<Pair<NearbyChannel?, String>>()

    private fun ask(ticket: NearbyTicket = NearbyTicket(), service: String = "chat") =
        assertNull(asker.open(device, service, ticket = ticket) { channel, why -> results.add(channel to why) })

    private fun open(): Pair<NearbyChannel, NearbyChannel> {
        ask()
        val mine = results.next().first!!
        return mine to hosting.opened.next().first
    }

    @Test
    fun opensAndCarriesBothWays() {
        hosting.verdict = NearbyVerdict.LetIn(buildJsonObject { put("x", 1) })
        val (mine, theirs) = open()
        assertTrue(mine.send(2, byteArrayOf(1, 2)))
        assertEquals(listOf<Byte>(1, 2), hosting.packets.next().toList())
        assertTrue(theirs.send(JsonObject(mapOf("t" to kotlinx.serialization.json.JsonPrimitive("hi")))))
        assertEquals("""{"t":"hi"}""", String(asking.packets.next()))
        assertTrue(host.busy.value)
        mine.close("done")
        assertEquals("done", hosting.closed.next())
        assertEquals("done", asking.closed.next())
        assertFalse(mine.open.value)
        assertFalse(mine.send(2, byteArrayOf(1)))
    }

    @Test
    fun refusals() {
        hosting.verdict = NearbyVerdict.TurnAway("off")
        ask()
        assertEquals(null to "off", results.next())
        asker.register(Service("walkie"))
        ask(service = "walkie")
        assertEquals(null to "unavailable", results.next())
        visible = false
        ask()
        assertEquals(null to "hidden", results.next())
        assertEquals("That service is not available.", asker.open(device, "cast"))
    }

    private fun prompt() = run {
        val end = System.nanoTime() + 20_000_000_000
        while (host.prompts.value.isEmpty() && System.nanoTime() < end) Thread.sleep(10)
        host.prompts.value.single()
    }

    @Test
    fun asksTheOwnerAndJudgesAgain() {
        hosting.verdict = NearbyVerdict.AskOwner
        ask()
        val first = prompt()
        assertEquals("Desk", first.peer.name)
        assertTrue(host.answer(first.id, true))
        assertFalse(host.answer(first.id, true))
        results.next().first!!.close()
        assertEquals(2, hosting.judged)
        ask()
        assertTrue(host.answer(prompt().id, false))
        assertEquals(null to "declined", results.next())
        val ticket = NearbyTicket()
        ask(ticket)
        prompt()
        ticket.cancel()
        assertEquals(null to "cancelled", results.next())
    }

    @Test
    fun keepsTheOrderOfManyPackets() {
        val (mine, _) = open()
        for (batch in 0 until 10) {
            for (i in 0 until 200) assertTrue(mine.send(2, ByteBuffer.allocate(4).putInt(batch * 200 + i).array()))
            for (i in 0 until 200) assertEquals(batch * 200 + i, ByteBuffer.wrap(hosting.packets.next()).int)
        }
    }

    @Test
    fun overflowDropsOrEnds() {
        val held = CountDownLatch(1)
        hosting.hold = held
        val (mine, _) = open()
        val big = ByteArray(200_000)
        repeat(200) { mine.send(2, big, droppable = true) }
        assertTrue(mine.open.value)
        var sent = 0
        while (mine.send(2, big) && sent < 200) sent++
        assertFalse(mine.open.value)
        assertEquals("slow", asking.closed.next())
        held.countDown()
    }

    /** Whether the writer takes all that waits, soon. */
    private fun drains(channel: NearbyChannel): Boolean {
        repeat(300) {
            if (channel.backlog == 0) return true
            Thread.sleep(1)
        }
        return false
    }

    @Test
    fun onlyTheNewestDroppablePacketsWait() {
        val held = CountDownLatch(1)
        hosting.hold = held // the peer does not read
        val (mine, _) = open()
        var fillers = 0
        do {
            assertTrue(fillers++ < 1000 && mine.send(2, ByteArray(65_536)))
        } while (drains(mine))
        assertTrue(mine.send(2, byteArrayOf(7))) // must arrive
        for (i in 0 until 200) assertTrue(mine.send(2, ByteBuffer.allocate(4).putInt(i).array(), droppable = true))
        held.countDown()
        repeat(fillers) { assertEquals(65_536, hosting.packets.next().size) }
        assertEquals(listOf<Byte>(7), hosting.packets.next().toList())
        for (i in 188 until 200) assertEquals(i, ByteBuffer.wrap(hosting.packets.next()).int)
        assertNull(hosting.packets.poll(200, TimeUnit.MILLISECONDS))
    }

    @Test
    fun pingsDoNotKeepAQuietChannel() {
        asking.quietMs = 200
        hosting.quietMs = 200
        asker = services(asking, idleMs = 450) // a ping every 150 ms
        host = services(hosting, idleMs = 450)
        var since = System.nanoTime()
        open()
        assertEquals("quiet", asking.closed.next())
        assertEquals("quiet", hosting.closed.next())
        assertTrue(System.nanoTime() - since >= 200_000_000)
        val (mine, _) = open()
        since = System.nanoTime()
        while (System.nanoTime() - since < 1_000_000_000) {
            assertTrue(mine.send(2, byteArrayOf(1)))
            Thread.sleep(100)
        }
        assertTrue(mine.open.value)
        assertEquals("quiet", asking.closed.next())
        assertEquals("quiet", hosting.closed.next())
    }

    @Test
    fun aDroppedOrUnpairedDeviceIsGoneWithinASecond() {
        open()
        var since = System.nanoTime()
        host.dropDevice(askerId.id)
        assertEquals("unpaired", asking.closed.next())
        assertEquals("unpaired", hosting.closed.next())
        assertTrue(System.nanoTime() - since < 1_500_000_000)
        paired = true
        open()
        since = System.nanoTime()
        paired = false
        assertEquals("unpaired", asking.closed.next())
        assertEquals("unpaired", hosting.closed.next())
        assertTrue(System.nanoTime() - since < 1_500_000_000)
    }
}
