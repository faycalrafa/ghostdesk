package com.ghostdesk.android.cast

import java.io.ByteArrayOutputStream
import java.io.Closeable
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

/*
 * The temporary server of one cast (icm/docs/nearby-services.md, C9), as gd_cast_http.c. It serves only
 * a receiver's token, from that receiver's address. Plain HTTP, on every interface: a receiver may be on
 * the local network or the direct one.
 */

private const val RECEIVERS = 5
private const val REQUESTS = 4 // at once, per receiver
private const val THREADS = 24
private const val TOKEN_LEN = 64
private const val STATE_MAX = 1024
private const val HEAD_MAX = 8 * 1024
private const val HEAD_MS = 10_000
private const val CHUNK = 64 * 1024
private const val PLAYLIST = "application/vnd.apple.mpegurl"
private const val TEXT = "text/plain; charset=utf-8"

private val ASSET_TYPES = mapOf(
    "" to "text/html; charset=utf-8",
    "cast.css" to "text/css; charset=utf-8",
    "cast.js" to "application/javascript; charset=utf-8",
    "hls.light.min.js" to "application/javascript; charset=utf-8",
    "ghost.js" to "application/javascript; charset=utf-8",
    "ghost.css" to "text/css; charset=utf-8",
)

private val REASONS = mapOf(200 to "OK", 204 to "No Content", 206 to "Partial Content", 403 to "Forbidden",
                            404 to "Not Found", 405 to "Method Not Allowed", 413 to "Content Too Large",
                            416 to "Range Not Satisfiable", 503 to "Service Unavailable")

/** Called on the server's threads. */
interface CastServerOps {
    /** The player: name is "" for the page, else a file of it. */
    fun asset(name: String): ByteArray?

    /** The JSON of the clock, "" for none. */
    fun clock(place: Int): String

    fun state(place: Int, body: String)
}

private class Request(val method: String, val path: String, val headers: Map<String, String>,
                      val input: InputStream)

/** One "bytes=" range within [size]. */
private fun rangeOf(header: String, size: Long): LongRange? {
    val spec = Regex("bytes=([0-9]{0,17})-([0-9]{0,17})").matchEntire(header) ?: return null
    val (first, last) = spec.destructured
    if (first.isEmpty()) {
        val suffix = last.toLongOrNull() ?: return null
        return if (suffix == 0L || size == 0L) null else maxOf(0L, size - suffix)..size - 1
    }
    val from = first.toLong()
    var to = size - 1
    if (last.isNotEmpty()) {
        val end = last.toLong()
        if (end < from) return null
        to = minOf(end, to)
    }
    return if (from >= size) null else from..to
}

/** [source], [cache] and [hls] belong to the caller, who closes them after the server. */
class CastServer(private val source: CastSource, private val cache: CastCache, private val hls: CastHls,
                 private val ops: CastServerOps) : Closeable {
    private class Receiver(val token: String, var address: InetAddress?) {
        val sockets = HashSet<Socket>()
    }

    private val server = ServerSocket(0)
    private val random = SecureRandom()
    private val receivers = arrayOfNulls<Receiver>(RECEIVERS) // guarded by itself
    private val connections = HashSet<Socket>() // guarded by itself
    @Volatile private var stopped = false
    @Volatile private var drm = false

    val port: Int get() = server.localPort

    /** Null, `connection` or `drm`. */
    val reason: String?
        get() = when {
            drm -> "drm"
            source.reason != null || hls.dead -> "connection"
            else -> null
        }

    private val acceptor = thread(name = "cast-server", isDaemon = true) {
        while (!stopped) {
            val socket = try {
                server.accept()
            } catch (_: IOException) {
                break
            }
            val room = synchronized(connections) {
                (!stopped && connections.size < THREADS).also { if (it) connections.add(socket) }
            }
            if (!room) {
                runCatching { socket.close() }
                continue
            }
            thread(name = "cast-request", isDaemon = true) {
                try {
                    serve(socket)
                } catch (_: IOException) {
                    // the receiver went away
                } finally {
                    synchronized(connections) { connections.remove(socket) }
                    runCatching { socket.close() }
                }
            }
        }
    }

    /** A receiver with a fresh token and its place; null for a sixth. With no address nobody has it yet. */
    fun add(address: InetAddress?): Pair<String, Int>? = synchronized(receivers) {
        val place = receivers.indexOfFirst { it == null }
        if (place < 0) return null
        val token = ByteArray(TOKEN_LEN / 2).also(random::nextBytes).joinToString("") { "%02x".format(it) }
        receivers[place] = Receiver(token, address)
        token to place
    }

    /** Gives a receiver added without an address the one it is served from, once. */
    fun bind(place: Int, address: InetAddress): Boolean = synchronized(receivers) {
        val receiver = receivers.getOrNull(place)
        if (receiver == null || receiver.address != null) return false
        receiver.address = address
        true
    }

    fun remove(place: Int) = synchronized(receivers) {
        receivers.getOrNull(place)?.sockets?.forEach { runCatching { it.close() } }
        if (place in receivers.indices) receivers[place] = null
    }

    override fun close() {
        stopped = true
        runCatching { server.close() }
        synchronized(connections) { connections.forEach { runCatching { it.close() } } }
        for (place in receivers.indices) remove(place)
        acceptor.join(1000)
    }

    private fun readRequest(socket: Socket): Request? {
        socket.soTimeout = HEAD_MS
        val input = socket.getInputStream().buffered()
        val head = ByteArrayOutputStream()
        val deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(HEAD_MS.toLong())
        var ending = 0
        while (ending < 4) {
            val c = input.read()
            if (c < 0 || head.size() >= HEAD_MAX || System.nanoTime() > deadline) return null
            head.write(c)
            ending = if (c == "\r\n\r\n"[ending].code) ending + 1 else if (c == '\r'.code) 1 else 0
        }
        val lines = head.toString("ISO-8859-1").split("\r\n")
        val first = lines[0].split(' ')
        if (first.size != 3 || !first[2].startsWith("HTTP/1.")) return null
        val headers = lines.drop(1).filter { ':' in it }
            .associate { it.substringBefore(':').lowercase() to it.substringAfter(':').trim() }
        return Request(first[0], first[1].substringBefore('?'), headers, input)
    }

    private fun head(out: OutputStream, status: Int, type: String, length: Long, extra: String = "") {
        val text = "HTTP/1.1 $status ${REASONS[status]}\r\nContent-Type: $type\r\n" +
            (if (length >= 0) "Content-Length: $length\r\n" else "") + extra +
            "X-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n" +
            "Connection: close\r\n\r\n"
        out.write(text.toByteArray(Charsets.ISO_8859_1))
    }

    private fun send(out: OutputStream, request: Request?, status: Int, type: String, body: ByteArray,
                     extra: String = "") {
        head(out, status, type, body.size.toLong(), extra)
        if (request?.method != "HEAD") out.write(body)
        out.flush()
    }

    private fun say(out: OutputStream, request: Request?, status: Int, text: String, extra: String = "") =
        send(out, request, status, TEXT, text.toByteArray(), extra)

    private fun serve(socket: Socket) {
        val request = readRequest(socket) ?: return
        val out = socket.getOutputStream()
        if (!request.path.startsWith("/c/")) return say(out, request, 404, "not found")
        val rest = request.path.substring(3)
        val slash = rest.indexOf('/')
        if (slash != TOKEN_LEN) return say(out, request, 403, "forbidden")
        val token = rest.substring(0, slash).toByteArray()
        var place = -1
        var busy = false
        val receiver = synchronized(receivers) {
            var found: Receiver? = null
            for ((i, each) in receivers.withIndex()) {
                // Every place is compared, so the time says nothing about the token.
                val same = MessageDigest.isEqual(token, each?.token?.toByteArray() ?: ByteArray(TOKEN_LEN))
                if (same && each != null && each.address == socket.inetAddress) {
                    found = each
                    place = i
                }
            }
            if (stopped) found = null
            busy = found != null && found.sockets.size >= REQUESTS
            if (!busy) found?.sockets?.add(socket)
            found
        }
        if (receiver == null) return say(out, request, 403, "forbidden")
        if (busy) return say(out, request, 503, "busy")
        try {
            route(request, out, rest.substring(slash + 1), String(token), place, receiver)
        } finally {
            synchronized(receivers) { receiver.sockets.remove(socket) }
        }
    }

    private fun route(request: Request, out: OutputStream, what: String, token: String, place: Int,
                      receiver: Receiver) {
        if (what == "state") {
            if (request.method != "POST") return say(out, request, 405, "method")
            return state(request, out, place)
        }
        if (request.method != "GET" && request.method != "HEAD") return say(out, request, 405, "method")
        when {
            what == "media" -> media(request, out, null, token, place, receiver)
            what.startsWith("r/") -> media(request, out, what.substring(2), token, place, receiver)
            what == "clock" -> {
                val json = ops.clock(place)
                if (json.isEmpty()) say(out, request, 404, "not found")
                else send(out, request, 200, "application/json; charset=utf-8", json.toByteArray())
            }
            else -> {
                val data = ASSET_TYPES[what]?.let { ops.asset(what) }
                if (data == null) say(out, request, 404, "not found")
                else send(out, request, 200, ASSET_TYPES.getValue(what), data)
            }
        }
    }

    private fun state(request: Request, out: OutputStream, place: Int) {
        // A browser names the page it posts from; only our own page may.
        val host = request.headers["host"]
        if (host == null || request.headers["origin"] != "http://$host") return say(out, request, 403, "origin")
        val length = request.headers["content-length"]?.toIntOrNull()
        if (length == null || length !in 0..STATE_MAX) return say(out, request, 413, "too large")
        val body = ByteArray(length)
        var got = 0
        while (got < length) {
            val n = request.input.read(body, got, length - got)
            if (n < 0) return
            got += n
        }
        ops.state(place, String(body, Charsets.UTF_8))
        head(out, 204, TEXT, -1)
        out.flush()
    }

    private fun media(request: Request, out: OutputStream, part: String?, token: String, place: Int,
                      receiver: Receiver) {
        val n = part?.let { text -> text.takeIf { it.all(Char::isDigit) }?.toLongOrNull() }
        if (part != null && n == null) return say(out, request, 404, "not found")
        reason?.let { return say(out, request, 503, it) }
        val of = if (n == null) {
            source
        } else {
            val known = hls.known(n)
            hls.part(n) ?: return say(out, request, if (known) 503 else 404, if (known) "connection" else "not found")
        }
        var ok = true
        try {
            ok = if (of.playlist) playlist(request, out, of, token) else stream(request, out, of, place, receiver)
        } finally {
            if (n != null && !stopped) hls.done(n, ok)
        }
    }

    /** False when the playlist could not be had. */
    private fun playlist(request: Request, out: OutputStream, of: CastSource, token: String): Boolean {
        val text = of.text()
        val rewritten = text?.takeUnless { CastHls.drm(it.first) }
            ?.let { hls.rewrite(it.first, it.second, it.third, "/c/$token/r/") }
        when {
            text != null && CastHls.drm(text.first) -> {
                drm = true
                say(out, request, 403, "drm")
            }
            rewritten == null -> say(out, request, 503, "connection")
            else -> send(out, request, 200, PLAYLIST, rewritten.toByteArray())
        }
        return text != null
    }

    /** False when the bytes could not be had. */
    private fun stream(request: Request, out: OutputStream, of: CastSource, place: Int, receiver: Receiver): Boolean {
        val size = of.size
        val range = request.headers["range"]
        var from = 0L
        var left = if (size < 0) Long.MAX_VALUE else size
        var status = 200
        var extra = "Accept-Ranges: bytes\r\n"
        if (range != null && !(size < 0 && range == "bytes=0-")) {
            val wanted = if (size < 0) null else rangeOf(range, size)
            if (wanted == null || !of.reaches(wanted.first)) {
                say(out, request, 416, "range", if (size >= 0) "Content-Range: bytes */$size\r\n" else "")
                return true
            }
            from = wanted.first
            left = wanted.last - wanted.first + 1
            status = 206
            extra += "Content-Range: bytes ${wanted.first}-${wanted.last}/$size\r\n"
        }
        val length = if (size < 0) -1 else left
        val body = request.method != "HEAD"
        val buffer = ByteArray(CHUNK)
        fun next() = cache.read(of, from, buffer, 0, minOf(left, CHUNK.toLong()).toInt())
        var n = if (body && left > 0) next() else 0
        if (n < 0) {
            say(out, request, 503, "connection")
            return false
        }
        head(out, status, of.type, length, extra)
        while (n > 0) {
            out.write(buffer, 0, n)
            from += n
            left -= n
            if (left <= 0 || stopped || synchronized(receivers) { receivers[place] !== receiver }) break
            n = next()
        }
        out.flush()
        return n >= 0 || stopped
    }
}
