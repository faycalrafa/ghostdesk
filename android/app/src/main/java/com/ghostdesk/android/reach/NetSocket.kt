package com.ghostdesk.android.reach

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.StreamSocket
import com.ghostdesk.android.nearby.TimedInput
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.Socket
import kotlin.concurrent.thread

/* What is under NetHub: the battery and data rules, the UDP socket, the default network and a stream of the net
 * thread as a socket. */

private const val PORT = 7445
private const val WIFI_PING_MS = 4 * 60_000L
private const val MOBILE_PING_MS = 9 * 60_000L
private const val PIPE_IN_MAX = 256 * 1024
private const val PIPE_OUT_MAX = 64 * 1024

/** What may run now (R6 and the phone's rules). [dht] are the lookups; publishing is [publish]. */
data class NetPlan(
    val on: Boolean, val relays: Int = 0, val dht: Boolean = false, val publish: Boolean = false,
    /** The DHT item of a knock is read every 60 s. */
    val knockItem: Boolean = false, val pingMs: Long = WIFI_PING_MS
)

/**
 * With the app closed: two relays, and on Wi-Fi only the publishing every 45 minutes; on mobile data nothing but
 * the relays. In the foreground as a computer, without the knock item on mobile data.
 */
fun netPlan(foreground: Boolean, wifi: Boolean, metered: Boolean, on: Boolean): NetPlan {
    if (!on) return NetPlan(false)
    val free = wifi && !metered
    val ping = if (wifi) WIFI_PING_MS else MOBILE_PING_MS
    return if (foreground) NetPlan(true, 4, dht = true, publish = true, knockItem = free, pingMs = ping)
    else NetPlan(true, 2, publish = free, pingMs = ping)
}

/** Four bytes of the address and the port. */
internal fun netAddress(at: InetSocketAddress): ByteArray? {
    val ip = (at.address as? Inet4Address)?.address ?: return null
    return ip + byteArrayOf((at.port ushr 8).toByte(), at.port.toByte())
}

internal fun netSocketAddress(packed: ByteArray, from: Int = 0): InetSocketAddress = InetSocketAddress(
    java.net.InetAddress.getByAddress(packed.copyOfRange(from, from + 4)),
    (packed[from + 4].toInt() and 0xFF shl 8) or (packed[from + 5].toInt() and 0xFF)
)

/** Own IPv4 addresses, at most four. */
internal fun netOwnAddresses(): List<ByteArray> = runCatching {
    NetworkInterface.getNetworkInterfaces().asSequence().filter { it.isUp && !it.isLoopback }
        .flatMap { it.inetAddresses.asSequence() }.filterIsInstance<Inet4Address>().map { it.address }.take(4).toList()
}.getOrDefault(emptyList())

/** The one UDP socket, on the default network; a thread reads it and gives each packet to [got]. */
internal class NetSocket(bind: (DatagramSocket) -> Unit, got: (ByteArray, ByteArray) -> Unit) {
    private val socket = try {
        open(bind, PORT)
    } catch (_: IOException) {
        open(bind, 0) // a new socket: Android closes one whose bind failed
    }

    private fun open(bind: (DatagramSocket) -> Unit, port: Int): DatagramSocket {
        val made = DatagramSocket(null as java.net.SocketAddress?)
        runCatching { bind(made) }.onFailure { AppLog.w("Internet", "The socket stays on no network: ${it.javaClass.simpleName}") }
        try {
            made.bind(InetSocketAddress(port))
        } catch (e: IOException) {
            made.close()
            throw e
        }
        return made
    }

    val port: Int get() = socket.localPort

    init {
        thread(name = "net-udp", isDaemon = true) {
            val buffer = DatagramPacket(ByteArray(2048), 2048)
            while (!socket.isClosed) {
                try {
                    buffer.length = buffer.data.size
                    socket.receive(buffer)
                    val from = netAddress(buffer.socketAddress as InetSocketAddress) ?: continue
                    got(from, buffer.data.copyOf(buffer.length))
                } catch (_: IOException) {
                    if (!socket.isClosed) Thread.sleep(200)
                }
            }
        }
    }

    fun send(to: ByteArray, data: ByteArray) {
        // A network that is gone, or one that refuses: the next try is soon enough.
        runCatching { socket.send(DatagramPacket(data, data.size, netSocketAddress(to))) }
    }

    fun close() = socket.close()
}

/** Which network is used by default, and how to put a socket on it. */
internal interface NetNetworks {
    /** Calls [changed] now or soon, and at each change; the result ends the watching. */
    fun watch(changed: (wifi: Boolean, metered: Boolean, bind: (DatagramSocket) -> Unit) -> Unit): () -> Unit
}

internal class AndroidNetworks(context: Context) : NetNetworks {
    private val manager = context.getSystemService(ConnectivityManager::class.java)

    override fun watch(changed: (Boolean, Boolean, (DatagramSocket) -> Unit) -> Unit): () -> Unit {
        val callback = object : ConnectivityManager.NetworkCallback() {
            private var last: Triple<Network, Boolean, Boolean>? = null

            override fun onCapabilitiesChanged(network: Network, capabilities: NetworkCapabilities) {
                val wifi = capabilities.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) ||
                    capabilities.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
                val metered = !capabilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED)
                val next = Triple(network, wifi, metered)
                if (next == last) return // signal strength changes often
                last = next
                changed(wifi, metered) { network.bindSocket(it) }
            }
        }
        manager.registerDefaultNetworkCallback(callback)
        return { runCatching { manager.unregisterNetworkCallback(callback) } }
    }
}

/**
 * One stream as a socket for the TLS above it. The net thread feeds [put] and empties [pending]; the users of the
 * socket block. [wake] tells the net thread that there is something to do.
 */
internal class NetPipe(private val wake: () -> Unit) {
    private val lock = Object()
    private val arrived = ArrayDeque<ByteArray>()
    private var offset = 0
    private var held = 0
    private val out = ArrayDeque<ByteArray>()
    private var queued = 0
    private var over = false

    /** The socket was closed; what was written is still to arrive. */
    var closed = false
        private set

    fun room(): Boolean = synchronized(lock) { held < PIPE_IN_MAX }

    fun put(data: ByteArray) = synchronized(lock) {
        if (closed) return@synchronized
        arrived.addLast(data)
        held += data.size
        lock.notifyAll()
    }

    /** The oldest bytes to send; [sent] takes them off. */
    fun pending(): ByteArray? = synchronized(lock) { out.firstOrNull() }

    /** The first [taken] bytes of the oldest are sent. */
    fun keep(taken: Int) = synchronized(lock) {
        if (taken <= 0 || out.isEmpty()) return@synchronized
        out[0] = out[0].copyOfRange(taken, out[0].size)
        queued -= taken
        lock.notifyAll()
    }

    fun sent() = synchronized(lock) {
        queued -= out.removeFirst().size
        lock.notifyAll()
    }

    /** The stream is gone: what arrived is still read. */
    fun end() = synchronized(lock) {
        over = true
        out.clear()
        lock.notifyAll()
    }

    private val input = object : InputStream(), TimedInput {
        override fun await(ms: Long): Boolean = synchronized(lock) {
            val end = System.nanoTime() + ms * 1_000_000
            while (arrived.isEmpty() && !over && !closed) {
                val left = (end - System.nanoTime()) / 1_000_000
                if (left <= 0) return false
                lock.wait(left)
            }
            true
        }

        override fun read(): Int = ByteArray(1).let { if (read(it, 0, 1) < 0) -1 else it[0].toInt() and 0xFF }

        override fun read(buffer: ByteArray, at: Int, length: Int): Int {
            val got = synchronized(lock) {
                if (length == 0) return 0
                while (arrived.isEmpty()) {
                    if (over || closed) return -1
                    lock.wait()
                }
                val chunk = arrived.first()
                val got = minOf(length, chunk.size - offset)
                chunk.copyInto(buffer, at, offset, offset + got)
                offset += got
                if (offset == chunk.size) {
                    arrived.removeFirst()
                    offset = 0
                }
                held -= got
                got
            }
            wake()
            return got
        }

        override fun available(): Int = synchronized(lock) { held }
    }

    private val output = object : OutputStream() {
        override fun write(byte: Int) = write(byteArrayOf(byte.toByte()), 0, 1)

        override fun write(buffer: ByteArray, at: Int, length: Int) {
            synchronized(lock) {
                while (queued >= PIPE_OUT_MAX && !over && !closed) lock.wait()
                if (over || closed) throw IOException("The stream is closed")
                out.addLast(buffer.copyOfRange(at, at + length))
                queued += length
            }
            wake()
        }
    }

    val socket: Socket = StreamSocket(input, output) {
        synchronized(lock) {
            closed = true
            arrived.clear()
            held = 0
            lock.notifyAll()
        }
        wake()
    }
}

private const val MEETING_MS = 13_000L
private const val FLUSH_MS = 5_000L
private const val NAME_WAIT_MS = 6_000L
private const val LINKS_MAX = 16

/** A meeting with one device, and then the stream to it (R6). Only on the net thread. */
internal class NetLink(val token: Long, val nonce: ByteArray, val id: String, val knocker: Boolean, val madeMs: Long) {
    var name = ""
    var user = ""
    var meets = 0
    var stream = 0L
    var found: ByteArray? = null
    var pipe: NetPipe? = null
    var handed = false

    /** "here" came. */
    var answered = false
    var peerMany = false
    var peerEps: List<ByteArray> = emptyList()
    var wantWay = false
    var wayRelay = false // tell again once a relay is ready
    var wayMs = 0L
    var resendMs = 0L
    var closeMs = 0L
    var dead = false
}

/** The meetings and streams, as linux/src/net/gd_net_link.c. Only on the net thread. */
internal class NetLinks(private val calls: NetCallbacks, private val wake: () -> Unit) {
    val all = ArrayList<NetLink>()
    private var next = 0L

    fun of(nonce: ByteArray): NetLink? = all.find { !it.dead && it.nonce.contentEquals(nonce) }
    fun linking(id: String): Boolean = all.any { !it.dead && it.id == id }

    fun add(nonce: ByteArray, id: String, knocker: Boolean, nowMs: Long): NetLink? =
        if (all.size >= LINKS_MAX) null else NetLink(++next, nonce, id, knocker, nowMs).also(all::add)

    private fun packEps(peers: List<ByteArray>): ByteArray =
        peers.take(8).fold(ByteArray(0)) { acc, one -> acc + one }

    fun meet(net: Long, link: NetLink, peers: List<ByteArray>) {
        if (peers.isEmpty()) return
        if (ReachNative.netMeet(net, calls, link.nonce, packEps(peers), link.token)) link.meets++
    }

    fun meetWays(net: Long, link: NetLink, peers: List<ByteArray>) {
        if (peers.isEmpty()) return
        link.peerEps = peers.take(6)
        if (link.stream != 0L && link.peerMany) {
            ReachNative.streamWays(net, calls, link.stream, packEps(link.peerEps), null)
        }
    }

    fun wantWay(token: Long, nowMs: Long): Boolean {
        val link = all.find { !it.dead && it.stream != 0L && it.token == token } ?: return false
        link.wantWay = true; link.wayRelay = true
        link.wayMs = nowMs + 1_000L
        return true
    }

    /** A meeting ended: the first that found an address gets the stream. */
    fun met(net: Long, token: Long, found: ByteArray?, slot: Int = 0) {
        val link = all.find { it.token == token } ?: return
        link.meets--
        if (link.dead || found == null || link.stream != 0L) return
        link.stream = ReachNative.netStream(net, calls, found, slot, link.nonce, link.token)
        if (link.stream != 0L) {
            link.found = found.copyOf()
            link.pipe = NetPipe(wake)
            if (link.peerMany && link.peerEps.isNotEmpty()) {
                ReachNative.streamWays(net, calls, link.stream, packEps(link.peerEps), null)
            }
        }
    }

    fun ended(token: Long) {
        all.find { it.token == token }?.dead = true
    }

    /** Moves bytes, hands a new stream to [hand], and frees what is over. */
    fun pump(net: Long, nowMs: Long, hand: (NetLink, Socket) -> Unit) {
        for (link in all.toList()) {
            val pipe = link.pipe
            if (pipe == null) {
                if (link.dead || link.meets <= 0 && nowMs - link.madeMs > MEETING_MS) drop(net, link)
                continue
            }
            if (link.dead || link.closeMs != 0L && nowMs >= link.closeMs) {
                drop(net, link)
                continue
            }
            // The answer names it: a knocker waits a little for it before the device is listed.
            if (!link.handed && (!link.knocker || link.answered || nowMs - link.madeMs >= NAME_WAIT_MS)) {
                link.handed = true
                hand(link, pipe.socket)
            }
            while (pipe.room()) {
                pipe.put(ReachNative.netStreamRecv(net, calls, link.stream) ?: break)
            }
            var from = 0
            while (true) {
                val data = pipe.pending() ?: break
                val sent = ReachNative.netStreamSend(net, calls, link.stream, data, from)
                from += sent
                if (from >= data.size) {
                    pipe.sent()
                    from = 0
                } else if (sent == 0) {
                    // What went already is not sent again.
                    pipe.keep(from)
                    break
                }
            }
            if (pipe.closed && link.closeMs == 0L && pipe.pending() == null) link.closeMs = nowMs + FLUSH_MS
        }
    }

    internal fun drop(net: Long, link: NetLink) {
        if (link.stream != 0L) ReachNative.netStreamClose(net, calls, link.stream)
        link.stream = 0
        link.pipe?.end()
        link.dead = true
        all.remove(link) // a late meeting finds nothing
    }

    fun clear(net: Long) = all.toList().forEach { drop(net, it) }
}
