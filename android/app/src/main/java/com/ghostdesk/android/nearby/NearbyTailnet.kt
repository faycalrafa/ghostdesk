package com.ghostdesk.android.nearby

import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.MachineRepository
import java.math.BigInteger
import java.net.Inet6Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URI
import java.security.KeyPairGenerator
import java.security.SecureRandom
import java.security.Signature
import java.security.cert.CertificateFactory
import java.security.cert.X509Certificate
import java.security.spec.ECGenParameterSpec
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import javax.net.ssl.SSLSocket
import kotlin.concurrent.thread

private const val ASK_PORT = 7445
private const val ASK_MS = 5_000L
private const val LOOK_MS = 5_000L
private const val AGAIN_MS = 15_000L
private const val ANSWERED_MS = 60_000L
private const val MISSES_MAX = 2
private const val ASKS_MAX = 8
private const val CALLERS_MAX = 64
private const val CALLERS_PER_ADDRESS = 8
private const val NEVER = Long.MIN_VALUE / 2
private const val TAG = "Nearby"

/** Tailscale gives each device an address of this range too: fd7a:115c:a1e0::/48. */
private val TAILSCALE_IPV6 = byteArrayOf(0xFD.toByte(), 0x7A, 0x11, 0x5C, 0xA1.toByte(), 0xE0.toByte())

/**
 * The address that Tailscale gave this phone, among the addresses of each VPN. Other VPNs use the same IPv4 range,
 * but not that IPv6 range as well.
 */
internal fun tailnetAddress(vpns: List<List<InetAddress>>): InetAddress? = vpns.firstOrNull { vpn ->
    vpn.any { it is Inet6Address && it.address.copyOf(TAILSCALE_IPV6.size).contentEquals(TAILSCALE_IPV6) } && vpn.any(::isTailnetAddress)
}?.first(::isTailnetAddress)

/** This phone's address on Tailscale, or null when it is off. */
@Suppress("DEPRECATION") // The newer way reports changes, but this needs the state right now.
internal fun ownTailnetAddress(context: Context): InetAddress? = try {
    val manager = context.getSystemService(ConnectivityManager::class.java)
    tailnetAddress(manager.allNetworks.filter { manager.getNetworkCapabilities(it)?.hasTransport(NetworkCapabilities.TRANSPORT_VPN) == true }
        .map { vpn -> manager.getLinkProperties(vpn)?.linkAddresses.orEmpty().map { it.address } })
} catch (e: Exception) {
    AppLog.w(TAG, "The Tailscale address cannot be read: $e")
    null
}

/** The host of [url] when it is on Tailscale: an address of its range, or a name it gave. Looks nothing up. */
internal fun tailnetHost(url: String): String? {
    val host = runCatching { URI(url).host }.getOrNull()?.lowercase()?.trimEnd('.') ?: return null
    if (host.endsWith(".ts.net")) return host
    val parts = host.split('.').map { it.toIntOrNull() ?: return null }
    return host.takeIf { parts.size == 4 && parts.all { it in 0..255 } && parts[0] == 100 && parts[1] in 64..127 }
}

/** The hosts of the saved computers that are on Tailscale, as they are now. */
internal fun savedTailnetHosts(repository: MachineRepository): List<String> =
    repository.machines.value.flatMap { listOf(tailnetHost(it.baseUrl), tailnetHost(it.tailnetUrl)) }.filterNotNull().distinct()

/** A key for one question, only in memory. Java can sign a certificate but offers no way to build one. */
internal fun throwawayIdentity(): NearbyIdentity {
    fun der(tag: Int, vararg parts: ByteArray): ByteArray {
        val size = parts.sumOf { it.size }
        val length = when {
            size < 128 -> byteArrayOf(size.toByte())
            size < 256 -> byteArrayOf(0x81.toByte(), size.toByte())
            else -> byteArrayOf(0x82.toByte(), (size shr 8).toByte(), size.toByte())
        }
        return parts.fold(byteArrayOf(tag.toByte()) + length) { all, part -> all + part }
    }
    val time = SimpleDateFormat("yyMMddHHmmss'Z'", Locale.ROOT).apply { timeZone = TimeZone.getTimeZone("UTC") }
    fun day(offset: Int) = der(0x17, time.format(Date(System.currentTimeMillis() + offset * 86_400_000L)).toByteArray())
    val keys = KeyPairGenerator.getInstance("EC").apply { initialize(ECGenParameterSpec("secp256r1")) }.generateKeyPair()
    val algorithm = der(0x30, der(0x06, byteArrayOf(0x2A, 0x86.toByte(), 0x48, 0xCE.toByte(), 0x3D, 4, 3, 2))) // ECDSA with SHA-256
    val name = der(0x30, der(0x31, der(0x30, der(0x06, byteArrayOf(0x55, 4, 3)), der(0x0C, "GhostDesk".toByteArray()))))
    val content = der(
        0x30, der(0xA0, der(0x02, byteArrayOf(2))), der(0x02, BigInteger(126, SecureRandom()).setBit(126).toByteArray()), algorithm,
        name, der(0x30, day(-1), day(1)), name, keys.public.encoded
    )
    val signature = Signature.getInstance("SHA256withECDSA").run { initSign(keys.private); update(content); sign() }
    val certificate = der(0x30, content, algorithm, der(0x03, byteArrayOf(0), signature))
    return NearbyIdentity(
        keys.private, CertificateFactory.getInstance("X.509").generateCertificate(certificate.inputStream()) as X509Certificate
    )
}

/**
 * Asks who listens at [host], which is looked up here: never call this on the main thread or the hub's worker.
 * [allowed] gets both ends of the connection before anything is said. Throws when no device of ours answers in time.
 * A [hello] that does not say who asks comes with a throwaway key, as [identity] would tell. [onPeer] gets the id of whoever
 * is there before anything is said.
 */
internal fun askHello(
    host: String, port: Int, identity: NearbyIdentity, hello: NearbyHello, clock: () -> Long = ::nearbyClock,
    onPeer: (String) -> Unit = {},
    onAnswer: (peerId: String, answer: NearbyHello, peer: InetAddress) -> Unit = { _, _, _ -> },
    /** Shows the own key also with a hello that names nothing. */
    asSelf: Boolean = false,
    allowed: (peer: InetAddress, local: InetAddress) -> Boolean
): NearbyDevice {
    val saved = host.endsWith(".ts.net")
    val address = InetAddress.getAllByName(host).firstOrNull { !saved || isTailnetAddress(it) } ?: throw NearbyException("unreachable")
    val plain = Socket()
    val watchdog = NearbyWatchdog(plain, clock).apply { allow(ASK_MS) }
    try {
        plain.connect(InetSocketAddress(address, port), ASK_MS.toInt())
        if (!allowed(address, plain.localAddress)) throw NearbyException("unreachable")
        val key = if (hello.port == 0 && !asSelf) throwawayIdentity() else identity
        val tls = nearbySslContext(key).socketFactory.createSocket(plain, address.hostAddress, port, false) as SSLSocket
        tls.useClientMode = true
        tls.enabledProtocols = tls.supportedProtocols.filter { it == "TLSv1.2" || it == "TLSv1.3" }.toTypedArray()
        tls.startHandshake()
        tls.soTimeout = 100
        val link = NearbyLink(plain, tls, watchdog)
        link.onTick = { if (link.late) throw NearbyException("connection") }
        onPeer(link.peerId)
        writeFrame(link.output, hello.encode())
        val answer = NearbyHello.parse(readFrame(link.input), answer = true)
        onAnswer(link.peerId, answer, address)
        return NearbyDevice(link.peerId, answer.name, answer.device, listOf(NearbyRoute(address, port, tailnet = true, host = host)), user = answer.user)
    } finally {
        watchdog.close()
        plain.closeQuietly()
    }
}

/**
 * [askHello] that says [hello] only to a device that is [paired]. Others are asked without telling who asks. One that takes only
 * paired devices refuses that first question, but its key has told who it is.
 */
internal fun askHelloIfPaired(
    host: String, port: Int, identity: NearbyIdentity, hello: (String) -> NearbyHello, paired: (String) -> Boolean,
    onAnswer: (peerId: String, answer: NearbyHello, peer: InetAddress) -> Unit = { _, _, _ -> },
    asSelf: Boolean = false,
    allowed: (peer: InetAddress, local: InetAddress) -> Boolean
): NearbyDevice {
    var id = ""
    val asStranger = runCatching { askHello(host, port, identity, NearbyHello(), onPeer = { id = it }, onAnswer = onAnswer, allowed = allowed) }
    val named = hello(id)
    if (named.port == 0 && !asSelf || !paired(id)) return asStranger.getOrThrow()
    return askHello(host, port, identity, named, onPeer = { if (it != id) throw NearbyException("identity") }, onAnswer = onAnswer, allowed = allowed, asSelf = asSelf)
}

internal fun askHelloIfPaired(
    host: String, port: Int, identity: NearbyIdentity, hello: NearbyHello, paired: (String) -> Boolean,
    allowed: (peer: InetAddress, local: InetAddress) -> Boolean
): NearbyDevice = askHelloIfPaired(host, port, identity, { hello }, paired, allowed = allowed)

/**
 * One entry per device, paired ones first, then by name. Routes are merged across LAN, direct, Tailscale, and
 * Bluetooth in B6 priority order. A name told over Tailscale came with the device's key, so it wins over an
 * announced one; a paired device keeps the name that it was paired under.
 */
internal fun mergedDevices(
    network: List<NearbyDevice>, tailnet: List<NearbyDevice>, paired: List<NearbyPaired> = emptyList(),
    removed: List<String> = emptyList(), mismatched: (String) -> Boolean = { false },
    direct: List<NearbyDevice> = emptyList(), bluetooth: List<NearbyDevice> = emptyList()
): List<NearbyDevice> {
    val stored = paired.associateBy { it.id }
    val byId = LinkedHashMap<String, NearbyDevice>()
    for (source in listOf(network, bluetooth, direct, tailnet)) {
        for (device in source) {
            val prev = byId[device.id]
            val routes = (prev?.routes.orEmpty() + device.routes).sortedBy { it.kind.ordinal }
            byId[device.id] = device.copy(routes = routes)
        }
    }
    return byId.values
        .map { device ->
            val known = stored[device.id]
                ?: return@map device.copy(mismatch = mismatched(device.id), removed = device.id in removed)
            device.copy(name = known.name, user = known.user.ifEmpty { device.user }, paired = true)
        }
        .sortedWith(compareBy({ !it.paired }, { it.name.lowercase() }, { it.id }))
}

/**
 * Finds devices on Tailscale, which carries no announcements: asks the saved [computers] who they are, and keeps the
 * devices that asked this phone. Everything except [heard] and [ask] runs on [worker], which has one thread.
 * Nothing is stored.
 */
internal class NearbyTailnet(
    private val worker: ScheduledExecutorService, private val own: () -> InetAddress?,
    private val computers: () -> List<String>, private val ask: (host: String, port: Int, own: InetAddress) -> NearbyDevice,
    private val clock: () -> Long = ::nearbyClock, private val onDevices: (List<NearbyDevice>) -> Unit
) {
    /** An address to ask: of a saved computer, a mesh hint, or a device that called. */
    private class Target(val host: String, val port: Int, val saved: Boolean, val hinted: Boolean = false) {
        var device: NearbyDevice? = null
        var askedMs = NEVER
        var seenMs = NEVER
        var misses = 0
        var busy = false

        fun due(now: Long) = !busy && now - askedMs >= if (device != null && misses == 0) ANSWERED_MS else AGAIN_MS
    }

    private val targets = LinkedHashMap<String, Target>()
    private var ownId = ""
    private var address: InetAddress? = null
    private var looking: ScheduledFuture<*>? = null

    /** The target whose address is listed, by device. */
    private val chosen = HashMap<String, Target>()
    private var shown = emptyList<NearbyDevice>()

    /** Anything that fails here costs these devices, never the app. */
    private fun guarded(block: () -> Unit) = try {
        block()
    } catch (e: Exception) {
        AppLog.w(TAG, "Looking on Tailscale failed: $e")
    }

    fun browse(on: Boolean, ownId: String) {
        this.ownId = ownId
        if (on == (looking != null)) return
        looking?.cancel(false)
        looking = if (on) worker.scheduleWithFixedDelay({ guarded(::look) }, 0, LOOK_MS, TimeUnit.MILLISECONDS) else null
        if (!on) forget(null)
    }

    /** Adds gossiped Tailscale `(ip, port)` endpoints (bounded, deduplicated, TTL 5 min). */
    fun addHints(hints: List<Pair<String, Int>>) = worker.execute {
        guarded {
            val here = own() ?: return@guarded
            val now = clock()
            for ((ip, port) in hints) {
                if (port !in 1..65535 || ip == here.hostAddress || !isShareableIpv4(ip)) continue
                val addr = runCatching { InetAddress.getByName(ip) }.getOrNull() ?: continue
                if (!isTailnetAddress(addr)) continue
                val k = key(ip, port)
                val existing = targets[k]
                if (existing != null) {
                    if (existing.device == null) { // a listed one is kept by its own answers alone
                        existing.seenMs = now
                        existing.misses = 0
                    }
                } else {
                    val hinted = targets.entries.filter { it.value.hinted }
                    if (hinted.size >= MESH_HINTS_MAX) {
                        hinted.minByOrNull { it.value.seenMs }?.let { targets.remove(it.key) }
                    }
                    targets[k] = Target(ip, port, saved = false, hinted = true).also { it.seenMs = now }
                }
            }
            if (looking != null) look()
        }
    }

    /** Resets retry timers and immediately re-probes known Tailscale peers and hints. */
    fun scanNow() = worker.execute {
        guarded {
            targets.values.forEach {
                it.askedMs = NEVER
                it.misses = 0
            }
            if (looking != null) look()
        }
    }

    private fun forget(newAddress: InetAddress?) {
        address = newAddress
        targets.clear()
        publish()
    }

    /** Asks whoever is due. */
    internal fun look() {
        val here = own()
        if (here != address) forget(here)
        if (here == null) return
        val hosts = computers().filter { it != here.hostAddress }
        targets.values.removeAll { it.saved && it.host !in hosts }
        val now = clock()
        targets.values.removeAll { it.hinted && !it.busy && it.device == null && now - it.seenMs >= MESH_HINT_TTL_MS }
        for (host in hosts) if (targets[key(host, ASK_PORT)]?.saved != true) targets[key(host, ASK_PORT)] = Target(host, ASK_PORT, true)
        publish()
        val free = ASKS_MAX - targets.values.count { it.busy }
        targets.values.filter { it.due(now) }.sortedBy { it.askedMs }.take(maxOf(0, free)).forEach { start(it, now, here) }
    }

    private fun start(target: Target, now: Long, here: InetAddress) {
        target.busy = true
        target.askedMs = now
        thread(name = "nearby-ask", isDaemon = true) {
            val found = runCatching { ask(target.host, target.port, here) }.getOrNull()
            worker.execute { guarded { finished(target, now, found) } }
        }
    }

    private fun finished(target: Target, askedMs: Long, found: NearbyDevice?) {
        target.busy = false
        if (targets[key(target.host, target.port)] !== target) return // forgotten meanwhile
        if (found != null && found.id != ownId) {
            // Whoever answers there has taken the place of anybody else.
            target.device = if (target.saved) found else found.copy(routes = found.routes.map { it.copy(host = "") })
            target.misses = 0
            target.seenMs = clock()
        } else if (target.seenMs <= askedMs && ++target.misses >= MISSES_MAX) { // or it called meanwhile
            target.device = null
            if (!target.saved) targets.remove(key(target.host, target.port))
        }
        publish()
    }

    /** A device at [peer] introduced itself on a connection to [local]. From any thread. */
    fun heard(id: String, hello: NearbyHello, peer: InetAddress, local: InetAddress) =
        worker.execute { guarded { called(id, hello, peer, local) } }

    private fun called(id: String, hello: NearbyHello, peer: InetAddress, local: InetAddress) {
        if (looking == null || id == ownId || hello.port == 0 || !isOverTailnet(peer, local, address)) return
        val host = peer.hostAddress.orEmpty()
        val known = targets[key(host, hello.port)]
        // Anybody could name another's port. Asking there will tell.
        if (known?.device != null && known.device?.id != id) return
        val callers = targets.values.filter { !it.saved }
        if (known == null && (callers.size >= CALLERS_MAX || callers.count { it.host == host } >= CALLERS_PER_ADDRESS)) return
        val target = known ?: Target(host, hello.port, false).also { targets[key(host, hello.port)] = it }
        val route = NearbyRoute(peer, hello.port, tailnet = true, host = if (target.saved) host else "")
        target.device = NearbyDevice(id, hello.name, hello.device, listOf(route), user = hello.user)
        target.misses = 0
        target.seenMs = clock()
        target.askedMs = target.seenMs
        publish()
    }

    private fun key(host: String, port: Int) = "$host:$port"

    /**
     * The address that is listed stays while it answers: anybody could pass our questions on to the device, and so seem to
     * be another address of it. [all] have the same device.
     */
    private fun choose(held: Target?, all: List<Target>): Target {
        val answering = all.firstOrNull { it.misses == 0 } ?: all.first()
        if (held == null || held !in all) return answering
        // The same place under the name that the user saved.
        val saved = all.firstOrNull { it.saved && it.device?.address == held.device?.address && it.device?.port == held.device?.port }
        return if (held.misses == 0) saved ?: held else answering
    }

    private fun publish() {
        val found = targets.values.filter { it.device != null }.sortedBy { !it.saved }.groupBy { it.device?.id.orEmpty() }
        chosen.keys.retainAll(found.keys)
        for ((id, all) in found) chosen[id] = choose(chosen[id], all)
        val devices = found.keys.mapNotNull { chosen[it]?.device }
        if (devices == shown) return
        shown = devices
        onDevices(devices)
    }
}
