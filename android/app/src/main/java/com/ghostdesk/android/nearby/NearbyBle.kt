package com.ghostdesk.android.nearby

import android.bluetooth.BluetoothDevice
import android.content.Context
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.NearbyWho
import java.net.Socket
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

private const val TAG = "NearbyBle"
const val BLE_BRIEF_SCAN_MS = 20_000L
private const val BLE_PEER_TTL_MS = 60_000L
private const val BLE_CONNECT_RETRY_MS = 10_000L
private const val BLE_REAP_MS = 10_000L
private const val BLE_HOUR_SECONDS = 3600L

/**
 * Coordinates BLE discovery ([BleFinder]), L2CAP LE CoC transport ([BleLinkServer] / [dialBleLink]),
 * rate-limiting ([NearbyGuard.enterBluetooth]), and discovered Bluetooth [NearbyDevice] entries.
 */
internal class NearbyBle(
    private val context: Context,
    private val worker: ScheduledExecutorService,
    private val guard: NearbyGuard,
    private val identity: () -> NearbyIdentity,
    private val accountSecret: () -> String?,
    private val serve: (Socket, NearbyGuard.Visit, () -> Boolean) -> Unit,
    private val onDevices: (List<NearbyDevice>) -> Unit,
    private val isHost: () -> Boolean = { false },
    private val clock: () -> Long = ::nearbyClock,
    private val wallClockSec: () -> Long = { System.currentTimeMillis() / 1000L }
) {
    private class Entry(
        var ad: BleAd,
        var seenMs: Long,
        var lastDialMs: Long = Long.MIN_VALUE / 2,
        var device: NearbyDevice? = null,
        var dialing: Boolean = false,
        var btDevice: BluetoothDevice? = null
    )

    private val finder = BleFinder(context) { peer ->
        worker.execute { guarded { onPeerSeen(peer) } }
    }
    private val server = BleLinkServer(
        context,
        admit = { btAddress, drop -> guard.enterBluetooth(btAddress, drop) },
        serve = serve
    )
    private val deviceList = MutableStateFlow(emptyList<NearbyDevice>())

    val status: StateFlow<BleStatus> = finder.status
    val devices: StateFlow<List<NearbyDevice>> = deviceList.asStateFlow()

    // Only touched on [worker].
    private val peers = LinkedHashMap<String, Entry>()
    private val deviceCache = ConcurrentHashMap<String, BluetoothDevice>()
    private var lastNeeds = NearbyNeeds()
    private var scanUntilMs = 0L
    private var briefTimer: ScheduledFuture<*>? = null
    private var reaper: ScheduledFuture<*>? = null
    private var hidConnected = false
    private var cachedSecret: String? = null
    private var cachedKey: ByteArray? = null
    private var randomHintHour = -1L
    private var randomHintBytes: ByteArray? = null
    private var published = emptyList<NearbyDevice>()

    private fun guarded(block: () -> Unit) = try {
        block()
    } catch (e: Exception) {
        AppLog.w(TAG, "Bluetooth nearby step failed: $e")
    }

    /** Updates advertise, L2CAP server, and scan state according to [needs]. Call on [worker]. */
    fun update(needs: NearbyNeeds) {
        lastNeeds = needs
        val advertise = needs.bleAdvertise
        if (advertise) {
            val psm = server.open()
            val bytes = psm?.let { buildAdBytes(it, needs.settings.who == NearbyWho.EVERYONE) }
            finder.advertise(bytes != null, bytes, balanced = needs.app)
        } else {
            finder.advertise(false, null, balanced = false)
            server.close()
        }
        val brief = scanUntilMs > clock()
        finder.scan(needs.shouldBleScan(briefScan = brief, hidConnected = hidConnected), open = needs.app)
        if (needs.run && reaper == null) {
            reaper = worker.scheduleWithFixedDelay({ guarded(::reap) }, BLE_REAP_MS, BLE_REAP_MS, TimeUnit.MILLISECONDS)
        } else if (!needs.run) {
            reaper?.cancel(false)
            reaper = null
        }
    }

    /** Scans for 20 seconds when something waits to be sent while the app is not open. */
    fun scanBrief(needs: NearbyNeeds = lastNeeds) {
        scanUntilMs = clock() + BLE_BRIEF_SCAN_MS
        briefTimer?.cancel(false)
        briefTimer = worker.schedule({ guarded { update(lastNeeds) } }, BLE_BRIEF_SCAN_MS, TimeUnit.MILLISECONDS)
        update(needs)
    }

    /** Pauses scanning while the Bluetooth HID controller is connected, keeping advertising on. */
    fun setHidConnected(connected: Boolean) {
        hidConnected = connected
        finder.setHidConnected(connected)
        update(lastNeeds)
    }

    /** Stops advertising, scanning, and the L2CAP listener, and clears discovered peers. */
    fun stop() {
        briefTimer?.cancel(false)
        briefTimer = null
        reaper?.cancel(false)
        reaper = null
        scanUntilMs = 0L
        finder.stopAll()
        server.close()
        peers.clear()
        deviceCache.clear()
        publish()
    }

    /** Dials a discovered Bluetooth route and verifies [expectedId] via mutual TLS. */
    fun connectBluetooth(
        route: NearbyRoute,
        expectedId: String,
        identity: NearbyIdentity,
        ticket: NearbyTicket,
        clock: () -> Long,
        waits: NearbyWaits
    ): NearbyLink = dialBleLink(
        context, route, expectedId, identity, ticket, clock, waits,
        resolveDevice = { addr -> deviceCache[addr.uppercase()] }
    )

    private fun currentHintKey(): ByteArray? {
        val secret = accountSecret()
        if (secret == null) {
            cachedSecret = null
            cachedKey?.fill(0)
            cachedKey = null
            return null
        }
        if (secret != cachedSecret || cachedKey == null) {
            cachedKey?.fill(0)
            cachedSecret = secret
            cachedKey = bleHintKey(secret)
        }
        return cachedKey
    }

    private fun buildAdBytes(psm: Int, strangers: Boolean): ByteArray {
        val nowSec = wallClockSec()
        val key = currentHintKey()
        val hint = if (key != null) {
            bleHintAt(key, nowSec)
        } else {
            val hour = if (nowSec < 0L) 0L else nowSec / BLE_HOUR_SECONDS
            if (hour != randomHintHour || randomHintBytes == null) {
                randomHintHour = hour
                randomHintBytes = bleRandomHint()
            }
            requireNotNull(randomHintBytes)
        }
        var flags = 0
        if (strangers) flags = flags or BLE_FLAG_STRANGERS
        if (isHost()) flags = flags or BLE_FLAG_HOST
        return BleAd(BLE_AD_VERSION, psm, flags, hint).encode()
    }

    private fun onPeerSeen(peer: BlePeer) {
        val nowMs = clock()
        val nowSec = wallClockSec()
        val key = currentHintKey()
        if (!bleShouldConnect(key, nowSec, looking = lastNeeds.app, ad = peer.ad)) return
        val existing = peers[peer.address]
        val psmChanged = existing != null && existing.ad.psm != peer.ad.psm
        val entry = existing?.also {
            it.ad = peer.ad
            it.seenMs = nowMs
            if (peer.device != null) {
                it.btDevice = peer.device
                deviceCache[peer.address.uppercase()] = peer.device
            }
            if (psmChanged) it.device = null
        } ?: Entry(peer.ad, nowMs, btDevice = peer.device).also {
            peers[peer.address] = it
            if (peer.device != null) deviceCache[peer.address.uppercase()] = peer.device
        }
        if (psmChanged) publish()
        val needsProbe = !entry.dialing && (entry.device == null || psmChanged) &&
            (psmChanged || nowMs - entry.lastDialMs >= BLE_CONNECT_RETRY_MS)
        if (needsProbe) probe(peer.address, entry, peer.ad.psm, nowMs)
    }

    private fun probe(btAddress: String, entry: Entry, psm: Int, nowMs: Long) {
        val own = try {
            identity()
        } catch (_: NearbyException) {
            return
        }
        val cachedDevice = entry.btDevice
        entry.dialing = true
        entry.lastDialMs = nowMs
        thread(name = "nearby-ble-probe", isDaemon = true) {
            val result = runCatching { helloOverBle(btAddress, psm, own, cachedDevice) }
            result.exceptionOrNull()?.let { err ->
                AppLog.w(TAG, "BLE probe failed: ${err.javaClass.simpleName}")
            }
            val found = result.getOrNull()
            worker.execute {
                guarded {
                    entry.dialing = false
                    if (peers[btAddress] !== entry) return@guarded
                    if (found != null && found.id != own.id) {
                        val iter = peers.entries.iterator()
                        while (iter.hasNext()) {
                            val (addr, other) = iter.next()
                            if (other !== entry && other.device?.id == found.id) {
                                iter.remove()
                                deviceCache.remove(addr.uppercase())
                            }
                        }
                        entry.device = found
                        entry.seenMs = clock()
                        publish()
                    }
                }
            }
        }
    }

    private fun helloOverBle(
        btAddress: String,
        psm: Int,
        own: NearbyIdentity,
        cachedDevice: BluetoothDevice?
    ): NearbyDevice {
        val route = NearbyRoute.bluetooth(btAddress, psm)
        val link = dialBleLink(
            context, route, expectedId = null, identity = own, ticket = NearbyTicket(),
            clock = clock, resolveDevice = { cachedDevice }
        )
        try {
            link.allow(10_000L)
            link.onTick = { if (link.late) throw NearbyException("connection") }
            writeFrame(link.output, NearbyHello().encode())
            val answer = NearbyHello.parse(readFrame(link.input), answer = true)
            return NearbyDevice(link.peerId, answer.name, answer.device, listOf(route), user = answer.user)
        } finally {
            link.abort()
        }
    }

    private fun reap() {
        val nowMs = clock()
        var removed = false
        val iter = peers.entries.iterator()
        while (iter.hasNext()) {
            val (addr, entry) = iter.next()
            if (!entry.dialing && nowMs - entry.seenMs >= BLE_PEER_TTL_MS) {
                iter.remove()
                deviceCache.remove(addr.uppercase())
                removed = true
            }
        }
        if (removed) publish()
    }

    private fun publish() {
        val devices = peers.values.mapNotNull { it.device }
        if (devices == published) return
        published = devices
        deviceList.value = devices
        onDevices(devices)
    }
}
