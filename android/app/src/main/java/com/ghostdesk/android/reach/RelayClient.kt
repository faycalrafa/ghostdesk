package com.ghostdesk.android.reach

import java.io.DataInputStream
import java.io.IOException
import java.io.InputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URI
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.Base64
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import javax.net.ssl.HostnameVerifier
import javax.net.ssl.HttpsURLConnection
import javax.net.ssl.SSLSocket
import javax.net.ssl.SSLSocketFactory
import kotlin.concurrent.thread

/* The relays' WebSocket (RFC 6455) over TLS, as linux/src/net/gd_net_ws.c: text, masked, ping, fragments. */

internal const val WS_TEXT = 1
internal const val WS_BINARY = 2
internal const val WS_CLOSE = 8
internal const val WS_PING = 9
internal const val WS_PONG = 10
internal const val WS_MESSAGE_MAX = 128 * 1024
private const val OPEN_MS = 15_000
private const val FIRST_RETRY_MS = 5_000L
private const val LONGEST_RETRY_MS = 10 * 60_000L
private const val QUEUE_MAX = 64
private const val HEAD_MAX = 4096

/** "wss://host[:port][/path]" */
fun netRelayUrl(url: String): Boolean = url.length < 256 && url.all { it.code in 0x21..0x7E } && runCatching {
    val u = URI(url)
    u.scheme == "wss" && !u.host.isNullOrEmpty() && u.userInfo == null && u.fragment == null &&
        (u.port == -1 || u.port in 1..65535)
}.getOrDefault(false)

/** One masked frame, as a client sends it. */
internal fun wsFrame(opcode: Int, data: ByteArray, mask: ByteArray): ByteArray {
    val n = data.size
    val extra = if (n < 126) 0 else if (n <= 0xFFFF) 2 else 8
    val out = ByteArray(2 + extra + 4 + n)
    out[0] = (0x80 or opcode).toByte()
    out[1] = (0x80 or if (extra == 0) n else if (extra == 2) 126 else 127).toByte()
    for (i in 0 until extra) out[2 + i] = (n.toLong() ushr (8 * (extra - 1 - i))).toByte()
    mask.copyInto(out, 2 + extra, 0, 4)
    for (i in 0 until n) out[6 + extra + i] = (data[i].toInt() xor mask[i and 3].toInt()).toByte()
    return out
}

/** The next message of a server, its fragments joined; a ping or close comes between as its own. */
internal class WsReader(input: InputStream) {
    private val input = DataInputStream(input)
    private var parts = ByteArray(0)
    private var started = false
    private var currentOp = 0

    fun read(): Pair<Int, ByteArray> {
        while (true) {
            val first = input.readUnsignedByte()
            val second = input.readUnsignedByte()
            if (second and 0x80 != 0 || first and 0x70 != 0) throw IOException("A bad frame") // a server does not mask
            var length = (second and 0x7F).toLong()
            if (length == 126L) length = input.readUnsignedShort().toLong()
            else if (length == 127L) length = input.readLong()
            if (length < 0 || length > WS_MESSAGE_MAX) throw IOException("A frame is too large")
            val body = ByteArray(length.toInt()).also(input::readFully)
            val opcode = first and 0x0F
            if (opcode >= WS_CLOSE) {
                if (length > 125) throw IOException("A bad frame")
                return opcode to body
            }
            val isData = opcode == WS_TEXT || opcode == WS_BINARY
            if ((opcode != 0 && !isData) || (isData == started)) throw IOException("A bad fragment")
            if (parts.size + body.size > WS_MESSAGE_MAX) throw IOException("A message is too large")
            if (isData) currentOp = opcode
            parts += body
            started = first and 0x80 == 0
            if (!started) {
                val whole = parts
                val op = currentOp
                parts = ByteArray(0)
                currentOp = 0
                return op to whole
            }
        }
    }
}

/**
 * One relay, on a thread of its own, connected again after 5 s doubling to 10 min until [close]. [opened] and
 * [message] are called on that thread.
 */
internal class RelayClient(
    val url: String, private val pingMs: () -> Long, private val opened: (RelayClient) -> Unit,
    private val message: (ByteArray) -> Unit, private val changed: () -> Unit,
    private val verifier: HostnameVerifier = HttpsURLConnection.getDefaultHostnameVerifier(),
    private val factory: () -> SSLSocketFactory = { SSLSocketFactory.getDefault() as SSLSocketFactory },
    private val binary: ((ByteArray) -> Unit)? = null
) {
    private val queue = LinkedBlockingQueue<ByteArray>(QUEUE_MAX)
    private val random = SecureRandom()
    private val retry = Object()
    private var again = false

    @Volatile
    private var socket: Socket? = null

    @Volatile
    private var closed = false

    @Volatile
    var open = false
        private set

    fun start() {
        thread(name = "net-relay", isDaemon = true) {
            var delay = 0L
            while (!closed) {
                var was = false
                try {
                    run { was = true }
                } catch (_: Exception) {
                    // said by the state; an address or a name is never logged
                }
                open = false
                changed()
                delay = if (was || delay == 0L) FIRST_RETRY_MS else minOf(delay * 2, LONGEST_RETRY_MS)
                synchronized(retry) {
                    if (!again && !closed) retry.wait(delay)
                    if (again) delay = 0
                    again = false
                }
            }
        }
    }

    /** The network changed: connect anew at once. */
    fun reconnect() {
        synchronized(retry) {
            again = true
            retry.notifyAll()
        }
        runCatching { socket?.close() }
    }

    fun close() {
        closed = true
        reconnect()
    }

    fun send(text: ByteArray): Boolean = open && queue.offer(frame(WS_TEXT, text))

    fun sendBinary(data: ByteArray): Boolean = open && queue.offer(frame(WS_BINARY, data))

    fun ping() {
        if (open) queue.offer(frame(WS_PING, ByteArray(0)))
    }

    private fun frame(opcode: Int, data: ByteArray) = wsFrame(opcode, data, ByteArray(4).also(random::nextBytes))

    private fun run(connected: () -> Unit) {
        val uri = URI(url)
        val host = uri.host
        val port = if (uri.port == -1) 443 else uri.port
        val plain = Socket()
        socket = plain
        if (closed) return plain.close()
        plain.use {
            it.connect(InetSocketAddress(host, port), OPEN_MS)
            it.soTimeout = OPEN_MS
            val tls = factory().createSocket(it, host, port, true) as SSLSocket
            tls.startHandshake()
            if (!verifier.verify(host, tls.session)) throw IOException("The certificate is for another name")
            val input = tls.inputStream.buffered()
            val output = tls.outputStream
            val key = Base64.getEncoder().encodeToString(ByteArray(16).also(random::nextBytes))
            val path = uri.rawPath.ifEmpty { "/" } + (uri.rawQuery?.let { q -> "?$q" } ?: "")
            output.write(
                ("GET $path HTTP/1.1\r\nHost: $host:$port\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n" +
                    "Sec-WebSocket-Key: $key\r\nSec-WebSocket-Version: 13\r\n\r\n").toByteArray()
            )
            output.flush()
            upgraded(input, key)
            // Silent for two pings: gone.
            it.soTimeout = (2 * pingMs() + 30_000).toInt()
            queue.clear()
            val writer = thread(name = "net-relay-write", isDaemon = true) {
                try {
                    while (!it.isClosed) {
                        val next = queue.poll(1, TimeUnit.SECONDS) ?: continue
                        output.write(next)
                        output.flush()
                    }
                } catch (_: Exception) {
                    runCatching { it.close() }
                }
            }
            try {
                open = true
                connected()
                opened(this)
                changed()
                val reader = WsReader(input)
                while (!closed) {
                    val (opcode, body) = reader.read()
                    when (opcode) {
                        WS_TEXT -> message(body)
                        WS_BINARY -> binary?.invoke(body) ?: return
                        WS_PING -> queue.offer(frame(WS_PONG, body))
                        WS_CLOSE -> return
                    }
                }
            } finally {
                runCatching { it.close() }
                writer.join(2_000)
            }
        }
    }

    private fun upgraded(input: InputStream, key: String) {
        val head = StringBuilder()
        while (!head.endsWith("\r\n\r\n")) {
            val next = input.read()
            if (next < 0 || head.length >= HEAD_MAX) throw IOException("No upgrade")
            head.append(next.toChar())
        }
        val wanted = Base64.getEncoder().encodeToString(
            MessageDigest.getInstance("SHA-1").digest((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").toByteArray())
        )
        val accept = head.lines().firstOrNull { it.startsWith("Sec-WebSocket-Accept:", ignoreCase = true) }
            ?.substringAfter(':')?.trim()
        if (!head.startsWith("HTTP/1.1 101") || accept != wanted) throw IOException("No upgrade")
    }
}
