package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import java.io.IOException
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.ConcurrentHashMap
import kotlin.concurrent.thread

private const val PORT = 7445
private const val TAG = "Nearby"

/**
 * The port that other devices connect to. [admit] decides at once about each connection, and [serve] runs on a thread of
 * its own; the connection is closed afterwards.
 */
internal class NearbyListener(
    private val admit: (Socket) -> NearbyGuard.Visit?, private val serve: (Socket, NearbyGuard.Visit, NearbyTicket) -> Unit
) {
    /** Of every open connection, also before it has asked anything. */
    private val tickets = ConcurrentHashMap.newKeySet<NearbyTicket>()

    @Volatile
    private var open: ServerSocket? = null

    /** Null while closed. */
    val port: Int? get() = open?.localPort

    /** Does nothing when open. */
    fun open() {
        if (open == null) open = listen()
    }

    /** Connections go on. */
    fun close() {
        open?.close()
        open = null
    }

    fun cancelAll() = tickets.forEach { it.cancel() }

    private fun listen(): ServerSocket? {
        for (port in listOf(PORT, 0)) {
            val socket = ServerSocket()
            try {
                socket.reuseAddress = true
                socket.bind(InetSocketAddress(port))
                thread(name = "nearby-listen", isDaemon = true) { acceptFrom(socket) }
                return socket
            } catch (e: IOException) {
                socket.close()
                AppLog.w(TAG, "Port $port cannot be opened: $e")
            }
        }
        return null
    }

    private fun acceptFrom(listener: ServerSocket) {
        while (!listener.isClosed) {
            val socket = try {
                listener.accept()
            } catch (_: IOException) {
                // Closed, or out of descriptors for a moment.
                if (!listener.isClosed) Thread.sleep(200)
                continue
            }
            val visit = admit(socket)
            if (visit == null) {
                runCatching { socket.close() }
                continue
            }
            track(socket, visit, listener::isClosed)
        }
    }

    /** Runs [serve] on a daemon thread, tracking its ticket for [cancelAll] and closing everything on exit. */
    internal fun track(socket: Socket, visit: NearbyGuard.Visit, closed: () -> Boolean = { false }) {
        thread(name = "nearby-receive", isDaemon = true) {
            val ticket = NearbyTicket()
            tickets += ticket
            if (closed()) ticket.cancel() // stopped before it was in the list
            try {
                serve(socket, visit, ticket)
            } catch (e: Throwable) { // nothing a stranger sends may end the app
                AppLog.e(TAG, "Receiving failed: $e")
            } finally {
                tickets -= ticket
                visit.close()
                socket.closeQuietly()
            }
        }
    }
}
