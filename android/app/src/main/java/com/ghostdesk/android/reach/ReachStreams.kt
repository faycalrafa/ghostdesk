package com.ghostdesk.android.reach

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbySubnet
import com.ghostdesk.android.nearby.StreamSocket
import com.ghostdesk.android.nearby.TimedInput
import com.ghostdesk.android.nearby.nearbySecureStream
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.throwawayIdentity
import com.ghostdesk.android.nearby.writeFrame
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.Socket
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.TimeUnit
import kotlinx.serialization.json.JsonObjectBuilder
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/* The streams inside a `reach` channel (contract R3, icm/docs/reach.md). */

internal const val REACH_SERVICE = "reach"
private const val TICK_MS = 500L
private const val HELLO_MS = 10_000L
internal const val REACH_JSON = 1
internal const val REACH_DATA = 0x80
internal const val REACH_DGRAM = 0x81
internal const val REACH_DGRAM_MAX = 1400
internal const val REACH_CHUNK = 65536
internal const val REACH_WINDOW = 1 shl 20
internal const val REACH_MORE = 256 shl 10
internal const val REACH_STREAMS_MAX = 32

/* A channel holds 512 packets and closes as `slow` when it is full. */
private const val BACKLOG_MAX = 1 shl 20
private const val QUEUED_MAX = 400
private const val DRAIN_MS = 10L

/** The open channel under the streams. [send] and [close] never block. */
internal interface ReachWire {
    val backlog: Int
    fun send(kind: Int, data: ByteArray): Boolean
    fun close(why: String)
}

/** A [NearbyChannel] as a wire; equal for the same channel. */
internal data class ChannelWire(val channel: NearbyChannel) : ReachWire {
    override val backlog: Int get() = channel.backlog
    override fun send(kind: Int, data: ByteArray) = channel.send(kind, data, droppable = kind == REACH_DGRAM)
    override fun close(why: String) = channel.close(why)
}

internal class ReachClaim(val id: String, var name: String, var user: String, var type: String, val node: Boolean) {
    var proved = false
    var triedMs: Long? = null
}

/** One `reach` channel. Everything in it, and in its streams, is guarded by [lock]. */
internal class ReachLink(
    val lock: Object, val wire: ReachWire, val device: String, val name: String, val user: String, val type: String,
    val incoming: Boolean, val node: Boolean, val openedMs: Long
) {
    val streams = HashMap<Long, ReachStream>()

    /** The opener of the channel uses odd numbers, the other side even ones. */
    var nextS = if (incoming) 2L else 1L
    var peerS = 0L
    var claims = emptyList<ReachClaim>()
    var dead = false

    /** Another channel to the same device stays in place of this one. */
    var dup = false

    /** It was made over the Internet. */
    var wan = false

    /** Packets since the channel's queue was last empty. */
    private var queued = 0

    fun say(type: String, s: Long, more: JsonObjectBuilder.() -> Unit = {}) {
        wire.send(REACH_JSON, buildJsonObject { put("t", type); put("s", s); more() }.toString().toByteArray())
    }

    fun maySend(): Boolean {
        val backlog = wire.backlog
        if (backlog == 0) queued = 0
        return backlog < BACKLOG_MAX && queued < QUEUED_MAX
    }

    fun sendData(s: Long, bytes: ByteArray, offset: Int, length: Int) {
        val frame = ByteArray(4 + length)
        for (i in 0..3) frame[i] = (s ushr (24 - 8 * i)).toByte()
        bytes.copyInto(frame, 4, offset, offset + length)
        queued++
        if (!wire.send(REACH_DATA, frame)) throw IOException("The channel is closed")
    }

    /** The channel is over: what was received is still read, then every stream ends. */
    fun end() {
        dead = true
        streams.values.forEach { it.gone = true }
        streams.clear()
        lock.notifyAll()
    }
}

/** One stream: two bounded pipes, given to the present code as a socket. */
internal class ReachStream(private val link: ReachLink, val s: Long) {
    private val lock = link.lock

    /** The far side took it. */
    var open = false

    /** The far side said `shut`, or the channel ended. */
    var gone = false
    private var closed = false
    private val chunks = ArrayDeque<ByteArray>()
    private var offset = 0
    private var held = 0
    private var taken = 0
    var unconfirmed = 0

    /** Who is at the far end. */
    var peer = ""

    /** For datagrams alone: its socket reads the end, and closing that socket leaves the stream. */
    var dgram = false
        private set

    fun carryDatagrams() = synchronized(lock) {
        dgram = true
        chunks.clear()
        held = 0
        offset = 0
        lock.notifyAll()
    }

    /** False when the far side sent more than the window allows. */
    fun put(data: ByteArray): Boolean {
        if (held + data.size > REACH_WINDOW) return false
        chunks.addLast(data)
        held += data.size
        lock.notifyAll()
        return true
    }

    /** Ends it from here; the far side hears of it unless it ended it. */
    fun drop(why: String = "ended") = synchronized(lock) {
        if (closed) return@synchronized
        closed = true
        chunks.clear()
        if (link.streams.remove(s) != null && !gone && !link.dead) link.say("shut", s) { put("why", why) }
        lock.notifyAll()
    }

    private val input = object : InputStream(), TimedInput {
        override fun await(ms: Long): Boolean = synchronized(lock) {
            val end = System.nanoTime() + ms * 1_000_000
            while (chunks.isEmpty() && !gone && !closed && !dgram) {
                val left = (end - System.nanoTime()) / 1_000_000
                if (left <= 0) return false
                lock.wait(left)
            }
            true
        }

        override fun read(): Int = ByteArray(1).let { if (read(it, 0, 1) < 0) -1 else it[0].toInt() and 0xFF }

        override fun read(buffer: ByteArray, at: Int, length: Int): Int = synchronized(lock) {
            if (length == 0) return 0
            while (chunks.isEmpty()) {
                if (gone || closed || dgram) return -1
                lock.wait()
            }
            val chunk = chunks.first()
            val got = minOf(length, chunk.size - offset)
            chunk.copyInto(buffer, at, offset, offset + got)
            offset += got
            if (offset == chunk.size) {
                chunks.removeFirst()
                offset = 0
            }
            held -= got
            taken += got
            if (taken >= REACH_MORE && !gone && !closed) {
                val bytes = taken
                link.say("more", s) { put("n", bytes) }
                taken = 0
            }
            got
        }

        override fun available(): Int = synchronized(lock) { held }
    }

    private val output = object : OutputStream() {
        override fun write(byte: Int) = write(byteArrayOf(byte.toByte()), 0, 1)

        override fun write(buffer: ByteArray, at: Int, length: Int) = synchronized(lock) {
            var done = 0
            while (done < length) {
                if (gone || closed || dgram || link.dead) throw IOException("The stream is closed")
                val room = REACH_WINDOW - unconfirmed
                if (room <= 0 || !link.maySend()) {
                    lock.wait(DRAIN_MS) // the channel drains without telling
                    continue
                }
                val part = minOf(length - done, room, REACH_CHUNK)
                link.sendData(s, buffer, at + done, part)
                unconfirmed += part
                done += part
            }
        }
    }

    val socket: Socket = StreamSocket(input, output) { if (!dgram) drop() }
}

/**
 * The hello through a stream. While only paired devices may reach this phone, a stranger is asked with a throwaway
 * key, so that it does not learn who asks.
 */
internal fun reachHello(socket: Socket, id: String, identity: NearbyIdentity, open: Boolean): NearbyHello? = try {
    val link = nearbySecureStream(socket, id, if (open) identity else throwawayIdentity(), client = true)
    try {
        link.allow(HELLO_MS)
        writeFrame(link.output, NearbyHello().encode())
        NearbyHello.parse(readFrame(link.input), answer = true)
    } finally {
        link.abort()
    }
} catch (e: Exception) {
    AppLog.w("Nearby", "A device behind another cannot be asked: ${e.javaClass.simpleName}")
    null
}

/** The service as [com.ghostdesk.android.nearby.NearbyHub] uses it; it looks around on [worker]. */
internal fun createReach(
    worker: ScheduledExecutorService, services: () -> NearbyServices, identity: () -> NearbyIdentity, name: () -> String,
    everyone: () -> Boolean, trusts: (String) -> Boolean, friend: (String) -> Boolean, active: () -> Boolean,
    devices: () -> List<NearbyDevice>, outer: () -> List<NearbySubnet>, incoming: (Socket, String) -> Unit,
    onDevices: (List<NearbyDevice>) -> Unit
): ReachService {
    val reach = ReachService(
        { identity().id }, everyone, trusts, friend, active, devices, outer,
        { device, args, failed ->
            services().open(device, REACH_SERVICE, args) { channel, _ -> if (channel == null) failed() } == null
        },
        incoming, { socket, id -> reachHello(socket, id, identity(), everyone() || trusts(id)) },
        onDevices = { list -> worker.execute { onDevices(list) } }
    )
    worker.scheduleWithFixedDelay({
        runCatching(reach::tick).onFailure { AppLog.w("Nearby", "Reaching further failed: $it") }
    }, TICK_MS, TICK_MS, TimeUnit.MILLISECONDS)
    return reach
}
