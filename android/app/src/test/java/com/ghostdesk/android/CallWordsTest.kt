package com.ghostdesk.android

import com.ghostdesk.android.call.captureSize
import com.ghostdesk.android.call.CallBridge
import com.ghostdesk.android.call.callEndWords
import com.ghostdesk.android.call.candidateOf
import com.ghostdesk.android.call.preferredCodecs
import com.ghostdesk.android.reach.ReachService
import com.ghostdesk.android.reach.ReachWire
import com.ghostdesk.android.ui.live.pictureAt
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.util.concurrent.Executors
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/** What a call says, and what passes through it: the parts that need no two sides. */
class CallWordsTest {
    private fun id(n: Int) = "%032x".format(n)

    @Test
    fun letterBoxes() {
        fun at(picW: Int, picH: Int, x: Float, y: Float) = pictureAt(800f, 800f, picW, picH, x, y)
        assertEquals(0 to 0, at(1920, 1080, 0f, 175f)) // bars of 175 above and below
        assertEquals(32768 to 32768, at(1920, 1080, 400f, 400f))
        assertEquals(65535 to 65535, at(1920, 1080, 800f, 625f))
        assertNull(at(1920, 1080, 400f, 170f))
        assertNull(at(1920, 1080, 400f, 630f))
        assertEquals(0 to 0, at(720, 1600, 220f, 0f)) // bars of 220 left and right
        assertEquals(65535 to 65535, at(720, 1600, 580f, 800f))
        assertNull(at(720, 1600, 100f, 400f))
        assertNull(at(720, 1600, 700f, 400f))
        assertNull(at(0, 0, 1f, 1f))
        assertEquals(1280 to 720, captureSize(1920, 1080))
        assertEquals(576 to 1280, captureSize(1080, 2400))
        assertEquals(720 to 1280, captureSize(720, 1280))
    }

    @Test
    fun wordsAndCandidates() {
        assertEquals("candidate:lo 1 udp 1 192.168.1.2 5000 typ host", candidateOf("192.168.1.2", 5000))
        assertEquals("Ada did not answer.", callEndWords("timeout", "Ada", false))
        assertEquals("Ada declined.", callEndWords("declined", "Ada", false))
        assertEquals("Ada is in another call.", callEndWords("busy", "Ada", false))
        assertEquals("No direct way to Ada. A computer in node mode would help.", callEndWords("unreachable", "Ada", false))
        assertEquals("The connection was lost.", callEndWords("connection", "Ada", true))
        for (why in listOf("off", "hidden", "unpaired", "old")) assertEquals("Ada cannot be called.", callEndWords(why, "Ada", false))
        for (why in listOf("ended", "taken")) assertEquals("", callEndWords(why, "Ada", false))
        assertEquals("", callEndWords("timeout", "Ada", true))
        val codecs = listOf("video/VP9" to "", "video/rtx" to "", "video/VP8" to "", "video/H264" to "640c1f", "video/H264" to "42e01f")
        assertEquals(
            listOf("video/H264" to "42e01f", "video/VP8" to "", "video/rtx" to ""),
            preferredCodecs(codecs, { it.first }, { it.second })
        )
    }

    /** The datagrams of a call through two `reach` services over a channel in memory, between real sockets. */
    @Test
    fun datagramsPassThroughReach() {
        class Node(val id: String) {
            lateinit var service: ReachService
        }
        val near = Node(id(1))
        val far = Node(id(2))
        for (node in listOf(near, far)) node.service = ReachService(
            { node.id }, { true }, { false }, { false }, { true }, { emptyList() }, { emptyList() }, { _, _, _ -> false },
            { _, _ -> }, { _, _ -> null }
        ) {}
        class Pipe(private val to: Node) : ReachWire {
            lateinit var back: Pipe
            val inbox = Executors.newSingleThreadExecutor()
            override val backlog = 0
            override fun send(kind: Int, data: ByteArray): Boolean {
                val copy = data.copyOf()
                inbox.execute { to.service.packet(back, kind, copy) }
                return true
            }

            override fun close(why: String) = Unit
        }
        val toFar = Pipe(far)
        val toNear = Pipe(near)
        toFar.back = toNear
        toNear.back = toFar
        val args = buildJsonObject { put("v", 1); put("node", false); put("all", true) }
        near.service.attach(toFar, far.id, "Far", "", "phone", false, args)
        far.service.attach(toNear, near.id, "Near", "", "phone", true, args)

        val a = CallBridge(near.service, far.id)
        val b = CallBridge(far.service, near.id)
        near.service.onDatagram = { from, data -> if (from == far.id) a.give(data) }
        far.service.onDatagram = { from, data -> if (from == near.id) b.give(data) }
        fun target(bridge: CallBridge) = bridge.candidate.split(" ").let { InetAddress.getByName(it[4]) to it[5].toInt() }
        val one = DatagramSocket().apply { soTimeout = 5_000 }
        val two = DatagramSocket().apply { soTimeout = 5_000 }
        try {
            fun send(from: DatagramSocket, to: CallBridge, data: ByteArray) =
                target(to).let { (host, port) -> from.send(DatagramPacket(data, data.size, host, port)) }
            val buffer = DatagramPacket(ByteArray(2048), 2048)
            send(two, b, "here".toByteArray()) // the bridge learns where its side is
            Thread.sleep(200)
            repeat(1000) { n ->
                val data = ByteArray(100) { (n + it).toByte() }
                send(one, a, data)
                two.receive(buffer)
                assertArrayEquals(data, buffer.data.copyOf(buffer.length))
            }
            send(two, b, "back".toByteArray())
            one.receive(buffer)
            assertEquals("back", String(buffer.data, 0, buffer.length))
        } finally {
            a.stop()
            b.stop()
            one.close()
            two.close()
            toFar.inbox.shutdownNow()
            toNear.inbox.shutdownNow()
        }
    }
}
