package com.ghostdesk.android

import com.ghostdesk.android.clip.CLIP_PICTURE_MAX
import com.ghostdesk.android.clip.CLIP_TEXT_MAX
import com.ghostdesk.android.clip.ClipService
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.receiveFiles
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

private const val QUIET = 2_000L

private fun <T> LinkedBlockingQueue<T>.next(): T = checkNotNull(poll(20, TimeUnit.SECONDS)) { "nothing came" }

/** A device that sends by itself, as it likes. */
private class Bare(override val name: String = "clip") : NearbyServiceHandler {
    @Volatile var send: ByteArray? = null // null: says nothing and stays
    @Volatile var end = true
    val answers = LinkedBlockingQueue<String>()
    override fun judge(ask: NearbyServiceAsk) = NearbyVerdict.LetIn()
    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        val data = send ?: return
        for (at in data.indices step 65_536) channel.send(0xA0, data.copyOfRange(at, minOf(data.size, at + 65_536)))
        if (end) channel.send(buildJsonObject { put("t", "end") })
    }
    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (kind != NearbyPacket.JSON) return
        val text = String(data)
        answers.add(if ("\"no\"" in text) text.substringAfter("\"why\":\"").substringBefore('"') else "set")
        channel.close("ended")
    }
    override fun onClose(channel: NearbyChannel, reason: String) { if (reason != "ended") answers.add(reason) }
}

/** The clipboard of own devices, between peers on loopback; the clipboard is faked. */
class ClipTest {
    private val here = InetAddress.getByName("127.0.0.1")
    private val written = CopyOnWriteArrayList<Pair<String, ByteArray>>()
    @Volatile private var broken = false

    private inner class Side(val name: String) {
        val id = testIdentity()
        val listener = ServerSocket(0, 50, here)
        val own = CopyOnWriteArrayList<String>()
        val friends = CopyOnWriteArrayList<String>()
        val services = NearbyServices(
            { name }, { "" }, { device, _, _ -> nearbyConnect(here, device.port, device.id, id) },
            { peer -> if (peer in own) NearbyPaired(peer, "Known", "phone", 0) else null }, { false }, { true }, { true },
            friend = { it in friends }
        )
        val device get() = NearbyDevice(id.id, name, "phone", here, listener.localPort)

        init {
            val guard = NearbyGuard()
            background {
                while (true) {
                    val socket = listener.accept()
                    background {
                        val visit = guard.enter(socket.inetAddress, socket.localAddress)!!
                        receiveFiles(socket, visit, id, { true }, MemoryStore(), Recorder(), services = services)
                    }
                }
            }
        }

        fun clip() = ClipService(services, { type, data, _ ->
            !broken && written.add(type to data.copyOf())
        }, { it in own }, QUIET).also { services.register(it) }
    }

    private val a = Side("clip-a")
    private val b = Side("clip-b")
    private val o = Side("clip-o") // own, without the service
    private val d = Side("clip-d") // own, bare
    private val f = Side("clip-f") // friend
    private val e = Side("clip-e") // stranger
    private val mine = a.clip()
    private val other = b.clip()
    private val bare = listOf(d, f, e).associateWith { side -> Bare().also { side.services.register(it) } }

    init {
        for (side in listOf(b, o, d)) {
            a.own.add(side.id.id)
            side.own.add(a.id.id)
        }
        b.own.add(o.id.id)
        o.own.add(b.id.id)
        a.friends.add(f.id.id)
        f.friends.add(a.id.id)
    }

    @After
    fun close() {
        for (side in listOf(a, b, o, d, f, e)) {
            side.services.closeAll()
            side.listener.close()
        }
    }

    private fun send(to: Side, type: String, data: ByteArray): String {
        val done = LinkedBlockingQueue<String>()
        other.send(to.device, type, data) { done.add(it) }
        return done.next()
    }

    private fun open(side: Side, type: String, size: Int) {
        val args: JsonObject = buildJsonObject {
            put("v", 1)
            put("type", type)
            put("size", size)
        }
        assertEquals(null, side.services.open(a.device, "clip", args) { channel, why -> if (channel == null) bare[side]!!.answers.add(why) })
    }

    /** Asks `a` from a bare device and returns what comes back: "set" or why not. */
    private fun asks(side: Side, type: String, size: Int, data: ByteArray, end: Boolean = true): String {
        bare[side]!!.send = data
        bare[side]!!.end = end
        open(side, type, size)
        return bare[side]!!.answers.next()
    }

    private val png = byteArrayOf(-119, 80, 78, 71, 13, 10, 26, 10)

    private fun picture(size: Int, magic: ByteArray) = ByteArray(size) { (it * 31).toByte() }.also { magic.copyInto(it) }

    @Test
    fun textAndPicturesArrive() {
        val text = "h\u00e9llo\nworld \uD83D\uDCCB".toByteArray()
        assertEquals("", send(a, "text/plain", text))
        assertEquals("text/plain", written.last().first)
        assertArrayEquals(text, written.last().second)
        val long = ByteArray(CLIP_TEXT_MAX) { 'x'.code.toByte() }
        assertEquals("", send(a, "text/plain", long))
        assertArrayEquals(long, written.last().second)
        assertEquals("limit", send(a, "text/plain", ByteArray(CLIP_TEXT_MAX + 1) { 1 }))
        assertEquals("empty", send(a, "text/plain", ByteArray(0)))

        val big = picture(CLIP_PICTURE_MAX, png)
        assertEquals("", send(a, "image/png", big))
        assertArrayEquals(big, written.last().second)
        assertEquals("limit", send(a, "image/png", picture(CLIP_PICTURE_MAX + 1, png)))
        val jpeg = picture(1000, byteArrayOf(-1, -40, -1, -32))
        assertEquals("", send(a, "image/jpeg", jpeg))
        assertEquals("image/jpeg", written.last().first)
        assertEquals("invalid", send(a, "image/png", jpeg))

        broken = true
        assertEquals("unavailable", send(a, "text/plain", "a".toByteArray()))
        broken = false
        assertEquals("unsupported", send(o, "text/plain", "a".toByteArray()))
    }

    @Test
    fun othersAndWrongContentAreRefused() {
        val one = "a".toByteArray()
        assertEquals("unpaired", asks(f, "text/plain", 1, one))
        assertEquals("unpaired", asks(e, "text/plain", 1, one))
        assertEquals("invalid", asks(d, "text/html", 1, one))
        assertEquals("invalid", asks(d, "text/plain", 0, one))
        assertEquals("limit", asks(d, "text/plain", CLIP_TEXT_MAX + 1, one))
        assertEquals("limit", asks(d, "image/png", CLIP_PICTURE_MAX + 1, one))
        assertEquals("invalid", asks(d, "text/plain", 3, byteArrayOf(97, 0, 98)))
        assertEquals("invalid", asks(d, "text/plain", 2, byteArrayOf(-61, 40)))
        assertEquals("invalid", asks(d, "text/plain", 2, "abc".toByteArray())) // more than said
        assertEquals("invalid", asks(d, "text/plain", 3, "ab".toByteArray())) // less
        assertEquals("invalid", asks(d, "image/jpeg", 100, ByteArray(100) { 121 })) // wrong magic
        assertTrue(written.isEmpty())
        assertEquals("set", asks(d, "text/plain", 2, "ok".toByteArray()))
        assertEquals("ok", String(written.single().second))
    }

    @Test
    fun oneAtATimeForEachDeviceAndTheQuietOneEnds() {
        bare[d]!!.send = null
        open(d, "text/plain", 1)
        Thread.sleep(300)
        val second = LinkedBlockingQueue<String>()
        assertEquals(null, d.services.open(a.device, "clip", buildJsonObject {
            put("v", 1)
            put("type", "text/plain")
            put("size", 1)
        }) { channel, why -> if (channel == null) second.add(why) })
        assertEquals("busy", second.next())
        assertEquals("", send(a, "text/plain", "other".toByteArray())) // another device is not held up
        assertEquals("quiet", bare[d]!!.answers.next())
        assertEquals("set", asks(d, "text/plain", 1, "a".toByteArray()))
    }

    @Test
    fun noPictureOverBluetooth() {
        fun judged(type: String) = mine.judge(
            NearbyServiceAsk(
                b.id.id, "Pixel", "", "phone", "", NearbyRelation.OWN, false,
                buildJsonObject {
                    put("v", 1)
                    put("type", type)
                    put("size", 8)
                },
                overBluetooth = true
            )
        )
        assertEquals(NearbyVerdict.TurnAway("limit"), judged("image/png"))
        assertTrue(judged("text/plain") is NearbyVerdict.LetIn)
    }
}
