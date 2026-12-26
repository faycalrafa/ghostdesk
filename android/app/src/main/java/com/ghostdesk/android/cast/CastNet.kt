package com.ghostdesk.android.cast

import java.io.ByteArrayOutputStream
import java.io.Closeable
import java.io.EOFException
import java.io.IOException
import java.io.InputStream
import java.net.IDN
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.Socket
import javax.net.ssl.SNIHostName
import javax.net.ssl.SSLSocket
import javax.net.ssl.SSLSocketFactory

/*
 * Where a cast may fetch from, and the one request that keeps to it, by the rules of the Linux host
 * (gd_cast_net.c): loopback and link-local never, a private address only for a private link of the
 * owner. Redirects are followed by hand, so that each is checked, and a connection goes to the very
 * address that was checked. HttpURLConnection can do neither.
 */

enum class CastAddressClass { PUBLIC, PRIVATE, REFUSED }

private const val URL_MAX = 4096
private const val REDIRECTS = 5
private const val CONNECT_MS = 10_000
private const val SILENT_MS = 20_000
private const val HEAD_MAX = 64 * 1024

/** What one address counts as; a test makes loopback stand for a host. */
typealias CastClassify = (InetAddress) -> CastAddressClass

internal data class CastUrl(val https: Boolean, val host: String, val port: Int, val authority: String,
                            val target: String)

internal fun parseCastUrl(url: String): CastUrl? {
    val https = url.startsWith("https://", ignoreCase = true)
    if (!https && !url.startsWith("http://", ignoreCase = true)) return null
    if (url.length > URL_MAX || url.toByteArray().size >= URL_MAX) return null
    if (url.any { it == ' ' || it.isISOControl() }) return null
    val rest = url.substring(if (https) 8 else 7)
    val end = rest.indexOfAny(charArrayOf('/', '?', '#')).let { if (it < 0) rest.length else it }
    val authority = rest.substring(0, end)
    if (authority.isEmpty() || '@' in authority || '\\' in authority) return null
    val host: String
    val after: String
    if (authority.startsWith("[")) {
        val close = authority.indexOf(']')
        if (close < 0) return null
        host = authority.substring(1, close)
        after = authority.substring(close + 1)
    } else {
        val colon = authority.indexOf(':').let { if (it < 0) authority.length else it }
        host = authority.substring(0, colon)
        after = authority.substring(colon)
    }
    // A "%" would be decoded into another name than the one looked at here.
    if (host.isEmpty() || host.length > 255 || '%' in host) return null
    var port = if (https) 443 else 80
    if (after.isNotEmpty()) {
        if (after[0] != ':') return null
        val digits = after.substring(1)
        if (digits.isNotEmpty()) port = digits.toIntOrNull()?.takeIf { it in 1..65535 } ?: return null
    }
    val path = rest.substring(end).substringBefore('#')
    return CastUrl(https, host, port, authority, if (path.startsWith("/")) path else "/$path")
}

/** http or https with a host, no name and password, no control characters. */
fun castUrlOk(url: String): Boolean = parseCastUrl(url) != null

private fun literal(host: String): InetAddress? {
    val v4 = host.split('.').let { p -> p.size == 4 && p.all { it.toIntOrNull() in 0..255 } }
    if (!v4 && ':' !in host) return null
    return runCatching { InetAddress.getByName(host) }.getOrNull()
}

/** Whether the owner's own link names a host at home. The address is checked again anyway. */
fun castUrlPrivate(url: String): Boolean {
    val parsed = parseCastUrl(url) ?: return false
    literal(parsed.host)?.let { return castAddressClass(it) == CastAddressClass.PRIVATE }
    val host = parsed.host.removeSuffix(".").lowercase()
    // Plain ASCII names only: a parser may turn anything else into another name.
    if (host.any { it !in 'a'..'z' && it !in '0'..'9' && it != '-' && it != '_' && it != '.' }) return false
    if (host.none { it in 'a'..'z' }) return false
    if ('.' !in host) return true
    return listOf(".local", ".lan", ".home", ".home.arpa", ".internal", ".ts.net").any { host.endsWith(it) }
}

private fun classV4(b: ByteArray, at: Int): CastAddressClass {
    val a = (0 until 4).fold(0) { n, i -> (n shl 8) or (b[at + i].toInt() and 0xff) }
    return when {
        a ushr 24 == 0 || a ushr 24 == 127 || a ushr 16 == 0xa9fe || a ushr 28 >= 0xe -> CastAddressClass.REFUSED
        a ushr 24 == 10 || a ushr 20 == 0xac1 || a ushr 16 == 0xc0a8 || a ushr 22 == (0x6440 shr 6) ||
            a ushr 8 == 0xc00000 || a ushr 17 == (0xc612 shr 1) -> CastAddressClass.PRIVATE
        else -> CastAddressClass.PUBLIC
    }
}

/** This phone's own addresses and its local networks are not public, whatever their range. */
private fun onLink(address: ByteArray): Boolean = runCatching {
    NetworkInterface.getNetworkInterfaces().asSequence().flatMap { it.interfaceAddresses.asSequence() }.any { i ->
        val own = i.address?.address ?: return@any false
        if (own.size != address.size) return@any false
        if (own.contentEquals(address)) return@any true
        val prefix = i.networkPrefixLength.toInt()
        // A route-wide mask (a VPN's) says nothing about what is near.
        if (prefix < if (own.size == 4) 8 else 32) return@any false
        (0 until prefix.coerceAtMost(own.size * 8)).all { bit ->
            val mask = 0x80 ushr (bit % 8)
            (own[bit / 8].toInt() and mask) == (address[bit / 8].toInt() and mask)
        }
    }
}.getOrDefault(true)

private fun classify(b: ByteArray): CastAddressClass {
    fun u(i: Int) = b[i].toInt() and 0xff
    if (b.size == 4) {
        val cls = classV4(b, 0)
        return if (cls == CastAddressClass.PUBLIC && onLink(b)) CastAddressClass.PRIVATE else cls
    }
    if (b.size != 16) return CastAddressClass.REFUSED
    fun zero(from: Int, to: Int) = (from until to).all { u(it) == 0 }
    val mapped = zero(0, 10) && u(10) == 0xff && u(11) == 0xff
    val nat64 = u(0) == 0 && u(1) == 0x64 && u(2) == 0xff && u(3) == 0x9b
    if (mapped || (nat64 && zero(4, 12))) return classify(b.copyOfRange(12, 16))
    if (u(0) == 0x20 && u(1) == 0x02) return classify(b.copyOfRange(2, 6)) // 6to4
    if (nat64 && u(4) == 0 && u(5) == 1) return CastAddressClass.REFUSED // local NAT64
    if (zero(0, 12)) return CastAddressClass.REFUSED // ::, ::1 and the old v4 form
    if (u(0) == 0xff || (u(0) == 0xfe && (u(1) and 0xc0) == 0x80)) return CastAddressClass.REFUSED
    if ((u(0) and 0xfe) == 0xfc || (u(0) == 0xfe && (u(1) and 0xc0) == 0xc0)) return CastAddressClass.PRIVATE
    return if (onLink(b)) CastAddressClass.PRIVATE else CastAddressClass.PUBLIC
}

fun castAddressClass(address: InetAddress): CastAddressClass = classify(address.address)

/** A Location or a playlist line against where it was found; http and https only. */
fun castResolve(base: String, ref: String): String? {
    val colon = ref.indexOf(':')
    val first = ref.indexOfAny(charArrayOf('/', '?', '#')).let { if (it < 0) ref.length else it }
    val out = if (colon in 0 until first) {
        ref // has its own scheme
    } else {
        val scheme = base.indexOf("://")
        if (scheme < 0) return null
        fun from(start: Int, chars: CharArray) = base.indexOfAny(chars, start).let { if (it < 0) base.length else it }
        val path = from(scheme + 3, charArrayOf('/', '?', '#'))
        val query = from(path, charArrayOf('?', '#'))
        var dir = query
        while (dir > path && base[dir - 1] != '/') dir--
        when {
            ref.startsWith("//") -> base.substring(0, scheme + 1) + ref
            ref.startsWith("/") -> base.substring(0, path) + ref
            ref.startsWith("?") -> base.substring(0, query) + ref
            dir == path -> base.substring(0, path) + "/" + ref
            else -> base.substring(0, dir) + ref
        }
    }
    return out.takeIf(::castUrlOk)
}

/** One answer. [allowPrivate] is for what it names; [url] is where it came from in the end. */
class CastAnswer internal constructor(val status: Int, private val headers: Map<String, String>,
                                      val url: String, val allowPrivate: Boolean, val body: InputStream,
                                      private val socket: Socket) : Closeable {
    fun header(name: String): String? = headers[name.lowercase()]

    override fun close() {
        runCatching { socket.close() }
    }
}

/** Reads a chunked body; an end before the last chunk is an error. */
private class Chunked(private val input: InputStream) : InputStream() {
    private var left = 0L
    private var done = false
    private var first = true

    override fun read(): Int = ByteArray(1).let { if (read(it, 0, 1) < 0) -1 else it[0].toInt() and 0xff }

    override fun read(b: ByteArray, off: Int, len: Int): Int {
        if (len == 0) return 0
        if (done) return -1
        if (left == 0L) {
            if (!first && readLine(input, 2) != "") throw IOException("bad chunk")
            first = false
            left = readLine(input, 1024).substringBefore(';').trim().toLongOrNull(16)?.takeIf { it >= 0 }
                ?: throw IOException("bad chunk")
            if (left == 0L) {
                done = true
                return -1
            }
        }
        val n = input.read(b, off, minOf(len.toLong(), left).toInt())
        if (n < 0) throw EOFException()
        left -= n
        return n
    }
}

/** A body of a known length; an earlier end is an error. */
private class Counted(private val input: InputStream, private var left: Long) : InputStream() {
    override fun read(): Int = ByteArray(1).let { if (read(it, 0, 1) < 0) -1 else it[0].toInt() and 0xff }

    override fun read(b: ByteArray, off: Int, len: Int): Int {
        if (len == 0) return 0
        if (left <= 0) return -1
        val n = input.read(b, off, minOf(len.toLong(), left).toInt())
        if (n < 0) throw EOFException()
        left -= n
        return n
    }
}

private fun readLine(input: InputStream, max: Int): String {
    val line = ByteArrayOutputStream()
    while (true) {
        val c = input.read()
        if (c < 0) throw EOFException()
        if (c == '\n'.code) return line.toString("ISO-8859-1").removeSuffix("\r")
        if (line.size() >= max) throw IOException("line too long")
        line.write(c)
    }
}

/** The request line may hold ASCII only; the rest of an address goes percent-encoded. */
private fun ascii(target: String): String = buildString {
    for (byte in target.toByteArray()) {
        if (byte > 0x20) append(byte.toInt().toChar()) else append('%').append("%02X".format(byte.toInt() and 0xff))
    }
}

private fun connect(url: CastUrl, allowPrivate: Boolean, classify: CastClassify): Pair<Socket, Boolean>? {
    val name = if (':' in url.host) url.host else IDN.toASCII(url.host)
    for (address in InetAddress.getAllByName(name)) {
        val cls = classify(address)
        if (cls == CastAddressClass.REFUSED || (cls == CastAddressClass.PRIVATE && !allowPrivate)) continue
        val socket = Socket()
        try {
            socket.connect(InetSocketAddress(address, url.port), CONNECT_MS)
            socket.soTimeout = SILENT_MS
            val public = cls == CastAddressClass.PUBLIC
            if (!url.https) return socket to public
            val factory = SSLSocketFactory.getDefault() as SSLSocketFactory
            val tls = factory.createSocket(socket, name, url.port, true) as SSLSocket
            tls.sslParameters = tls.sslParameters.apply {
                endpointIdentificationAlgorithm = "HTTPS"
                if (literal(name) == null) serverNames = listOf(SNIHostName(name))
            }
            tls.startHandshake()
            return tls to public
        } catch (_: IOException) {
            socket.close()
        } catch (_: IllegalArgumentException) {
            socket.close()
        }
    }
    return null
}

private fun request(url: String, allowPrivate: Boolean, range: String?, classify: CastClassify): CastAnswer? {
    val parsed = parseCastUrl(url) ?: return null
    val (socket, public) = connect(parsed, allowPrivate, classify) ?: return null
    try {
        val head = buildString {
            append("GET ").append(ascii(parsed.target)).append(" HTTP/1.1\r\n")
            append("Host: ").append(ascii(parsed.authority)).append("\r\n")
            append("User-Agent: GhostDesk\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n")
            if (range != null) append("Range: bytes=").append(range).append("\r\n")
            append("\r\n")
        }
        socket.getOutputStream().apply { write(head.toByteArray(Charsets.ISO_8859_1)); flush() }
        val input = socket.getInputStream().buffered()
        val first = readLine(input, 8192).split(' ')
        val status = first.getOrNull(1)?.toIntOrNull()
        if (!first[0].startsWith("HTTP/1.") || status == null) throw IOException("not HTTP")
        val headers = HashMap<String, String>()
        var size = 0
        while (true) {
            val line = readLine(input, 16 * 1024)
            if (line.isEmpty()) break
            size += line.length
            if (size > HEAD_MAX) throw IOException("head too long")
            val colon = line.indexOf(':')
            if (colon > 0) headers[line.substring(0, colon).lowercase()] = line.substring(colon + 1).trim()
        }
        val length = headers["content-length"]?.toLongOrNull()
        val body = when {
            headers["transfer-encoding"]?.contains("chunked", ignoreCase = true) == true -> Chunked(input)
            length != null && length >= 0 -> Counted(input, length)
            else -> input
        }
        // What a public server names may not be at home.
        return CastAnswer(status, headers, url, allowPrivate && !public, body, socket)
    } catch (e: IOException) {
        socket.close()
        return null
    }
}

/** GET, following at most five redirects. Null when refused, unreachable or cut off. */
fun castGet(url: String, allowPrivate: Boolean, range: String?, cancelled: () -> Boolean,
            classify: CastClassify = ::castAddressClass): CastAnswer? {
    var at = url
    var private = allowPrivate
    repeat(REDIRECTS + 1) {
        if (cancelled()) return null
        val answer = try {
            request(at, private, range, classify)
        } catch (_: IOException) {
            null
        } catch (_: IllegalArgumentException) {
            null
        } ?: return null
        if (answer.status !in setOf(301, 302, 303, 307, 308)) return answer
        answer.close()
        private = answer.allowPrivate
        at = answer.header("location")?.let { castResolve(at, it) } ?: return null
    }
    return null
}
