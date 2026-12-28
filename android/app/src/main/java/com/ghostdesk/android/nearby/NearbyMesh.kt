package com.ghostdesk.android.nearby

import android.content.Context
import com.ghostdesk.android.data.AppLog
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.net.Inet4Address
import java.net.InetAddress
import java.net.NetworkInterface
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json

internal const val MESH_HINTS_MAX = 64
internal const val MESH_HINT_TTL_MS = 5 * 60 * 1000L
private const val MESH_LAN_RETRY_MS = 60_000L
private const val MESH_LAN_LOOK_MS = 5_000L
private const val MESH_LAN_ASKS_MAX = 8
private const val MESH_MISSES_MAX = 2
private const val MESH_NEVER = Long.MIN_VALUE / 2
/** A heard or found address is not asked again sooner than this. */
private const val MESH_HINT_ASK_MS = 10_000L
private const val SCAN_DELAY_MS = 1_000L
private const val SCAN_EVERY_MS = 10 * 60 * 1000L
private const val PEER_IPS_MAX = 64
private const val TAG = "NearbyMesh"

/** True for non-loopback local LAN IPv4s or Tailscale 100.64.0.0/10 IPv4s (never public WAN or loopback). */
internal fun isShareableIpv4(ip: String): Boolean {
    val parts = ip.split('.')
    if (parts.size != 4) return false
    val bytes = ByteArray(4)
    for (i in 0..3) {
        val part = parts[i]
        if (part.isEmpty() || (part.length > 1 && part[0] == '0') || part.any { it !in '0'..'9' }) return false
        val value = part.toIntOrNull() ?: return false
        if (value !in 0..255) return false
        bytes[i] = value.toByte()
    }
    val addr = runCatching { InetAddress.getByAddress(bytes) }.getOrNull() as? Inet4Address ?: return false
    return (!addr.isLoopbackAddress && isLocalAddress(addr)) || isTailnetAddress(addr)
}

/** Collects this device's non-loopback LAN/hotspot IPv4s and Tailscale IPv4 (distinct, max 8). */
internal fun ownAdvertisedIps(context: Context): List<String> {
    val out = LinkedHashSet<String>()
    runCatching {
        NetworkInterface.getNetworkInterfaces()?.toList().orEmpty().forEach { iface ->
            val lower = iface.name.orEmpty().lowercase()
            val excluded = listOf("tun", "tap", "tailscale", "wg", "rmnet", "ccmni", "pdp", "clat", "v4-", "dummy")
                .any { lower.startsWith(it) }
            if (!iface.isUp || iface.isLoopback || iface.isPointToPoint || excluded) return@forEach
            iface.interfaceAddresses.forEach { ia ->
                val ip = ia.address?.hostAddress?.takeIf(::isShareableIpv4)
                if (ip != null) out.add(ip)
            }
        }
    }
    ownTailnetAddress(context)?.hostAddress?.takeIf(::isShareableIpv4)?.let(out::add)
    return out.toList().take(NEARBY_HELLO_IPS_MAX)
}

/** Collects up to 16 online devices' reachable LAN/Direct/Tailscale IPv4s + port, excluding [excludeId]. */
internal fun collectPeerHints(devices: List<NearbyDevice>, excludeId: String = ""): List<NearbyPeerHint> {
    val out = mutableListOf<NearbyPeerHint>()
    for (device in devices) {
        if (device.id == excludeId || device.removed) continue
        val ipRoutes = device.routes.filter { !it.bluetooth && it.port in 1..65535 }
        val ips = ipRoutes.mapNotNull { it.address.hostAddress?.takeIf(::isShareableIpv4) }.distinct().take(NEARBY_PEER_IPS_MAX)
        val port = ipRoutes.firstOrNull()?.port ?: continue
        if (ips.isNotEmpty()) {
            out.add(NearbyPeerHint(port, ips))
            if (out.size >= NEARBY_HELLO_PEERS_MAX) break
        }
    }
    return out
}

/** Splits received `ips` and `peers` into Tailscale and LAN `(ip, port)` hint pairs. */
internal fun splitMeshHints(senderPort: Int, hello: NearbyHello): Pair<List<Pair<String, Int>>, List<Pair<String, Int>>> {
    val tailnet = LinkedHashSet<Pair<String, Int>>()
    val lan = LinkedHashSet<Pair<String, Int>>()
    fun add(ip: String, port: Int) {
        if (port !in 1..65535 || !isShareableIpv4(ip)) return
        val addr = runCatching { InetAddress.getByName(ip) }.getOrNull() ?: return
        if (isTailnetAddress(addr)) tailnet.add(ip to port) else lan.add(ip to port)
    }
    if (senderPort in 1..65535) hello.ips.forEach { add(it, senderPort) }
    hello.peers.forEach { peer -> peer.ips.forEach { add(it, peer.port) } }
    return tailnet.toList() to lan.toList()
}

@Serializable
data class StoredPeerIp(val id: String, val ip: String, val port: Int)

/**
 * Persists last-seen Tailscale IPv4s for paired devices and friends (`peer-ips.json`) so two phones
 * can keep finding each other over Tailscale/4G even when no Linux host is online.
 */
internal class NearbyPeerIpStore(private val folder: File) {
    @Serializable
    private class Stored(val v: Int = 1, val peers: List<StoredPeerIp> = emptyList())

    private val json = Json { ignoreUnknownKeys = true }
    private val file = File(folder, "peer-ips.json")
    private var entries: MutableMap<String, StoredPeerIp> = load().toMutableMap()

    @Synchronized
    fun record(id: String, ip: String, port: Int) {
        if (nearbyCode(id) == null || port !in 1..65535 || !isShareableIpv4(ip)) return
        val addr = runCatching { InetAddress.getByName(ip) }.getOrNull() ?: return
        if (!isTailnetAddress(addr)) return
        val next = StoredPeerIp(id, ip, port)
        if (entries[id] == next) return
        if (id !in entries && entries.size >= PEER_IPS_MAX) entries.remove(entries.keys.first())
        entries[id] = next
        save()
    }

    @Synchronized
    fun hosts(allowedIds: Set<String>): List<String> =
        entries.values.filter { it.id in allowedIds }.map { it.ip }.distinct()

    @Synchronized
    fun prune(keep: Set<String>) {
        if (entries.keys.removeAll { it !in keep }) save()
    }

    private fun load(): Map<String, StoredPeerIp> = try {
        if (!file.exists()) emptyMap()
        else json.decodeFromString(Stored.serializer(), file.readText()).peers
            .filter { nearbyCode(it.id) != null && it.port in 1..65535 && isShareableIpv4(it.ip) }
            .take(PEER_IPS_MAX)
            .associateBy { it.id }
    } catch (e: Exception) {
        AppLog.w(TAG, "peer-ips.json could not be read: ${e.javaClass.simpleName}")
        emptyMap()
    }

    private fun save() {
        try {
            folder.mkdirs()
            val tmp = File(folder, "${file.name}.new")
            FileOutputStream(tmp).use {
                it.write(json.encodeToString(Stored.serializer(), Stored(1, entries.values.toList())).toByteArray())
                it.fd.sync()
            }
            Files.move(tmp.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
        } catch (e: IOException) {
            AppLog.w(TAG, "peer-ips.json could not be saved: $e")
        }
    }
}

/**
 * Discovers and refreshes LAN peers via unicast mutual-TLS `hello` gossip so peers still find each
 * other on Wi-Fi even when mDNS multicast is dropped or filtered.
 */
internal class NearbyLanMesh(
    private val worker: ScheduledExecutorService,
    /** The own networks and those behind the router. */
    private val dialable: () -> List<NearbySubnet>,
    private val ask: (host: String, port: Int, subnets: List<NearbySubnet>) -> NearbyDevice,
    private val clock: () -> Long = ::nearbyClock,
    private val onDevices: (List<NearbyDevice>) -> Unit
) {
    private class Target(val host: String, val port: Int, val fromMdns: Boolean) {
        var device: NearbyDevice? = null
        var seenMs = 0L
        var askedMs = MESH_NEVER
        var misses = 0
        var busy = false

        fun due(now: Long): Boolean = !busy && now - askedMs >= MESH_LAN_RETRY_MS
    }

    private val targets = LinkedHashMap<String, Target>()
    private var ownId = ""
    private var looking: ScheduledFuture<*>? = null
    private var shown = emptyList<NearbyDevice>()

    private fun guarded(block: () -> Unit) = try {
        block()
    } catch (e: Exception) {
        AppLog.w(TAG, "LAN mesh step failed: $e")
    }

    fun browse(on: Boolean, ownId: String) {
        this.ownId = ownId
        if (on == (looking != null)) return
        looking?.cancel(false)
        looking = if (on) worker.scheduleWithFixedDelay({ guarded(::tick) }, 1_000L, MESH_LAN_LOOK_MS, TimeUnit.MILLISECONDS) else null
        if (!on) {
            targets.clear()
            publish()
        }
    }

    /**
     * With [now], for an address just heard or found, it is asked at once unless it was in the last 10 s. What others only
     * tell of says nothing about a device that is listed: only its own answers keep it, or two would keep a gone one for ever.
     */
    fun addHints(hints: List<Pair<String, Int>>, now: Boolean = false) = worker.execute {
        guarded {
            if (looking == null) return@guarded
            val time = clock()
            val nets = dialable()
            for ((ip, port) in hints) {
                if (port !in 1..65535 || !isShareableIpv4(ip)) continue
                val addr = runCatching { InetAddress.getByName(ip) }.getOrNull() ?: continue
                if (isTailnetAddress(addr) || addr.isLoopbackAddress || !isNearbyAddress(addr, nets)) continue
                val key = "$ip:$port"
                val existing = targets[key]
                if (existing != null) {
                    if (now || existing.device == null) {
                        existing.seenMs = time
                        existing.misses = 0
                    }
                    if (now && time - existing.askedMs >= MESH_HINT_ASK_MS) existing.askedMs = MESH_NEVER
                } else {
                    if (targets.size >= MESH_HINTS_MAX) {
                        val oldest = targets.entries.filter { !it.value.fromMdns }.minByOrNull { it.value.seenMs }
                        oldest?.let { targets.remove(it.key) }
                    }
                    if (targets.size < MESH_HINTS_MAX) targets[key] = Target(ip, port, fromMdns = false).also { it.seenMs = time }
                }
            }
            if (now) tick()
        }
    }

    fun syncKnownLan(devices: List<NearbyDevice>) = worker.execute {
        guarded {
            if (looking == null) return@guarded
            val now = clock()
            val activeKeys = HashSet<String>()
            for (d in devices) {
                val route = d.routes.firstOrNull { !it.tailnet && !it.bluetooth && it.port in 1..65535 } ?: continue
                val ip = route.address.hostAddress ?: continue
                if (!isShareableIpv4(ip)) continue
                val key = "$ip:${route.port}"
                activeKeys.add(key)
                val existing = targets[key]
                if (existing == null && targets.size < MESH_HINTS_MAX) {
                    targets[key] = Target(ip, route.port, fromMdns = true).also { it.seenMs = now }
                } else if (existing != null) {
                    existing.seenMs = now
                }
            }
            targets.entries.removeAll { it.value.fromMdns && it.key !in activeKeys }
        }
    }

    fun scanNow() = worker.execute {
        guarded {
            targets.values.forEach {
                it.askedMs = MESH_NEVER
                it.misses = 0
            }
            tick()
        }
    }

    internal fun tick() {
        if (looking == null) return
        val nets = dialable()
        if (nets.isEmpty()) return
        val now = clock()
        targets.entries.removeAll { !it.value.fromMdns && !it.value.busy && now - it.value.seenMs >= MESH_HINT_TTL_MS }
        val free = MESH_LAN_ASKS_MAX - targets.values.count { it.busy }
        targets.values.filter { it.due(now) && it.misses < MESH_MISSES_MAX }
            .sortedBy { it.askedMs }
            .take(maxOf(0, free))
            .forEach { start(it, now, nets) }
    }

    private fun start(target: Target, now: Long, nets: List<NearbySubnet>) {
        target.busy = true
        target.askedMs = now
        thread(name = "nearby-lan-mesh", isDaemon = true) {
            val found = runCatching { ask(target.host, target.port, nets) }.getOrNull()
            worker.execute { guarded { finished(target, now, found) } }
        }
    }

    private fun finished(target: Target, askedMs: Long, found: NearbyDevice?) {
        target.busy = false
        val key = "${target.host}:${target.port}"
        if (targets[key] !== target) return
        if (found != null && found.id != ownId) {
            target.device = found.copy(routes = found.routes.map { it.copy(kind = NearbyRouteKind.LAN, host = "") })
            target.misses = 0
            target.seenMs = clock()
        } else if (target.seenMs <= askedMs && ++target.misses >= MESH_MISSES_MAX) {
            target.device = null
            if (!target.fromMdns) targets.remove(key)
        }
        publish()
    }

    private fun publish() {
        val list = targets.values.filter { !it.fromMdns }.mapNotNull { it.device }.distinctBy { it.id }
        if (list == shown) return
        shown = list
        onDevices(list)
    }
}

/** Coordinates peer IP persistence, LAN mesh probing, and gossip ingestion outside [NearbyHub]. */
internal class NearbyMeshCoordinator(
    private val context: Context,
    private val worker: ScheduledExecutorService,
    private val identity: () -> NearbyIdentity,
    private val openPort: () -> Int?,
    private val ownName: () -> String,
    private val user: () -> String,
    private val everyone: () -> Boolean,
    private val trusts: (String) -> Boolean,
    private val knownIds: () -> Set<String>,
    private val currentDevices: () -> List<NearbyDevice>,
    private val lookBehind: () -> Boolean,
    /** The routers above ours; blocks. */
    private val traceOuter: () -> List<ByteArray>?,
    private val onChanged: () -> Unit
) {
    private val store = NearbyPeerIpStore(File(context.noBackupFilesDir, "nearby"))
    private var onLan = emptyList<NearbyDevice>()
    private var onLanMesh = emptyList<NearbyDevice>()
    private var onTailnet = emptyList<NearbyDevice>()
    private var onReach = emptyList<NearbyDevice>()
    @Volatile
    private var behindRouter = emptyList<NearbySubnet>()
    private val tracing = AtomicBoolean()

    /** Networks behind the router: they may be dialled, nobody there may connect for being in one. */
    fun outer(): List<NearbySubnet> = if (lookBehind()) behindRouter else emptyList()
    private val lanMesh = NearbyLanMesh(worker, { nearbySubnets(context) + outer() }, { host, port, nets ->
        askWhoLan(host, port, nets, openPort(), ownName, user, identity(), everyone(), trusts, ::ownIps, ::peerHints, outer()) { id, ans, peer, p ->
            ingest(id, ans, peer, p)
        }
    }) { onLanMesh = it; onChanged() }
    val tailnet: NearbyTailnet = createTailnet(
        context, worker, identity, openPort, ownName, user, everyone, trusts,
        ::extraHosts, ::ownIps, ::peerHints, ::ingest
    ) { onTailnet = it; onChanged() }

    private val beacon = NearbyBeacon(
        worker, { nearbyInterfaces(context) },
        { openPort()?.let { port -> runCatching { identity().id to port }.getOrNull() } }
    ) { address, port -> heard(address, port) }
    private val scan = NearbyScan()
    private val scannedMs = HashMap<String, Long>()
    private val scanning = ConcurrentHashMap.newKeySet<String>()
    private var browsing = false
    private var visible = false

    private fun heard(address: InetAddress, port: Int) {
        address.hostAddress?.let { lanMesh.addHints(listOf(it to port), now = true) }
    }

    /** The search of each own network; without [byHand], only one that has shown no device, once in 10 min. */
    private fun scanNetworks(byHand: Boolean) {
        if (!browsing) return
        for ((network, subnet) in nearbyInterfaces(context)) {
            val own = network.inetAddresses.toList().filterIsInstance<Inet4Address>().firstOrNull { it in subnet } ?: continue
            val key = own.address.take(3).joinToString(".")
            val now = nearbyClock()
            if (!byHand) {
                val seen = currentDevices().any { d ->
                    d.routes.any { !it.tailnet && !it.bluetooth && isNearbyAddress(it.address, listOf(subnet)) }
                }
                if (seen || scannedMs[key]?.let { now - it < SCAN_EVERY_MS } == true) continue
            }
            if (!scanning.add(key)) continue
            scannedMs[key] = now
            thread(name = "nearby-scan", isDaemon = true) {
                try {
                    scan.run(own, BEACON_PORT, ::heard)
                } catch (e: Exception) {
                    AppLog.w(TAG, "The network search failed: $e")
                } finally {
                    scanning.remove(key)
                }
            }
        }
    }

    /** Traces the routers again and searches what lies behind them. */
    private fun searchOuter() {
        if (!browsing || !lookBehind() || !tracing.compareAndSet(false, true)) return
        thread(name = "nearby-outer", isDaemon = true) {
            try {
                behindRouter = outerSubnets(traceOuter(), nearbySubnets(context))
                // From .0, which the search leaves out, so that the router is asked too.
                outer().forEach { scan.run(it.address as Inet4Address, BEACON_PORT, ::heard) }
            } catch (e: Exception) {
                AppLog.w(TAG, "The search behind the router failed: $e")
            } finally {
                tracing.set(false)
            }
        }
    }

    private fun scanSoon() {
        worker.schedule({
            runCatching { scanNetworks(byHand = false); searchOuter() }.onFailure { AppLog.w(TAG, "The network search failed: $it") }
        }, SCAN_DELAY_MS, TimeUnit.MILLISECONDS)
    }

    fun onReach(devices: List<NearbyDevice>) { onReach = devices; onChanged() }

    fun onNetworkChanged() {
        behindRouter = emptyList()
        beacon.restart()
        if (browsing) scanSoon()
    }

    fun onNetwork(devices: List<NearbyDevice>) { onLan = devices; lanMesh.syncKnownLan(devices); onChanged() }
    fun merge(
        paired: List<NearbyPaired>, removed: List<String>, mismatched: (String) -> Boolean,
        direct: NearbyDevice?, bluetooth: List<NearbyDevice>
    ): List<NearbyDevice> {
        val merged = mergedDevices(onReach + onLan + onLanMesh, onTailnet, paired, removed, mismatched, listOfNotNull(direct), bluetooth)
        recordRoutes(merged)
        return merged
    }

    /** An address that a pasted code names (R13): asked at once; each search takes only its own kind. */
    fun invite(ip: String, port: Int) {
        tailnet.addHints(listOf(ip to port))
        lanMesh.addHints(listOf(ip to port), now = true)
    }
    fun extraHosts(): List<String> = store.hosts(knownIds())
    fun ownIps(): List<String> = ownAdvertisedIps(context)
    fun peerHints(excludeId: String): List<NearbyPeerHint> = collectPeerHints(currentDevices(), excludeId)
    fun browse(on: Boolean, ownId: String) {
        lanMesh.browse(on, ownId)
        tailnet.browse(on, ownId)
        val wasVisible = visible
        visible = openPort() != null
        if (on || visible) {
            if (!beacon.running) beacon.start() else if (visible && !wasVisible) beacon.burst()
        } else beacon.stop()
        val started = on && !browsing
        browsing = on
        if (started) scanSoon()
    }
    fun syncKnownLan(devices: List<NearbyDevice>) = lanMesh.syncKnownLan(devices)
    fun prune() = store.prune(knownIds())
    fun scanNow() {
        tailnet.scanNow()
        lanMesh.scanNow()
        beacon.burst()
        scanNetworks(byHand = true)
        searchOuter()
    }

    fun recordRoutes(devices: List<NearbyDevice>) {
        val allowed = knownIds()
        for (d in devices) if (d.id in allowed) {
            d.routes.firstOrNull { it.tailnet && it.port in 1..65535 }?.let { r ->
                r.address.hostAddress?.let { store.record(d.id, it, r.port) }
            }
        }
    }

    fun ingest(peerId: String, hello: NearbyHello, peer: InetAddress, port: Int) {
        if (port in 1..65535) {
            val ip = peer.hostAddress
            if (ip != null && isShareableIpv4(ip)) {
                if (isTailnetAddress(peer) && peerId in knownIds()) store.record(peerId, ip, port)
                else if (!isTailnetAddress(peer) && !peer.isLoopbackAddress) lanMesh.addHints(listOf(ip to port))
            }
        }
        val (tHints, lHints) = splitMeshHints(port, hello)
        if (tHints.isNotEmpty()) tailnet.addHints(tHints)
        if (lHints.isNotEmpty()) lanMesh.addHints(lHints)
    }
}
