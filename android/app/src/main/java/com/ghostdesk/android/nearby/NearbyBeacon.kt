package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import java.io.IOException
import java.net.DatagramPacket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.MulticastSocket
import java.net.NetworkInterface
import java.net.SocketAddress
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.intOrNull

internal const val BEACON_PORT = 7445
private const val BEACON_GROUP = "224.0.0.169"
private const val BEACON_MAX = 512
private const val BEACON_EVERY_MS = 20_000L
private val BEACON_BURST_MS = longArrayOf(100, 500, 2_000)
private const val TAG = "NearbyBeacon"

internal data class Beacon(val id: String, val port: Int)

/** The beacon in the first [length] bytes; null when it breaks the contract. */
internal fun parseBeacon(data: ByteArray, length: Int = data.size): Beacon? {
    if (length !in 1..BEACON_MAX || length > data.size) return null
    val json = runCatching { Json.parseToJsonElement(String(data, 0, length, Charsets.UTF_8)) }.getOrNull() as? JsonObject
        ?: return null
    fun text(key: String) = (json[key] as? JsonPrimitive)?.takeIf { it.isString }?.content
    fun number(key: String) = (json[key] as? JsonPrimitive)?.takeIf { !it.isString }?.intOrNull
    val id = text("id") ?: return null
    val port = number("port") ?: return null
    if (number("v") != 1 || text("t") != "here" || nearbyCode(id) == null || port !in 1..65535) return null
    return Beacon(id, port)
}

/**
 * Says "here" by multicast on every own network and hears others. It names nothing and proves nothing.
 * All functions are called on [worker]; [onHeard] is called on a reading thread.
 */
internal class NearbyBeacon(
    private val worker: ScheduledExecutorService,
    private val interfaces: () -> List<Pair<NetworkInterface, NearbySubnet>>,
    private val own: () -> Pair<String, Int>?,
    private val onHeard: (InetAddress, Int) -> Unit
) {
    private val sockets = LinkedHashMap<String, MulticastSocket>()
    private val failed = HashSet<String>()
    private val bursts = mutableListOf<ScheduledFuture<*>>()
    private var every: ScheduledFuture<*>? = null

    val running: Boolean get() = every != null

    fun start() {
        if (running) return
        sync()
        every = worker.scheduleWithFixedDelay({
            guarded {
                sync()
                send()
            }
        }, BEACON_EVERY_MS, BEACON_EVERY_MS, TimeUnit.MILLISECONDS)
        burst()
    }

    fun stop() {
        every?.cancel(false)
        every = null
        cancelBursts()
        closeAll()
        failed.clear()
    }

    /** After a network change: a membership does not outlive the link it was made on. */
    fun restart() {
        if (!running) return
        closeAll()
        sync()
        burst()
    }

    fun burst() {
        if (!running) return
        cancelBursts()
        BEACON_BURST_MS.forEach { bursts.add(worker.schedule({ guarded(::send) }, it, TimeUnit.MILLISECONDS)) }
    }

    private fun cancelBursts() {
        bursts.forEach { it.cancel(false) }
        bursts.clear()
    }

    private fun closeAll() {
        sockets.values.forEach { it.close() }
        sockets.clear()
    }

    private fun guarded(block: () -> Unit) = try {
        block()
    } catch (e: Exception) {
        AppLog.w(TAG, "The beacon failed: $e")
    }

    /** Opens a socket for each new interface address and closes those of gone ones. */
    private fun sync() {
        val wanted = LinkedHashMap<String, NetworkInterface>()
        for ((iface, subnet) in interfaces()) {
            for (address in iface.inetAddresses.toList()) {
                if (address is Inet4Address && address in subnet) wanted["${iface.name}/${address.hostAddress}"] = iface
            }
        }
        sockets.entries.removeAll { (key, socket) -> (key !in wanted || socket.isClosed).also { if (it) socket.close() } }
        for ((key, iface) in wanted) {
            if (key !in sockets) open(key, iface)?.let { sockets[key] = it }
        }
    }

    private fun open(key: String, iface: NetworkInterface): MulticastSocket? {
        var socket: MulticastSocket? = null
        return try {
            socket = MulticastSocket(null as SocketAddress?).apply {
                reuseAddress = true
                bind(InetSocketAddress("0.0.0.0", BEACON_PORT))
                joinGroup(InetSocketAddress(InetAddress.getByName(BEACON_GROUP), 0), iface)
                networkInterface = iface
                timeToLive = 1
            }
            read(socket)
            socket
        } catch (e: Exception) {
            socket?.close()
            if (failed.add(key)) AppLog.w(TAG, "No beacon on ${iface.name}: $e")
            null
        }
    }

    private fun read(socket: MulticastSocket) {
        thread(name = "nearby-beacon", isDaemon = true) {
            val packet = DatagramPacket(ByteArray(BEACON_MAX + 1), BEACON_MAX + 1)
            try {
                while (true) {
                    packet.length = BEACON_MAX + 1
                    socket.receive(packet)
                    val beacon = parseBeacon(packet.data, packet.length) ?: continue
                    if (beacon.id != own()?.first) onHeard(packet.address, beacon.port)
                }
            } catch (e: Exception) {
                if (!socket.isClosed) AppLog.w(TAG, "The beacon stopped listening: $e")
                socket.close()
            }
        }
    }

    private fun send() {
        val (id, port) = own() ?: return
        val data = """{"v":1,"t":"here","id":"$id","port":$port}""".toByteArray()
        val group = InetAddress.getByName(BEACON_GROUP)
        for (socket in sockets.values) {
            try {
                socket.send(DatagramPacket(data, data.size, group, BEACON_PORT))
            } catch (e: IOException) {
                AppLog.w(TAG, "The beacon could not be sent: $e")
            }
        }
    }
}
