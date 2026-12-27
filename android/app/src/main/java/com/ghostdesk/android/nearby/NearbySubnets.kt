package com.ghostdesk.android.nearby

import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import com.ghostdesk.android.data.AppLog
import java.net.Inet4Address
import java.net.InetAddress
import java.net.NetworkInterface

private const val TAG = "Nearby"
private val EXCLUDED_IFACE_PREFIXES = listOf("tun", "tap", "tailscale", "wg", "rmnet", "ccmni", "pdp", "clat", "v4-", "dummy")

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
    val entries = interfaceEntries().map { it.second }
    out.addAll(localInterfaceSubnets(entries.filter { seen.add(it.address to it.prefix) }))
    return out
}

private fun interfaceEntries(): List<Pair<NetworkInterface, InterfaceEntry>> = try {
    NetworkInterface.getNetworkInterfaces()?.toList().orEmpty().flatMap { iface ->
        val name = iface.name.orEmpty(); val up = iface.isUp; val lo = iface.isLoopback; val p2p = iface.isPointToPoint
        iface.interfaceAddresses.mapNotNull { ia ->
            ia.address?.let { iface to InterfaceEntry(name, up, lo, p2p, it, ia.networkPrefixLength.toInt()) }
        }
    }
} catch (e: Exception) {
    AppLog.w(TAG, "The interfaces cannot be read: $e")
    emptyList()
}

/** Interfaces that carry mobile data only; nothing is sent or searched there. */
@Suppress("DEPRECATION")
private fun cellularInterfaces(context: Context): Set<String> = try {
    val cm = context.getSystemService(ConnectivityManager::class.java)
    cm.allNetworks.filter { n ->
        val cap = cm.getNetworkCapabilities(n)
        cap != null && cap.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) &&
            !cap.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) && !cap.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
    }.mapNotNull { cm.getLinkProperties(it)?.interfaceName }.toSet()
} catch (e: Exception) {
    AppLog.w(TAG, "The networks cannot be read: $e")
    emptySet()
}

/** Each interface with each IPv4 network of [nearbySubnets] on it, own hotspots included. */
internal fun nearbyInterfaces(context: Context): List<Pair<NetworkInterface, NearbySubnet>> {
    val subnets = nearbySubnets(context)
    val cellular = cellularInterfaces(context)
    return interfaceEntries().mapNotNull { (iface, e) ->
        val address = e.address as? Inet4Address ?: return@mapNotNull null
        if (!e.up || e.loopback || e.name in cellular) return@mapNotNull null
        if (EXCLUDED_IFACE_PREFIXES.any { e.name.lowercase().startsWith(it) }) return@mapNotNull null
        subnets.firstOrNull { address in it }?.let { iface to NearbySubnet(address, e.prefix) }
    }
}

/**
 * The /24 of each router above ours that lies in no own network, at most two. These addresses may be dialled; who
 * may connect to us does not change.
 */
internal fun outerSubnets(routers: List<ByteArray>?, own: List<NearbySubnet>): List<NearbySubnet> =
    routers.orEmpty().filter { it.size == 4 }.map { InetAddress.getByAddress(it) as Inet4Address }
        .filter { router ->
            isLocalAddress(router) && !router.isLoopbackAddress && !router.isLinkLocalAddress && own.none { router in it }
        }
        .map { InetAddress.getByAddress(it.address.also { bytes -> bytes[3] = 0 }) }
        .distinct().take(2)
        .map { NearbySubnet(it, 24) }
