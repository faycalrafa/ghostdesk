package com.ghostdesk.android.nearby

import android.content.Context
import android.net.ConnectivityManager
import android.net.LinkProperties
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.net.wifi.WifiManager
import android.os.Build
import androidx.annotation.RequiresApi
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.tv.isTv
import java.io.IOException
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.charset.CharacterCodingException
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

private const val SERVICE = "_ghostdesk-share._tcp"
private const val DEVICES_MAX = 64
private const val DEVICES_PER_ADDRESS = 8
private const val RETRY_MS = 5_000L
private const val RESOLVE_MS = 10_000L
private const val ROUND_MS = 20_000L
private const val RESTART_DEBOUNCE_MS = 800L
private const val PROBE_MS = 1_000
private const val TAG = "Nearby"
private val EXCLUDED_IFACE_PREFIXES = listOf("tun", "tap", "tailscale", "wg", "rmnet", "ccmni", "pdp", "clat", "v4-", "dummy")

/** Route kinds in B6 priority order: LAN -> DIRECT -> TAILNET -> BLUETOOTH. */
enum class NearbyRouteKind { LAN, DIRECT, TAILNET, BLUETOOTH }

/** Where a device can be reached. [host] is the name of the saved computer that was asked and found there, if any. */
data class NearbyRoute(
    val address: InetAddress,
    val port: Int,
    val kind: NearbyRouteKind = NearbyRouteKind.LAN,
    val host: String = "",
    val btAddress: String = "",
    val btPsm: Int = 0
) {
    constructor(
        address: InetAddress,
        port: Int,
        tailnet: Boolean,
        host: String = ""
    ) : this(
        address = address,
        port = port,
        kind = if (tailnet) NearbyRouteKind.TAILNET else NearbyRouteKind.LAN,
        host = host
    )

    val tailnet: Boolean get() = kind == NearbyRouteKind.TAILNET
    val direct: Boolean get() = kind == NearbyRouteKind.DIRECT
    val bluetooth: Boolean get() = kind == NearbyRouteKind.BLUETOOTH

    companion object {
        /** A Bluetooth L2CAP route with no IP address. */
        fun bluetooth(btAddress: String, btPsm: Int): NearbyRoute = NearbyRoute(
            address = InetAddress.getLoopbackAddress(),
            port = 0,
            kind = NearbyRouteKind.BLUETOOTH,
            btAddress = btAddress,
            btPsm = btPsm
        )
    }
}

/**
 * Another device, on this network, direct link, Tailscale, or Bluetooth. [name] is what it calls itself and proves
 * nothing; [code] does. [routes] holds at least one, sorted by [NearbyRouteKind] priority.
 */
data class NearbyDevice(
    val id: String, val name: String, val type: String, val routes: List<NearbyRoute>, val paired: Boolean = false,
    /** The username it claims, or the stored one of a paired device; empty when it has none. */
    val user: String = "",
    /** It has our username, but another passkey. */
    val mismatch: Boolean = false,
    val removed: Boolean = false, // by the owner of this phone
    val form: String = "" // "tv" or empty, as announced
) {
    constructor(id: String, name: String, type: String, address: InetAddress, port: Int) :
        this(id, name, type, listOf(NearbyRoute(address, port)))

    val address: InetAddress get() = routes.first().address
    val port: Int get() = routes.first().port
    val code: String get() = nearbyCode(id).orEmpty()
}

/** The announced device; null when it is [ownId] itself, not on one of [subnets], or breaks the contract. */
internal fun announcedDevice(
    txt: Map<String, ByteArray?>, addresses: List<InetAddress>, port: Int, ownId: String, subnets: List<NearbySubnet>
): NearbyDevice? {
    fun value(key: String): String? = try {
        txt[key]?.let { Charsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(it)).toString() }
    } catch (_: CharacterCodingException) {
        null
    }
    val id = value("id")?.lowercase()
    val name = value("name")
    val address = addresses.firstOrNull { isNearbyAddress(it, subnets) && !it.isLoopbackAddress }
    if (value("v") != "1" || id == null || nearbyCode(id) == null || id == ownId) return null
    if (name == null || name.toByteArray().size !in 1..NEARBY_NAME_MAX) return null
    if (address == null || port !in 1..65535) return null
    // An unknown type is shown as a desktop, as in an offer.
    val type = if (value("type") == "phone") "phone" else "desktop"
    val user = value("user")?.let(::nearbyUser).orEmpty()
    return NearbyDevice(id, nearbyName(name), type, address, port).copy(user = user, form = if (value("form") == "tv") "tv" else "")
}

/** Whether [others] already list as many devices at its address as one may have. */
internal fun nearbyCrowded(device: NearbyDevice, others: Collection<NearbyDevice>): Boolean =
    others.count { it.address == device.address } >= DEVICES_PER_ADDRESS

internal data class InterfaceEntry(
    val name: String, val up: Boolean, val loopback: Boolean,
    val pointToPoint: Boolean, val address: InetAddress, val prefix: Int
)

/** Filters interface addresses to local non-VPN, non-cellular LAN/hotspot subnets. */
internal fun localInterfaceSubnets(interfaces: List<InterfaceEntry>): List<NearbySubnet> =
    interfaces.filter { e ->
        val lower = e.name.lowercase()
        e.up && !e.loopback && !e.pointToPoint && e.prefix in 1..31 && isLocalAddress(e.address) &&
            EXCLUDED_IFACE_PREFIXES.none { lower.startsWith(it) }
    }.map { NearbySubnet(it.address, it.prefix) }

/** The networks this phone is on through Wi-Fi, Ethernet, or a local hotspot: not mobile data, and no VPN. */
@Suppress("DEPRECATION") // The newer way reports changes, but this needs the state right now.
internal fun nearbySubnets(context: Context): List<NearbySubnet> {
    val seen = LinkedHashSet<Pair<InetAddress, Int>>()
    try {
        val cm = context.getSystemService(ConnectivityManager::class.java)
        cm.allNetworks.filter { n ->
            val cap = cm.getNetworkCapabilities(n)
            cap != null && !cap.hasTransport(NetworkCapabilities.TRANSPORT_VPN) &&
                (cap.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) || cap.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET))
        }.flatMap { cm.getLinkProperties(it)?.linkAddresses.orEmpty() }
            .forEach { seen.add(it.address to it.prefixLength) }
    } catch (e: Exception) {
        AppLog.w(TAG, "The networks cannot be read: $e")
    }
    val out = seen.map { (addr, prefix) -> NearbySubnet(addr, prefix) }.toMutableList()
    val entries = try {
        NetworkInterface.getNetworkInterfaces()?.toList().orEmpty().flatMap { iface ->
            val name = iface.name.orEmpty(); val up = iface.isUp; val lo = iface.isLoopback; val p2p = iface.isPointToPoint
            iface.interfaceAddresses.mapNotNull { ia ->
                ia.address?.let { InterfaceEntry(name, up, lo, p2p, it, ia.networkPrefixLength.toInt()) }
            }
        }
    } catch (e: Exception) {
        AppLog.w(TAG, "The interfaces cannot be read: $e")
        emptyList()
    }
    out.addAll(localInterfaceSubnets(entries.filter { seen.add(it.address to it.prefix) }))
    return out
}

/**
 * Announces this phone and lists other devices through Android's own service. Everything here runs on
 * [worker], which has one thread; Android's callbacks are passed on to it.
 */
internal class NearbyDiscovery(
    private val context: Context, private val worker: ScheduledExecutorService,
    private val onDevices: (List<NearbyDevice>) -> Unit
) {
    private class Found(val info: NsdServiceInfo) {
        var device: NearbyDevice? = null
        var reachable = true
        var watcher: Any? = null
    }

    private class Announced(val id: String, val name: String, val port: Int, val user: String)

    private val nsd by lazy { attempt("NsdManager") { context.getSystemService(NsdManager::class.java) } }
    private val found = LinkedHashMap<String, Found>()
    private val unresolved = ArrayDeque<String>()
    private var resolving: Any? = null
    private var ownId = ""
    private var announced: Announced? = null
    private var registeredName: String? = null
    private var registration: NsdManager.RegistrationListener? = null
    private var browser: NsdManager.DiscoveryListener? = null
    private var lock: WifiManager.MulticastLock? = null
    private var netCallback: ConnectivityManager.NetworkCallback? = null
    private var restartTask: ScheduledFuture<*>? = null

    /** Anything Android throws here costs discovery, never the app. */
    private fun <T> attempt(what: String, block: () -> T): T? = try {
        block()
    } catch (e: Exception) {
        AppLog.w(TAG, "$what failed: $e")
        null
    }

    private fun post(block: () -> Unit) = worker.execute { attempt("Discovery", block) }
    private fun later(ms: Long, block: () -> Unit) {
        worker.schedule({ attempt("Discovery", block) }, ms, TimeUnit.MILLISECONDS)
    }

    /* ---- announcing ---- */

    /** Announces [port], or stops when it is null. [user] is left out when empty. */
    fun announce(id: String, name: String, port: Int?, user: String = "") {
        if (port == announced?.port && (port == null || id == announced?.id && name == announced?.name && user == announced?.user)) return
        registration?.let { old -> attempt("unregisterService") { nsd?.unregisterService(old) } }
        registration = null
        registeredName = null
        announced = port?.let { Announced(id, name, it, user) }
        syncMulticastLock()
        syncNetworkCallback()
        if (port != null) register(id, name, port, user)
    }

    private fun register(id: String, name: String, port: Int, user: String) {
        val listener = object : NsdManager.RegistrationListener {
            override fun onServiceRegistered(info: NsdServiceInfo?) {
                post { if (registration === this) registeredName = info?.serviceName }
            }
            override fun onServiceUnregistered(info: NsdServiceInfo?) {
                post { if (registration === this || registration == null) registeredName = null }
            }
            override fun onUnregistrationFailed(info: NsdServiceInfo?, error: Int) = Unit
            override fun onRegistrationFailed(info: NsdServiceInfo?, error: Int) = retryRegister(this, id, name, port, user, error)
        }
        registration = listener
        attempt("registerService") {
            val info = NsdServiceInfo().apply {
                serviceName = "GhostDesk $id"
                serviceType = SERVICE
                setPort(port)
                setAttribute("v", "1")
                setAttribute("id", id)
                setAttribute("name", name)
                setAttribute("type", "phone")
                if (isTv(context)) setAttribute("form", "tv")
                if (user.isNotEmpty()) setAttribute("user", user)
            }
            nsd?.registerService(info, NsdManager.PROTOCOL_DNS_SD, listener)
        } ?: retryRegister(listener, id, name, port, user, 0)
    }

    private fun retryRegister(listener: NsdManager.RegistrationListener, id: String, name: String, port: Int, user: String, error: Int) {
        AppLog.w(TAG, "Announcing this phone failed ($error); trying again")
        later(RETRY_MS) { if (registration === listener) register(id, name, port, user) }
    }

    /* ---- browsing ---- */

    fun browse(on: Boolean, ownId: String) {
        this.ownId = ownId
        if (on == (browser != null)) return
        if (on) {
            syncMulticastLock(active = true)
            startBrowser()
            syncNetworkCallback()
            return
        }
        val old = browser
        browser = null
        attempt("stopServiceDiscovery") { nsd?.stopServiceDiscovery(old) }
        found.values.forEach(::unwatch)
        found.clear()
        unresolved.clear()
        resolving = null
        syncMulticastLock()
        syncNetworkCallback()
        publish()
    }

    private fun syncMulticastLock(active: Boolean = announced != null || browser != null) {
        if (active && lock == null) {
            lock = attempt("MulticastLock") {
                context.getSystemService(WifiManager::class.java)?.createMulticastLock("ghostdesk-nearby")
                    ?.apply { setReferenceCounted(false); acquire() }
            }
        } else if (!active && lock != null) {
            lock?.let { attempt("MulticastLock") { it.release() } }
            lock = null
        }
    }

    private fun syncNetworkCallback() {
        val needed = announced != null || browser != null
        val cm = attempt("ConnectivityManager") { context.getSystemService(ConnectivityManager::class.java) } ?: return
        if (needed && netCallback == null) {
            val cb = object : ConnectivityManager.NetworkCallback() {
                override fun onAvailable(network: Network) = scheduleRestart()
                override fun onLinkPropertiesChanged(network: Network, linkProperties: LinkProperties) = scheduleRestart()
                override fun onLost(network: Network) = scheduleRestart()
            }
            val req = NetworkRequest.Builder()
                .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                .addTransportType(NetworkCapabilities.TRANSPORT_ETHERNET)
                .build()
            netCallback = cb
            if (attempt("registerNetworkCallback") { cm.registerNetworkCallback(req, cb) } == null) netCallback = null
        } else if (!needed) {
            val old = netCallback ?: return
            netCallback = null
            restartTask?.cancel(false); restartTask = null
            attempt("unregisterNetworkCallback") { cm.unregisterNetworkCallback(old) }
        }
    }

    private fun scheduleRestart() = post {
        restartTask?.cancel(false)
        restartTask = worker.schedule({ attempt("Discovery", ::restart) }, RESTART_DEBOUNCE_MS, TimeUnit.MILLISECONDS)
    }

    private fun restart() {
        restartTask = null
        announced?.let { a ->
            registration?.let { old -> attempt("unregisterService") { nsd?.unregisterService(old) } }
            registration = null; registeredName = null
            register(a.id, a.name, a.port, a.user)
        }
        browser?.let { old ->
            attempt("stopServiceDiscovery") { nsd?.stopServiceDiscovery(old) }
            found.values.forEach(::unwatch); found.clear(); unresolved.clear(); resolving = null
            startBrowser(); publish()
        }
    }

    fun rescan() = post { restart() }

    private fun startBrowser() {
        val listener = object : NsdManager.DiscoveryListener {
            private fun ifCurrent(block: () -> Unit) = post { if (browser === this) block() }
            override fun onDiscoveryStarted(type: String?) = Unit
            override fun onStopDiscoveryFailed(type: String?, error: Int) = Unit
            override fun onStartDiscoveryFailed(type: String?, error: Int) = retryBrowser(this, error)
            override fun onDiscoveryStopped(type: String?) = retryBrowser(this, 0)
            override fun onServiceFound(info: NsdServiceInfo) = ifCurrent { onFound(info) }
            override fun onServiceLost(info: NsdServiceInfo) = ifCurrent {
                found.remove(key(info))?.let(::unwatch)
                publish()
            }
        }
        browser = listener
        attempt("discoverServices") {
            nsd?.discoverServices(SERVICE, NsdManager.PROTOCOL_DNS_SD, listener)
        } ?: retryBrowser(listener, 0)
        later(ROUND_MS) { round(listener) }
    }

    /** Does nothing after [browse] stopped it on purpose. */
    private fun retryBrowser(listener: NsdManager.DiscoveryListener, error: Int) {
        later(RETRY_MS) {
            if (browser === listener) {
                AppLog.w(TAG, "Looking for devices failed ($error); trying again")
                found.values.forEach(::unwatch)
                found.clear()
                publish()
                startBrowser()
            }
        }
    }

    /** One device can be found on two networks, and be lost on one of them. */
    private fun key(info: NsdServiceInfo): String =
        if (Build.VERSION.SDK_INT >= 33) "${info.serviceName}|${info.network}" else info.serviceName

    private fun onFound(info: NsdServiceInfo) {
        val key = key(info)
        if (key in found || found.size >= DEVICES_MAX || info.serviceName == "GhostDesk $ownId" ||
            (registeredName != null && info.serviceName == registeredName)) return
        found[key] = Found(info)
        resolve(key)
    }

    private fun resolve(key: String) {
        val entry = found[key] ?: return
        if (Build.VERSION.SDK_INT >= 34) {
            if (entry.watcher == null) watch(key, entry)
        } else {
            if (key !in unresolved) unresolved.add(key)
            resolveNext()
        }
    }

    private fun onResolved(key: String, info: NsdServiceInfo, addresses: List<InetAddress>) {
        val entry = found[key] ?: return
        val device = announcedDevice(info.attributes, addresses, info.port, ownId, nearbySubnets(context))
        if (device != null && nearbyCrowded(device, found.values.filter { it !== entry }.mapNotNull { it.device })) {
            // Its place is free again for a device elsewhere.
            found.remove(key)
            unwatch(entry)
            return publish()
        }
        if (device != entry.device) {
            entry.device = device
            entry.reachable = true
        }
        publish()
    }

    @RequiresApi(34)
    private fun watch(key: String, entry: Found) {
        val watcher = object : NsdManager.ServiceInfoCallback {
            private fun ifCurrent(block: () -> Unit) {
                attempt("Discovery") { if (entry.watcher === this) block() }
            }
            override fun onServiceUpdated(info: NsdServiceInfo) = ifCurrent { onResolved(key, info, info.hostAddresses) }
            override fun onServiceLost() = ifCurrent {
                found.remove(key)?.let(::unwatch)
                publish()
            }
            override fun onServiceInfoCallbackUnregistered() = Unit
            override fun onServiceInfoCallbackRegistrationFailed(error: Int) = ifCurrent { entry.watcher = null }
        }
        entry.watcher = watcher
        attempt("registerServiceInfoCallback") {
            nsd?.registerServiceInfoCallback(entry.info, worker, watcher)
        } ?: run { entry.watcher = null }
    }

    private fun unwatch(entry: Found) {
        val watcher = entry.watcher ?: return
        entry.watcher = null
        if (Build.VERSION.SDK_INT >= 34) attempt("unregisterServiceInfoCallback") {
            nsd?.unregisterServiceInfoCallback(watcher as NsdManager.ServiceInfoCallback)
        }
    }

    /** Before Android 14 only one service can be resolved at a time, and an answer may never come. */
    @Suppress("DEPRECATION")
    private fun resolveNext() {
        if (resolving != null) return
        val key = unresolved.removeFirstOrNull() ?: return
        val entry = found[key] ?: return resolveNext()
        val listener = object : NsdManager.ResolveListener {
            override fun onResolveFailed(info: NsdServiceInfo?, error: Int) = post { finished(this) }
            override fun onServiceResolved(info: NsdServiceInfo) = post {
                val addrs = if (Build.VERSION.SDK_INT >= 34) info.hostAddresses else listOfNotNull(info.host)
                if (resolving === this) onResolved(key, info, addrs)
                finished(this)
            }
        }
        resolving = listener
        later(RESOLVE_MS) { finished(listener) }
        attempt("resolveService") { nsd?.resolveService(entry.info, listener) } ?: post { finished(listener) }
    }

    private fun finished(listener: NsdManager.ResolveListener) {
        if (resolving !== listener) return
        resolving = null
        resolveNext()
    }

    /* ---- devices that went away without a goodbye ---- */

    /**
     * Android may list a device long after it left. One that takes no connection is hidden, but still
     * checked: Android will not report it again when it returns.
     */
    private fun round(browser: NsdManager.DiscoveryListener) {
        if (this.browser !== browser) return
        val devices = found.mapNotNull { (key, entry) -> entry.device?.let { key to it } }
        thread(name = "nearby-probe", isDaemon = true) {
            val answers = devices.associate { (key, device) -> key to (device to answers(device)) }
            post {
                if (this.browser !== browser) return@post
                for ((key, entry) in found.toList()) {
                    val (device, reachable) = answers[key] ?: (null to false)
                    if (device == entry.device) entry.reachable = reachable
                    // Its address may have changed, or resolution stalled.
                    if (!reachable || entry.device == null) {
                        if (Build.VERSION.SDK_INT >= 34) unwatch(entry)
                        resolve(key)
                    }
                }
                publish()
                later(ROUND_MS) { round(browser) }
            }
        }
    }

    private fun answers(device: NearbyDevice): Boolean = try {
        val route = device.routes.firstOrNull { !it.bluetooth } ?: return false
        Socket().use { it.connect(InetSocketAddress(route.address, route.port), PROBE_MS) }
        true
    } catch (_: IOException) {
        false
    }

    private fun publish() {
        onDevices(found.values.filter { it.reachable }.mapNotNull { it.device }.distinctBy { it.id })
    }
}
