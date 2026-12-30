package com.ghostdesk.android.nearby

import java.io.Closeable
import java.io.InputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketAddress
import java.net.SocketTimeoutException
import java.util.concurrent.atomic.AtomicBoolean

/** A stream that can wait for its next byte: without it nobody looks up while the other side is silent. */
interface TimedInput {
    /** True once a read will not block, at the end of the stream too; false after [ms] of silence. */
    fun await(ms: Long): Boolean
}

/**
 * Adapts a pair of blocking byte streams (such as a Bluetooth L2CAP socket or an in-memory pipe)
 * to the [Socket] contract expected by [SSLSocket] and [NearbyWatchdog].
 *
 * A socket timeout holds for a source that is a [TimedInput]; for another one (Bluetooth) it does nothing, and
 * [NearbyWatchdog] ends blocked reads and writes by calling [close].
 */
class StreamSocket(
    private val source: InputStream,
    private val sink: OutputStream,
    private val onClose: () -> Unit = {}
) : Socket() {
    private val closed = AtomicBoolean(false)
    private val inputShut = AtomicBoolean(false)
    private val outputShut = AtomicBoolean(false)

    @Volatile
    private var noDelay = true

    @Volatile
    private var timeoutMs = 0

    private val loopback: InetAddress = InetAddress.getLoopbackAddress()
    private val loopbackAddress: SocketAddress = InetSocketAddress(loopback, 0)

    private val timed = if (source !is TimedInput) source else object : InputStream() {
        override fun read(): Int = ByteArray(1).let { if (read(it, 0, 1) < 0) -1 else it[0].toInt() and 0xFF }

        override fun read(buffer: ByteArray, offset: Int, length: Int): Int {
            val ms = timeoutMs
            if (length > 0 && ms > 0 && !source.await(ms.toLong())) throw SocketTimeoutException()
            return source.read(buffer, offset, length)
        }

        override fun available(): Int = source.available()
    }

    override fun getInputStream(): InputStream = timed

    override fun getOutputStream(): OutputStream = sink

    override fun getInetAddress(): InetAddress = loopback

    override fun getLocalAddress(): InetAddress = loopback

    override fun getPort(): Int = 0

    override fun getLocalPort(): Int = 0

    override fun getRemoteSocketAddress(): SocketAddress = loopbackAddress

    override fun getLocalSocketAddress(): SocketAddress = loopbackAddress

    override fun isConnected(): Boolean = !closed.get()

    override fun isBound(): Boolean = !closed.get()

    override fun isClosed(): Boolean = closed.get()

    override fun isInputShutdown(): Boolean = inputShut.get() || closed.get()

    override fun isOutputShutdown(): Boolean = outputShut.get() || closed.get()

    override fun setTcpNoDelay(on: Boolean) {
        noDelay = on
    }

    override fun getTcpNoDelay(): Boolean = noDelay

    override fun setSoTimeout(timeout: Int) {
        timeoutMs = timeout
    }

    override fun getSoTimeout(): Int = timeoutMs

    override fun shutdownInput() {
        inputShut.set(true)
    }

    override fun shutdownOutput() {
        outputShut.set(true)
    }

    override fun close() {
        if (!closed.compareAndSet(false, true)) return
        inputShut.set(true)
        outputShut.set(true)
        source.closeQuietly()
        sink.closeQuietly()
        try {
            onClose()
        } catch (_: Exception) {
            // Cleanup must never mask the primary close or error path.
        }
    }

    private fun Closeable.closeQuietly() {
        try {
            close()
        } catch (_: Exception) {
            // Already closed or broken.
        }
    }
}
