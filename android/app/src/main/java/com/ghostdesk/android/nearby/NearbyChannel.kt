package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import java.util.UUID
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

internal const val NEARBY_IDLE_MS = 30_000L

private const val QUEUE_PACKETS = 512
private const val QUEUE_BYTES = 4 shl 20
internal const val BT_QUEUE_BYTES = 64 shl 10

/** 240 ms of sound; old droppable packets are worth nothing. */
private const val QUEUE_DROPPABLE = 12

/** For the last packets, so that a dropped device is gone within a second. */
private const val BYE_MS = 500L

/** How often the right to the channel is looked at again. */
private const val CHECK_MS = 250L

/** Nothing that still waits goes to a device that lost the right to it, or that does not keep up. */
private val DISCARD = setOf("unpaired", "hidden", "slow", "invalid")

private val watch = ScheduledThreadPoolExecutor(1) { Thread(it, "nearby-channels").apply { isDaemon = true } }.apply {
    removeOnCancelPolicy = true
    setKeepAliveTime(10, TimeUnit.SECONDS)
    allowCoreThreadTimeOut(true)
}

/**
 * An open connection to [peer] for one service, carrying packets both ways. One thread reads, one writes. [revoked]
 * says why the channel may no longer stay, or null. After [quietMs] without a packet but pings it closes with
 * `quiet`; 0: never. Safe from any thread.
 */
class NearbyChannel(
    private val link: NearbyLink, val peer: String, private val ticket: NearbyTicket, val incoming: Boolean = false,
    val tag: Any? = null, private val idleMs: Long = NEARBY_IDLE_MS, private val clock: () -> Long = ::nearbyClock,
    private val quietMs: Long = 0, val overBluetooth: Boolean = false, val route: NearbyRoute? = null,
    private val revoked: () -> String? = { null }
) {
    val queueBytes: Int = if (overBluetooth) BT_QUEUE_BYTES else QUEUE_BYTES
    val id: String = UUID.randomUUID().toString()

    /** Where this connection goes. */
    val peerAddress: java.net.InetAddress? get() = link.address

    private val openNow = MutableStateFlow(true)

    /** False once it is ending. */
    val open: StateFlow<Boolean> = openNow.asStateFlow()

    /** Guards what follows. Never held while reading, writing or calling out. */
    private val lock = Object()
    private val queue = ArrayDeque<NearbyPacket>()
    private var bytes = 0
    private var closing = false
    private var closingAt = 0L
    private var reason = ""

    /** When a packet other than a ping last went out or came in. */
    private var movedAt = clock()

    /** When the write that runs began; 0 between writes. */
    @Volatile
    private var writingSince = 0L

    private lateinit var writer: Thread
    private var watching: java.util.concurrent.ScheduledFuture<*>? = null

    /** Bytes that wait to be written. */
    val backlog: Int get() = synchronized(lock) { bytes }

    /** Queues one packet; never blocks. A [droppable] one may give way to a newer one. [owned]: caller will not modify [data]. */
    fun send(kind: Int, data: ByteArray, droppable: Boolean = false, owned: Boolean = false): Boolean {
        if (kind !in 1..255 || data.size >= NearbyPacket.MAX || kind == NearbyPacket.JSON && data.size > NearbyPacket.JSON_MAX) {
            return false
        }
        val packet = NearbyPacket(kind, if (owned) data else data.copyOf(), droppable)
        synchronized(lock) {
            if (closing) return false
            if (droppable && queue.count { it.droppable } >= QUEUE_DROPPABLE) dropOldest()
            while (full(packet) && dropOldest()) Unit
            if (!full(packet)) {
                add(packet)
                movedAt = clock()
                return true
            }
        }
        if (!droppable) close("slow")
        return false
    }

    fun send(message: JsonObject): Boolean = send(NearbyPacket.JSON, message.toString().toByteArray())

    /** Sends what is left and then `bye`. Does nothing once it is ending. */
    fun close(why: String = "ended") {
        val word = if (nearbyServiceWord(why)) why else "ended"
        synchronized(lock) {
            if (closing) return
            ending(word)
            if (word in DISCARD) clear()
            val bye = buildJsonObject { put("t", "bye"); put("reason", word) }
            add(NearbyPacket(NearbyPacket.JSON, bye.toString().toByteArray()))
        }
    }

    /** Ends without a word: the peer said it already, or cannot be told. */
    private fun end(why: String) = synchronized(lock) {
        if (closing) return
        ending(why)
        clear()
        lock.notifyAll()
    }

    private fun ending(why: String) {
        closing = true
        closingAt = clock()
        reason = why
        openNow.value = false
    }

    private fun full(packet: NearbyPacket) = queue.size >= QUEUE_PACKETS || bytes + packet.size > queueBytes

    private fun dropOldest(): Boolean {
        val old = queue.indexOfFirst { it.droppable }
        if (old >= 0) bytes -= queue.removeAt(old).size
        return old >= 0
    }

    private fun add(packet: NearbyPacket) {
        queue.addLast(packet)
        bytes += packet.size
        lock.notifyAll()
    }

    private fun clear() {
        queue.clear()
        bytes = 0
    }

    /** Starts writing and watching. [receive] must follow. */
    internal fun start() {
        synchronized(lock) { movedAt = clock() }
        link.onTick = {}
        link.allow(idleMs)
        writer = thread(name = "nearby-channel-write", isDaemon = true) { write() }
        watching = watch.scheduleWithFixedDelay(::look, CHECK_MS, CHECK_MS, TimeUnit.MILLISECONDS)
    }

    /** Reads on this thread until the end, then closes the connection. Returns why it ended. */
    internal fun receive(onPacket: (Int, ByteArray) -> Unit): String {
        try {
            read(onPacket)
        } catch (e: NearbyException) {
            close(e.reason)
            drain()
        } catch (_: Exception) {
            end("connection")
        } catch (e: Throwable) { // errors too, such as no memory
            AppLog.e("Nearby", "A channel failed: $e")
            end("connection")
        }
        end("connection") // does nothing when it is ending already
        runCatching { writer.join() }
        watching?.cancel(false)
        link.finish(BYE_MS)
        return synchronized(lock) { reason }
    }

    private fun read(onPacket: (Int, ByteArray) -> Unit) {
        while (true) {
            link.allow(idleMs)
            val packet = NearbyPacket.read(link.input)
            if (!openNow.value) return drain()
            if (packet.kind == NearbyPacket.PING) continue
            synchronized(lock) { movedAt = clock() }
            if (packet.kind == NearbyPacket.JSON) {
                if (packet.data.size > NearbyPacket.JSON_MAX) throw NearbyException("invalid")
                val fields = runCatching { decode(JsonObject.serializer(), String(packet.data)) }.getOrNull() ?: continue
                val type = (fields["t"] as? JsonPrimitive)?.takeIf { it.isString }?.content ?: continue
                if (type == "bye") {
                    val why = (fields["reason"] as? JsonPrimitive)?.content.orEmpty()
                    return end(if (nearbyServiceWord(why)) why else "ended")
                }
            }
            link.pause { onPacket(packet.kind, packet.data) } // a slow service is not the peer's silence
        }
    }

    /** After our `bye`: what still comes is discarded until the peer closes, so that it can go on writing. */
    private fun drain() {
        runCatching {
            val sink = ByteArray(4096)
            while (link.input.read(sink) >= 0) Unit
        }
    }

    private fun write() {
        var ping = clock() + idleMs / 3
        try {
            while (true) {
                val packet = synchronized(lock) {
                    while (queue.isEmpty() && !closing && clock() < ping) lock.wait(maxOf(1, ping - clock()))
                    if (!closing && clock() >= ping) {
                        val beat = NearbyPacket(NearbyPacket.PING, ByteArray(0))
                        if (!full(beat)) add(beat) // a full queue says enough
                        ping = clock() + idleMs / 3
                    }
                    queue.removeFirstOrNull()?.also { bytes -= it.size }
                } ?: if (synchronized(lock) { closing }) return else continue
                writingSince = clock()
                link.output.write(packet.encode())
                link.output.flush()
                writingSince = 0
            }
        } catch (_: Exception) {
            end("connection")
            link.abort()
        }
    }

    private fun look() {
        try {
            if (ticket.cancelled) close("ended")
            revoked()?.let(::close)
            if (quietMs > 0 && synchronized(lock) { clock() - movedAt >= quietMs }) close("quiet")
        } catch (e: Exception) { // without an answer nothing may go on
            AppLog.e("Nearby", "A channel cannot be checked: $e")
            close("ended")
        }
        val since = writingSince
        if (since != 0L && clock() - since > idleMs) {
            end("connection")
            link.abort()
        }
        if (synchronized(lock) { closing && clock() - closingAt >= BYE_MS }) link.abort()
    }
}
