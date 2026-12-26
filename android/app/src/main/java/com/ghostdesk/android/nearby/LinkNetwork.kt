package com.ghostdesk.android.nearby

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.net.ConnectivityManager
import android.net.LinkProperties
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.net.wifi.WifiManager
import android.net.wifi.WifiNetworkSpecifier
import android.os.Build
import android.os.Handler
import android.os.Looper
import androidx.annotation.RequiresApi
import com.ghostdesk.android.data.AppLog
import java.net.Inet4Address
import java.net.InetAddress
import java.net.NetworkInterface
import java.net.Socket
import java.net.URL
import java.net.URLConnection
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger

private const val TAG = "Nearby"
private const val HOST_WAIT_S = 20L
private const val JOIN_WAIT_MS = 30_000

/** The name and password of a network this phone opened; Android chooses both. */
data class LinkHotspot(val ssid: String, val pass: String)

/** The Wi-Fi of this phone, as the service `link` needs it. [host] and [join] block; [cancel] ends their wait. */
interface LinkRadio {
    val canHost: Boolean
    val canJoin: Boolean
    fun host(): LinkHotspot?

    /** Returns the address of who opened the network. */
    fun join(ssid: String, pass: String): InetAddress?
    fun cancel()

    /** Gives the network back. */
    fun close()
}

/**
 * The direct network of the moment. Android keeps mobile data as the way out of a joined network, so whoever wants to
 * talk over it has to say so.
 */
object DirectNetwork {
    /** The joined network; null when none, and while this phone hosts. */
    @Volatile
    var network: Network? = null
        internal set

    /** Of the joined or opened network, so that its devices are let in. */
    @Volatile
    var subnets: List<NearbySubnet> = emptyList()
        internal set

    /** Screens and uploads that run over it. */
    val holds = AtomicInteger()

    @Volatile
    private var joined: List<NearbySubnet> = emptyList()

    internal fun joined(next: Network?, nets: List<NearbySubnet>) {
        network = next
        joined = if (next == null) emptyList() else nets
        subnets = nets
    }

    /** Whether [host], an address as text, is on the joined network. */
    fun reaches(host: String): Boolean {
        if (network == null || !host.all { it.isDigit() || it == '.' }) return false
        val address = runCatching { InetAddress.getByName(host) }.getOrNull() as? Inet4Address ?: return false
        return joined.any { address in it }
    }

    fun socket(): Socket = network?.socketFactory?.createSocket() ?: Socket()

    fun open(url: URL): URLConnection = network?.takeIf { reaches(url.host) }?.openConnection(url) ?: url.openConnection()

    /** For the viewer, a web page, which cannot choose its network. */
    fun bind(context: Context, on: Boolean) {
        context.getSystemService(ConnectivityManager::class.java).bindProcessToNetwork(if (on) network else null)
    }
}

private fun privateAddresses(): Map<InetAddress, Int> = try {
    NetworkInterface.getNetworkInterfaces().toList().filter { it.isUp && !it.isLoopback }
        .flatMap { it.interfaceAddresses }.filter { it.address is Inet4Address && it.address.isSiteLocalAddress }
        .associate { it.address to it.networkPrefixLength.toInt() }
} catch (_: Exception) {
    emptyMap()
}

/** `WifiNetworkSpecifier` to join, `LocalOnlyHotspot` to host. */
internal class AndroidLinkRadio(private val context: Context) : LinkRadio {
    private val wifi get() = context.getSystemService(WifiManager::class.java)
    private val manager get() = context.getSystemService(ConnectivityManager::class.java)

    private var reservation: WifiManager.LocalOnlyHotspotReservation? = null
    private var callback: ConnectivityManager.NetworkCallback? = null

    @Volatile
    private var waiting: CountDownLatch? = null

    override val canHost: Boolean
        get() {
            val needed = if (Build.VERSION.SDK_INT >= 33) Manifest.permission.NEARBY_WIFI_DEVICES
            else Manifest.permission.ACCESS_FINE_LOCATION
            return context.checkSelfPermission(needed) == PackageManager.PERMISSION_GRANTED
        }

    override val canJoin: Boolean get() = Build.VERSION.SDK_INT >= 29

    @SuppressLint("MissingPermission") // checked by canHost
    override fun host(): LinkHotspot? {
        if (!canHost) return null
        val before = privateAddresses().keys
        val latch = CountDownLatch(1)
        waiting = latch
        var given = false
        try {
            wifi.startLocalOnlyHotspot(object : WifiManager.LocalOnlyHotspotCallback() {
                override fun onStarted(started: WifiManager.LocalOnlyHotspotReservation) {
                    synchronized(this@AndroidLinkRadio) {
                        if (given) started.close() else reservation = started // too late: nobody would close it
                    }
                    latch.countDown()
                }

                override fun onFailed(reason: Int) = latch.countDown()
            }, Handler(Looper.getMainLooper()))
            latch.await(HOST_WAIT_S, TimeUnit.SECONDS)
        } catch (e: Exception) {
            AppLog.w(TAG, "The hotspot cannot be opened: ${e.javaClass.simpleName}")
        }
        val open = synchronized(this) {
            given = reservation == null
            reservation
        } ?: return null
        DirectNetwork.joined(null, emptyList())
        // The hotspot's interface may get its address a moment later; without it nobody would be let in.
        var added = emptyMap<InetAddress, Int>()
        for (attempt in 0 until 15) {
            added = privateAddresses().filterKeys { it !in before }
            if (added.isNotEmpty()) break
            Thread.sleep(200)
        }
        DirectNetwork.subnets = added.map { NearbySubnet(it.key, it.value) }
        return named(open)
    }

    @Suppress("DEPRECATION") // the only way before Android 11
    private fun named(open: WifiManager.LocalOnlyHotspotReservation): LinkHotspot? {
        val (ssid, pass) = if (Build.VERSION.SDK_INT >= 30) {
            open.softApConfiguration.let { it.ssid to it.passphrase }
        } else {
            open.wifiConfiguration?.let { it.SSID to it.preSharedKey } ?: (null to null)
        }
        return if (ssid.isNullOrEmpty() || pass.isNullOrEmpty()) null else LinkHotspot(ssid, pass)
    }

    override fun join(ssid: String, pass: String): InetAddress? =
        if (Build.VERSION.SDK_INT >= 29) joinNetwork(ssid, pass) else null

    @RequiresApi(29)
    private fun joinNetwork(ssid: String, pass: String): InetAddress? {
        val latch = CountDownLatch(1)
        waiting = latch
        var gateway: InetAddress? = null
        val next = object : ConnectivityManager.NetworkCallback() {
            override fun onLinkPropertiesChanged(network: Network, properties: LinkProperties) {
                val found = properties.routes.firstNotNullOfOrNull { it.gateway?.takeIf { g -> g is Inet4Address && !g.isAnyLocalAddress } }
                    ?: (if (Build.VERSION.SDK_INT >= 30) properties.dhcpServerAddress else null) ?: return
                gateway = found
                DirectNetwork.joined(network, properties.linkAddresses.map { NearbySubnet(it.address, it.prefixLength) })
                latch.countDown()
            }

            override fun onUnavailable() = latch.countDown()

            override fun onLost(network: Network) {
                if (DirectNetwork.network != network) return
                DirectNetwork.joined(null, emptyList())
                manager.bindProcessToNetwork(null)
            }
        }
        try {
            val specifier = WifiNetworkSpecifier.Builder().setSsid(ssid).setWpa2Passphrase(pass).build()
            val request = NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET).setNetworkSpecifier(specifier).build()
            manager.requestNetwork(request, next, JOIN_WAIT_MS)
            callback = next
            latch.await(JOIN_WAIT_MS + 1_000L, TimeUnit.MILLISECONDS)
        } catch (e: Exception) {
            AppLog.w(TAG, "The network cannot be joined: ${e.javaClass.simpleName}")
        }
        return gateway
    }

    override fun cancel() {
        waiting?.countDown()
    }

    override fun close() {
        synchronized(this) {
            reservation?.close()
            reservation = null
        }
        callback?.let { runCatching { manager.unregisterNetworkCallback(it) } }
        callback = null
        if (DirectNetwork.network != null) manager.bindProcessToNetwork(null)
        DirectNetwork.joined(null, emptyList())
    }
}
