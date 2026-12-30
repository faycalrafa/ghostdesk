package com.ghostdesk.android

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.data.parseSettings
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.reach.NetHost
import com.ghostdesk.android.reach.NetHub
import com.ghostdesk.android.reach.NetKnown
import com.ghostdesk.android.reach.NetNetworks
import com.ghostdesk.android.reach.NetPipe
import com.ghostdesk.android.reach.NetPlan
import com.ghostdesk.android.reach.NetRecord
import com.ghostdesk.android.reach.RelayClient
import com.ghostdesk.android.reach.WS_PING
import com.ghostdesk.android.reach.WS_TEXT
import com.ghostdesk.android.reach.WsReader
import com.ghostdesk.android.reach.netCode
import com.ghostdesk.android.reach.netFold
import com.ghostdesk.android.reach.netPlan
import com.ghostdesk.android.reach.netRelayUrl
import com.ghostdesk.android.reach.wsFrame
import java.io.ByteArrayInputStream
import java.io.File
import java.io.IOException
import java.net.DatagramSocket
import java.net.Socket
import java.util.concurrent.atomic.AtomicInteger
import kotlinx.serialization.json.JsonObject
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class NetTest {
    /** A frame as a server sends it: not masked. */
    private fun served(first: Int, body: ByteArray): ByteArray {
        val length = if (body.size < 126) byteArrayOf(body.size.toByte())
        else byteArrayOf(126, (body.size shr 8).toByte(), body.size.toByte())
        return byteArrayOf(first.toByte()) + length + body
    }

    private fun reader(vararg frames: ByteArray) = WsReader(ByteArrayInputStream(frames.fold(ByteArray(0)) { a, b -> a + b }))

    @Test
    fun framesOfAClientAreMasked() {
        val mask = byteArrayOf(1, 2, 3, 4)
        for (size in listOf(5, 200, 70_000)) {
            val data = ByteArray(size) { it.toByte() }
            val frame = wsFrame(WS_TEXT, data, mask)
            val head = if (size < 126) 2 else if (size <= 0xFFFF) 4 else 10
            assertEquals(head + 4 + size, frame.size)
            assertEquals(0x81, frame[0].toInt() and 0xFF)
            assertTrue(frame[1].toInt() and 0x80 != 0)
            assertArrayEquals(data, ByteArray(size) { (frame[head + 4 + it].toInt() xor mask[it and 3].toInt()).toByte() })
        }
    }

    @Test
    fun fragmentsAreJoinedAndAPingComesBetween() {
        val long = ByteArray(300) { 7 }
        val from = reader(
            served(0x01, "hel".toByteArray()), served(0x89, ByteArray(1)), served(0x80, "lo".toByteArray()), served(0x81, long)
        )
        assertEquals(WS_PING, from.read().first)
        assertEquals("hello", String(from.read().second))
        assertArrayEquals(long, from.read().second)
        assertThrows(IOException::class.java) { from.read() }
    }

    @Test
    fun badFramesEndTheConnection() {
        val masked = wsFrame(WS_TEXT, ByteArray(3), ByteArray(4))
        val huge = byteArrayOf(0x81.toByte(), 127, 0, 0, 0, 0, 0, 16, 0, 0)
        for (bad in listOf(masked, huge, served(0x80, ByteArray(1)), served(0xC1, ByteArray(1)))) {
            assertThrows(IOException::class.java) { reader(bad).read() }
        }
    }

    @Test
    fun whatMayRunFollowsBatteryAndData() {
        assertEquals(NetPlan(false), netPlan(foreground = true, wifi = true, metered = false, on = false))
        val open = netPlan(true, wifi = true, metered = false, on = true)
        assertEquals(listOf(4, true, true, true), listOf(open.relays, open.dht, open.publish, open.knockItem))
        assertEquals(4 * 60_000L, open.pingMs)
        val mobile = netPlan(true, wifi = false, metered = true, on = true)
        assertEquals(listOf(4, true, true, false), listOf(mobile.relays, mobile.dht, mobile.publish, mobile.knockItem))
        assertEquals(9 * 60_000L, mobile.pingMs)
        val closed = netPlan(false, wifi = true, metered = false, on = true)
        assertEquals(listOf(2, false, true, false), listOf(closed.relays, closed.dht, closed.publish, closed.knockItem))
        for (metered in listOf(netPlan(false, false, true, true), netPlan(false, true, true, true))) {
            assertEquals(listOf(2, false, false, false), listOf(metered.relays, metered.dht, metered.publish, metered.knockItem))
        }
    }

    @Test
    fun switchedOffThereIsNoThreadNoWatchAndNoRelay() {
        for ((enabled, user) in listOf(false to "zoe", true to "")) {
            val used = AtomicInteger()
            val host = object : NetHost {
                override val dir = File("unused")
                override fun id(): String = error("not asked")
                override fun publicKey(): ByteArray = error("not asked")
                override fun sign(message: ByteArray): ByteArray = error("not asked")
                override fun name() = ""
                override fun user() = user
                override fun who() = NearbyWho.EVERYONE
                override fun enabled() = enabled
                override fun relayList() = emptyList<String>()
                override fun known() = emptyList<NetKnown>()
                override fun friendly(id: String) = false
                override fun blocked(id: String) = false
                override fun listed() = emptyList<NearbyDevice>()
                override fun nodes() = emptyList<String>()
                override fun link(id: String, name: String, user: String, socket: Socket) = Unit
                override fun incoming(socket: Socket, id: String) = Unit
                override fun met(id: String) = Unit
                override fun received(job: String, data: ByteArray): Pair<List<String>, String>? = null
                override fun done(json: JsonObject) = Unit
            }
            val networks = object : NetNetworks {
                override fun watch(changed: (Boolean, Boolean, (DatagramSocket) -> Unit) -> Unit): () -> Unit {
                    used.incrementAndGet()
                    return {}
                }
            }
            val net = NetHub(host, networks, { url, ping, opened, message, changed ->
                used.incrementAndGet()
                RelayClient(url, ping, opened, message, changed)
            })
            val before = netThreads().toSet()
            net.update(foreground = true, running = true)
            Thread.sleep(300)
            assertEquals(emptyList<Thread>(), netThreads() - before) // threads of another test may still be ending
            assertEquals(0, used.get())
            assertEquals(if (enabled) "offline" else "off", net.state.value.state)
            assertFalse(net.want("0".repeat(32)))
            assertFalse(net.mail("0".repeat(64), listOf("0".repeat(32)), ByteArray(10)))
        }
    }

    @Test
    fun theSwitchIsOnByDefault() {
        assertTrue(parseSettings("{}").internet)
        assertTrue(parseSettings("""{"internet":true,"internetRelays":["wss://a.example"]}""").internet)
    }

    @Test
    fun relayAddressesAndCodes() {
        for (good in listOf("wss://relay.example", "wss://10.0.0.1:444/path")) assertTrue(good, netRelayUrl(good))
        for (bad in listOf("ws://relay.example", "https://a", "wss://", "wss://a b", "wss://u@a", "wss://a:70000")) {
            assertFalse(bad, netRelayUrl(bad))
        }
        assertEquals("0123456789abcdef", netCode("0123-4567-89AB-cdef"))
        assertEquals(null, netCode("0123"))
        assertEquals("zoé É", netFold("Zoé É"))
    }

    @Test
    fun aRecordIsLaidOutAsTheCSideReadsIt() {
        val linkNonce = ByteArray(8) { (it + 10).toByte() }
        val record = NetRecord(
            "ways", ByteArray(8) { it.toByte() }, "a".repeat(32), ByteArray(65) { 4 }, 1_800_000_000,
            listOf(byteArrayOf(10, 0, 0, 1, 29, 21)), listOf("b".repeat(32)), "Zoé", "zoe", 1, linkNonce
        )
        val packed = record.pack()
        assertEquals(451, packed.size)
        val read = NetRecord.unpack(packed)!!
        assertEquals(listOf("ways", "a".repeat(32), "Zoé", "zoe"), listOf(read.t, read.id, read.name, read.user))
        assertEquals(1_800_000_000, read.at)
        assertArrayEquals(record.endpoints.single(), read.endpoints.single())
        assertEquals(record.nodes, read.nodes)
        assertEquals(1, read.w)
        assertArrayEquals(linkNonce, read.l)
    }

    @Test
    fun aStreamAsASocket() {
        val pipe = NetPipe {}
        pipe.put("abc".toByteArray())
        assertEquals('a'.code, pipe.socket.getInputStream().read())
        pipe.socket.getOutputStream().write("hello".toByteArray())
        pipe.keep(2)
        assertEquals("llo", String(pipe.pending()!!))
        pipe.sent()
        assertEquals(null, pipe.pending())
        pipe.end()
        assertEquals('b'.code, pipe.socket.getInputStream().read())
        assertThrows(IOException::class.java) { pipe.socket.getOutputStream().write(1) }
    }

    private fun netThreads() = Thread.getAllStackTraces().keys.filter { it.name == "net" || it.name.startsWith("net-") }
}
