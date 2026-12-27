package com.ghostdesk.android.call

import com.ghostdesk.android.data.AppLog
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import kotlin.concurrent.thread

/* This phone's WebRTC sends to a UDP socket here, as if it were the other side; what it sends goes through a stream of
 * `reach` (R3, kind 0x81), and what comes from there goes back to it. As gd_call_bridge.c. */

private const val DATAGRAM_MAX = 1400
private const val AGAIN_MS = 1000L // between two tries for a stream

/** The datagrams of `reach`. [open] blocks. */
internal interface CallDatagrams {
    fun send(to: String, data: ByteArray): Boolean
    fun open(to: String): Boolean
    fun close(to: String)
}

/** The other side's address, as a candidate. */
internal fun candidateOf(ip: String, port: Int): String = "candidate:lo 1 udp 1 $ip $port typ host"

/** The first address of this phone on a network, else 127.0.0.1. */
private fun ownAddress(): InetAddress = runCatching {
    NetworkInterface.getNetworkInterfaces().toList().filter { it.isUp && !it.isLoopback }
        .flatMap { it.inetAddresses.toList() }.first { it is Inet4Address }
}.getOrElse { InetAddress.getByName("127.0.0.1") }

private fun isOwn(address: InetAddress) =
    address.isLoopbackAddress || runCatching { NetworkInterface.getByInetAddress(address) != null }.getOrDefault(false)

internal class CallBridge(private val reach: CallDatagrams, private val peer: String) : CallDatagramBridge {
    private val socket = DatagramSocket(InetSocketAddress(ownAddress(), 0))

    @Volatile
    private var last: InetSocketAddress? = null

    override val candidate = candidateOf(socket.localAddress.hostAddress.orEmpty(), socket.localPort)

    init {
        thread(name = "nearby-call-bridge", isDaemon = true) {
            val buffer = ByteArray(2048)
            var tried = -AGAIN_MS
            try {
                while (!socket.isClosed) {
                    val packet = DatagramPacket(buffer, buffer.size)
                    socket.receive(packet)
                    // Only this phone's own programs, and no datagram larger than R3 carries.
                    if (packet.length !in 1..DATAGRAM_MAX || !isOwn(packet.address)) continue
                    last = packet.socketAddress as InetSocketAddress
                    val data = buffer.copyOf(packet.length)
                    if (reach.send(peer, data)) continue
                    val now = System.nanoTime() / 1_000_000
                    if (now - tried < AGAIN_MS) continue
                    tried = now
                    if (reach.open(peer)) reach.send(peer, data)
                }
            } catch (e: Exception) {
                if (!socket.isClosed) AppLog.w("Call", "The way through another device ended: ${e.javaClass.simpleName}")
            }
            runCatching { reach.close(peer) }
        }
    }

    override fun give(data: ByteArray) {
        val to = last ?: return
        // Never blocks for long; a datagram that cannot go is dropped.
        runCatching { socket.send(DatagramPacket(data, data.size, to)) }
    }

    override fun stop() = socket.close()
}
