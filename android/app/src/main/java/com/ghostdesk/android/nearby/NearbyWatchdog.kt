package com.ghostdesk.android.nearby

import java.io.Closeable
import java.net.Socket
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit

/** How long whoever uses the connection has to end it in an orderly way. */
internal const val NEARBY_GRACE_MS = 500L
private const val LOOK_MS = 100L

/**
 * Closes [socket] when its time is up. This has to come from outside: a peer that sends a byte now and then
 * keeps a read or a write blocked, which then notices neither a deadline nor that the user cancelled.
 */
internal class NearbyWatchdog(private val socket: Socket, private val clock: () -> Long) : Closeable {
    @Volatile
    private var deadline = Long.MAX_VALUE
    private val task = worker.scheduleWithFixedDelay(
        { if (clock() - NEARBY_GRACE_MS > deadline) socket.closeQuietly() }, LOOK_MS, LOOK_MS, TimeUnit.MILLISECONDS
    )

    val late: Boolean get() = clock() > deadline

    fun allow(ms: Long) {
        deadline = clock() + ms
    }

    /** Runs [block] without counting its time. For work of this device's own. */
    fun <T> pause(block: () -> T): T {
        val left = deadline - clock()
        deadline = Long.MAX_VALUE
        try {
            return block()
        } finally {
            allow(left)
        }
    }

    /** Stops watching; the socket stays open. */
    override fun close() {
        task.cancel(false)
    }

    companion object {
        private val worker = ScheduledThreadPoolExecutor(1) { Thread(it, "nearby-watchdog").apply { isDaemon = true } }.apply {
            removeOnCancelPolicy = true
            setKeepAliveTime(10, TimeUnit.SECONDS)
            allowCoreThreadTimeOut(true)
        }

        fun closeSoon(socket: Socket) {
            worker.schedule({ socket.closeQuietly() }, NEARBY_GRACE_MS, TimeUnit.MILLISECONDS)
        }
    }
}

internal fun Socket.closeQuietly() {
    try {
        close()
    } catch (_: Exception) {
        // Nothing left to close.
    }
}
