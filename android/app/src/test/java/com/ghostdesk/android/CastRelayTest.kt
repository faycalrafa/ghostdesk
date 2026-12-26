package com.ghostdesk.android

import com.ghostdesk.android.cast.CastAddressClass
import com.ghostdesk.android.cast.CastCache
import com.ghostdesk.android.cast.CastHls
import com.ghostdesk.android.cast.CastServer
import com.ghostdesk.android.cast.CastServerOps
import com.ghostdesk.android.cast.CastSource
import com.ghostdesk.android.cast.castAddressClass
import com.ghostdesk.android.cast.castGet
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.file.Files
import kotlin.concurrent.thread

class CastRelayTest {
    private class Memory(private val data: ByteArray) : CastSource {
        override val id = 1L
        override val size = data.size.toLong()
        override val type = "video/mp4"

        override fun read(offset: Long, into: ByteArray, off: Int, len: Int): Int {
            if (offset >= size) return 0
            val count = minOf(len.toLong(), size - offset).toInt()
            data.copyInto(into, off, offset.toInt(), offset.toInt() + count)
            return count
        }

        override fun close() = Unit
    }

    private val folder = Files.createTempDirectory("cast").toFile()
    private val data = ByteArray(1000) { (it % 251).toByte() }
    private val cache = CastCache(folder, 2)
    private val hls = CastHls { _, _ -> Memory(data) }
    private val server = CastServer(Memory(data), cache, hls, object : CastServerOps {
        override fun asset(name: String) = name.toByteArray()
        override fun clock(place: Int) = "{}"
        override fun state(place: Int, body: String) = Unit
    })
    private val loopback = InetAddress.getByName("127.0.0.1")

    @After
    fun end() {
        server.close()
        hls.close()
        cache.close()
        folder.deleteRecursively()
    }

    private class Answer(val status: Int, val head: String, val body: ByteArray)

    private fun ask(path: String, range: String? = null): Answer = Socket(loopback, server.port).use { socket ->
        val extra = range?.let { "Range: $it\r\n" } ?: ""
        socket.getOutputStream().write("GET $path HTTP/1.1\r\nHost: h\r\n$extra\r\n".toByteArray())
        val all = socket.getInputStream().readBytes()
        val text = String(all, Charsets.ISO_8859_1)
        val end = text.indexOf("\r\n\r\n")
        Answer(text.substring(9, 12).toInt(), text.substring(0, end), all.copyOfRange(end + 4, all.size))
    }

    @Test
    fun rangesAreServedAndWrongOnesRefused() {
        val token = server.add(loopback)!!.first
        val first = ask("/c/$token/media", "bytes=0-9")
        assertEquals(206, first.status)
        assertTrue(first.body.contentEquals(data.copyOfRange(0, 10)))
        assertTrue("Content-Range: bytes 0-9/1000" in first.head)
        val suffix = ask("/c/$token/media", "bytes=-10")
        assertEquals(206, suffix.status)
        assertTrue(suffix.body.contentEquals(data.copyOfRange(990, 1000)))
        for (wrong in listOf("bytes=1000-", "bytes=5-2", "bytes=0-1,4-5", "bytes=-0", "chars=0-1", "bytes=abc")) {
            assertEquals(wrong, 416, ask("/c/$token/media", wrong).status)
        }
    }

    @Test
    fun onlyTheTokenFromItsAddressGetsIn() {
        val token = server.add(loopback)!!.first
        val elsewhere = server.add(InetAddress.getByName("10.9.8.7"))!!.first
        val unbound = server.add(null)!!.first
        assertEquals(200, ask("/c/$token/media").status)
        val wrong = (if (token[0] == '0') "1" else "0") + token.drop(1)
        assertEquals(403, ask("/c/$wrong/media").status)
        assertEquals(403, ask("/c/$elsewhere/media").status)
        assertEquals(403, ask("/c/$unbound/media").status)
        assertEquals(403, ask("/c/abc/media").status)
        assertEquals(404, ask("/media").status)
    }

    @Test
    fun aSixthReceiverIsRefused() {
        repeat(5) { assertNotNull(server.add(loopback)) }
        assertNull(server.add(loopback))
    }

    @Test
    fun protectedPlaylistsAreSeen() {
        assertTrue(CastHls.drm("#EXTM3U\n#EXT-X-KEY:METHOD=SAMPLE-AES-CTR,URI=\"skd://k\"\n"))
        assertTrue(CastHls.drm("#EXTM3U\n#EXT-X-SESSION-KEY:KEYFORMAT=\"urn:uuid:EDEF8BA9-79D6-4ACE-A3C8-27DCD51D21ED\"\n"))
        assertFalse(CastHls.drm("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"k\"\n"))
    }

    @Test
    fun aRewrittenPlaylistHasOnlyNumbers() {
        val text = "#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"key\"\n#EXT-X-DATERANGE:X=\"http://x/y\"\n" +
            "#EXTINF:4,\nseg1.ts\n#EXTINF:4,\nhttp://other.example/seg2.ts\n#EXTINF:4,\nseg1.ts\n#EXTINF:4,\ndata:x\n"
        assertEquals("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"p/1\"\n#EXTINF:4,\np/2\n#EXTINF:4,\np/3\n" +
                         "#EXTINF:4,\np/2\n#EXTINF:4,\np/0\n",
                     hls.rewrite(text, "http://a.example/dir/list.m3u8", false, "p/"))
    }

    @Test
    fun aRedirectToLoopbackIsRefused() {
        val public = InetAddress.getByName("127.0.0.2")
        var reached = 0
        ServerSocket(0).use { home ->
            thread(isDaemon = true) { runCatching { home.accept().use { reached++ } } }
            ServerSocket(0, 1, public).use { outside ->
                thread(isDaemon = true) {
                    runCatching {
                        outside.accept().use {
                            it.getInputStream().read(ByteArray(4096))
                            it.getOutputStream().write(("HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:" +
                                "${home.localPort}/x\r\nContent-Length: 0\r\n\r\n").toByteArray())
                        }
                    }
                }
                val answer = castGet("http://127.0.0.2:${outside.localPort}/", false, null, { false }) {
                    if (it == public) CastAddressClass.PUBLIC else castAddressClass(it)
                }
                assertNull(answer)
                assertEquals(0, reached)
            }
        }
    }
}
