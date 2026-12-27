package com.ghostdesk.android.nearby

import java.io.IOException
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.util.concurrent.Callable
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.ThreadPoolExecutor
import java.util.concurrent.TimeUnit

private const val SCAN_THREADS = 50
private const val SCAN_CONNECT_MS = 500

/** Looks for open ports in the /24 around an own address, for networks that drop multicast. */
internal class NearbyScan {
    private val pool = ThreadPoolExecutor(SCAN_THREADS, SCAN_THREADS, 10, TimeUnit.SECONDS, LinkedBlockingQueue()) {
        Thread(it, "nearby-scan").apply { isDaemon = true }
    }.apply { allowCoreThreadTimeOut(true) }

    /** Calls [onOpen] for every other address that takes a connection on [port]. Blocks until all were tried. */
    fun run(own: Inet4Address, port: Int, onOpen: (InetAddress, Int) -> Unit) {
        val base = own.address
        val tries = (1..254).mapNotNull { host ->
            val bytes = base.copyOf().also { it[3] = host.toByte() }
            if (bytes.contentEquals(base)) return@mapNotNull null
            val address = InetAddress.getByAddress(bytes)
            Callable {
                try {
                    Socket().use { it.connect(InetSocketAddress(address, port), SCAN_CONNECT_MS) }
                    onOpen(address, port)
                } catch (_: IOException) {
                    // Nothing listens there.
                }
            }
        }
        pool.invokeAll(tries)
    }
}
