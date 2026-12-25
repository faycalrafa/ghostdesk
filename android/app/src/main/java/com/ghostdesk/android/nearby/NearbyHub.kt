package com.ghostdesk.android.nearby

import android.annotation.SuppressLint
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.SystemClock
import android.provider.Settings
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.MachineRepository
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.data.SettingsRepository
import java.io.File
import java.net.InetAddress
import java.net.Socket
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

private const val TRANSFERS_MAX = 16
private const val PROGRESS_MS = 200L
private const val TAG = "Nearby"

/**
 * Nearby sharing, once per process. It runs while an activity is started or [NearbyService] runs.
 * Every function may be called from any thread and returns at once.
 */
@SuppressLint("StaticFieldLeak") // only the application context
object NearbyHub {
    private val worker = ScheduledThreadPoolExecutor(1) { Thread(it, "nearby-hub").apply { isDaemon = true } }.apply {
        setKeepAliveTime(10, TimeUnit.SECONDS)
        allowCoreThreadTimeOut(true)
    }
    private val guard = NearbyGuard({ ownTailnetAddress(context) }) { nearbySubnets(context) }
    private val tickets = ConcurrentHashMap<String, NearbyTicket>()
    private val listener = NearbyListener({ socket -> socket.inetAddress?.let { guard.enter(it, socket.localAddress, socket::closeQuietly) } }, ::serve)

    private val deviceList = MutableStateFlow(emptyList<NearbyDevice>())
    private val transferList = MutableStateFlow(emptyList<NearbyTransfer>())
    private val visibleNow = MutableStateFlow(false)
    private val pairingNow = MutableStateFlow<NearbyPairing?>(null)

    /** Filled only while the app is open. */
    val devices: StateFlow<List<NearbyDevice>> = deviceList.asStateFlow()

    /** Newest first, with the last finished ones. */
    val transfers: StateFlow<List<NearbyTransfer>> = transferList.asStateFlow()

    /** Whether other devices can find this phone and ask it right now. */
    val visible: StateFlow<Boolean> = visibleNow.asStateFlow()

    /** The pairing that runs, or the last one. */
    val pairing: StateFlow<NearbyPairing?> = pairingNow.asStateFlow()

    /** Also the absent ones. Like [hasPasskey] and everything about pairing, only after [settings]. */
    val pairedDevices: StateFlow<List<NearbyPaired>> get() = trust.devices
    val hasPasskey: StateFlow<Boolean> get() = trust.hasPasskey

    private lateinit var context: Context
    private lateinit var repository: SettingsRepository
    private lateinit var notifications: NearbyNotifications
    private lateinit var discovery: NearbyDiscovery
    private lateinit var tailnet: NearbyTailnet
    private lateinit var trust: NearbyTrust
    private lateinit var pairer: NearbyPairer

    // Only on the worker.
    private var needs = NearbyNeeds()
    private var onNetwork = emptyList<NearbyDevice>()
    private var onTailnet = emptyList<NearbyDevice>()

    private val identity by lazy { NearbyIdentity.load() } // tried again after a failure

    /** The only [SettingsRepository] to use: another one would overwrite its changes. */
    @Synchronized
    fun settings(context: Context): SettingsRepository {
        if (!::repository.isInitialized) {
            this.context = context.applicationContext
            repository = SettingsRepository(this.context)
            notifications = NearbyNotifications(this.context)
            trust = NearbyTrust(File(this.context.noBackupFilesDir, "nearby"))
            pairer = NearbyPairer(
                { identity }, trust, { repository.settings.value.who }, ::ownName,
                { device, ticket ->
                    reach(device, { ownTailnetAddress(this.context) }, identity, ticket, SystemClock::elapsedRealtime, NearbyWaits())
                }, SystemClock::elapsedRealtime, onPause = { notifications.showPause() }
            ) { pairingNow.value = it; notifications.show(it) }
            discovery = NearbyDiscovery(this.context, worker) { onNetwork = it; mergeDevices() }
            val computers = { savedTailnetHosts(MachineRepository.shared(this.context)) }
            tailnet = NearbyTailnet(worker, { ownTailnetAddress(this.context) }, computers, ::askWho) { onTailnet = it; mergeDevices() }
            val scope = CoroutineScope(SupervisorJob() + worker.asCoroutineDispatcher())
            scope.launch { repository.settings.collect { change() } }
            scope.launch { trust.devices.collect { mergeDevices() } }
        }
        return repository
    }

    /* ---- life cycle ---- */

    /** From an activity's `onStart`. */
    fun appStarted(context: Context) {
        settings(context)
        change { it.copy(activities = it.activities + 1) }
    }

    /** From the same activity's `onStop`. It counts a little later, so turning the screen ends nothing. */
    fun appStopped() = change(2_000) { it.copy(activities = maxOf(0, it.activities - 1)) }

    internal fun serviceStarted(context: Context) {
        settings(context)
        change { it.copy(service = true) }
    }

    internal fun serviceStopped() = change { it.copy(service = false) }

    /** Android did not allow the service. Without this the switch would claim something untrue. */
    internal fun serviceRefused(context: Context, e: Exception) {
        AppLog.w(TAG, "Android refused the background service: $e")
        settings(context).run { if (settings.value.receiveInBackground) update { it.copy(receiveInBackground = false) } }
    }

    private fun change(delayMs: Long = 0, edit: (NearbyNeeds) -> NearbyNeeds = { it }) {
        worker.schedule({
            try {
                needs = edit(needs).copy(settings = repository.settings.value, busy = transferList.value.any { it.running })
                refresh()
            } catch (e: Exception) {
                AppLog.e(TAG, "Nearby sharing failed: $e")
            }
        }, delayMs, TimeUnit.MILLISECONDS)
    }

    private fun refresh() {
        if (needs.startService) NearbyService.start(context)
        if (!needs.run) return stop()
        val id = try {
            identity.id
        } catch (e: NearbyException) {
            AppLog.e(TAG, "The device key cannot be read or created: ${e.cause ?: e}")
            return stop()
        }
        // An open port would tell others that this phone is here, so it is closed while hidden.
        if (needs.visible) listener.open() else listener.close()
        val port = listener.port
        visibleNow.value = port != null
        pairer.cancel { !needs.allows(it) }
        pairer.cancelUnwelcome()
        // The announcement reaches everybody, so with paired devices only it tells no name; those know it.
        discovery.announce(id, if (needs.settings.who == NearbyWho.EVERYONE) ownName() else "GhostDesk", port)
        discovery.browse(needs.browse, id)
        tailnet.browse(needs.browse, id)
    }

    private fun stop() {
        visibleNow.value = false
        listener.close()
        tickets.values.forEach { it.cancel() }
        pairer.cancel { true }
        listener.cancelAll()
        discovery.announce("", "", null)
        discovery.browse(false, "")
        tailnet.browse(false, "")
    }

    private fun mergeDevices() {
        deviceList.value = mergedDevices(onNetwork, onTailnet, trust.devices.value)
    }

    /** While hidden, this phone does not say who asks, not even by its key; with paired devices only, just to those. */
    private fun askWho(host: String, port: Int, own: InetAddress): NearbyDevice {
        val open = listener.port?.takeIf { visibleNow.value }
        val hello = if (open == null) NearbyHello() else NearbyHello(ownName(), "phone", open)
        val allowed = { peer: InetAddress, local: InetAddress -> isOverTailnet(peer, local, own) }
        if (repository.settings.value.who == NearbyWho.EVERYONE) return askHello(host, port, identity, hello, allowed = allowed)
        return askHelloIfPaired(host, port, identity, hello, pairer::trusts, allowed)
    }

    /** What the owner called this phone, or else its model. */
    private fun ownName(): String =
        nearbyName(Settings.Global.getString(context.contentResolver, Settings.Global.DEVICE_NAME) ?: Build.MODEL.orEmpty())

    /* ---- receiving ---- */

    private fun serve(socket: Socket, visit: NearbyGuard.Visit, ticket: NearbyTicket) {
        receiveFiles(
            socket, visit, identity, visibleNow::value, NearbyStorage(context), Tracker(from = socket),
            SystemClock::elapsedRealtime, ticket = ticket, name = ::ownName, pairing = pairer
        )
    }

    /** Keeps one transfer in [transfers] and in the notifications up to date. */
    private class Tracker(private var id: String = "", private val from: Socket? = null) : NearbyEvents {
        private var shownMs = 0L
        private val overTailnet = isTailnetAddress(from?.inetAddress) // the guard has checked the rest

        override fun onHello(peerId: String, hello: NearbyHello) {
            // Devices on the local network announce themselves.
            if (from != null && overTailnet) tailnet.heard(peerId, hello, from.inetAddress, from.localAddress)
        }

        override fun onRequest(peerId: String, offer: NearbyOffer, ticket: NearbyTicket) {
            id = add(NearbyTransfer(newId(), true, peerId, offer.name, offer.files, overTailnet = overTailnet), ticket)
            // Hidden or stopped since the check: nobody would see this request.
            if (!visibleNow.value) ticket.cancel()
        }

        override fun onDirect(peerId: String, offer: NearbyOffer, ticket: NearbyTicket) {
            val name = trust.find(peerId)?.name ?: offer.name
            val transfer = NearbyTransfer(newId(), true, peerId, name, offer.files, 0, NearbyState.ACTIVE, overTailnet = overTailnet, direct = true)
            id = add(transfer, ticket)
            if (!visibleNow.value) ticket.cancel()
        }

        override fun onActive() {
            edit(id) { it.copy(state = NearbyState.ACTIVE) }
            change() // starts the service, to finish even when the app is left
        }

        override fun onProgress(bytes: Long) {
            val now = SystemClock.elapsedRealtime()
            if (now - shownMs < PROGRESS_MS) return
            shownMs = now
            edit(id) { it.copy(done = bytes) }
        }

        override fun onEnd(result: NearbyResult) {
            tickets.remove(id)
            edit(id) {
                val done = if (result.state == NearbyState.DONE) it.total else it.done
                it.copy(state = result.state, reason = result.reason, done = done)
            }
        }
    }

    /* ---- transfers ---- */

    /** Sends the files behind [uris] to [device]. Returns what is wrong when nothing can be started. */
    fun send(context: Context, device: NearbyDevice, uris: List<Uri>): String? {
        if (uris.isEmpty()) return "There is nothing to send."
        if (uris.size > NEARBY_FILES_MAX) return "At most $NEARBY_FILES_MAX files can be sent at once."
        settings(context)
        val ticket = NearbyTicket()
        val id = add(NearbyTransfer(newId(), false, device.id, device.name), ticket)
        NearbyService.lend(this.context, uris)
        change()
        thread(name = "nearby-send", isDaemon = true) {
            val events = Tracker(id)
            try {
                val sources = nearbySources(this.context, uris)
                edit(id) { it.copy(files = sources.map { file -> NearbyFile(file.name, file.size) }) }
                sendFiles(
                    device, { ownTailnetAddress(this.context) }, identity, ownName(), sources, ticket, events, SystemClock::elapsedRealtime
                )
            } catch (e: Exception) {
                AppLog.w(TAG, "Sending failed: $e")
                // "identity" would blame the other device for this phone's own key.
                val reason = if (e is NearbyException && e.reason == "identity") "" else "storage"
                if (tickets.containsKey(id)) events.onEnd(NearbyResult(NearbyState.FAILED, reason))
            }
        }
        return null
    }

    /** False when the request has already ended or been answered. */
    fun answer(id: String, accept: Boolean): Boolean = tickets[id]?.answer(accept) == true

    fun cancel(id: String) {
        // Closing a socket may block for a moment, and this is called from the screen.
        tickets[id]?.let { worker.execute { it.cancel() } }
    }

    /** Takes a finished transfer off the list. */
    fun dismiss(id: String) = transferList.update { list -> list.filterNot { it.id == id && it.finished } }

    /* ---- pairing ---- */

    /**
     * Starts pairing with [device], by its [passkey] or by comparing a number. Returns what is wrong when it cannot start;
     * otherwise [pairing] tells how it goes.
     */
    fun pair(device: NearbyDevice, passkey: String? = null): String? = pairer.start(device, passkey)

    /** Whether the numbers [match]. False when that pairing has ended or was answered. */
    fun answerPairing(id: String, match: Boolean): Boolean = pairer.answer(id, match)
    fun cancelPairing(id: String) = worker.execute { pairer.cancel { it.id == id } }

    /** With [tell], a notification says when that device can pair again by passkey. */
    fun unpair(id: String, tell: Boolean = false) = worker.execute {
        val device = trust.find(id)
        if (device != null && trust.remove(id)) notifications.removePaired(device, hint = tell && trust.hasPasskey.value)
    }

    /** Null removes the passkey. [done] gets what is wrong, or null, on another thread: this takes a moment. */
    fun setPasskey(passkey: String?, done: (String?) -> Unit) {
        thread(name = "nearby-passkey", isDaemon = true) {
            done(passkey?.let(::nearbyNewPasskeyProblem) ?: if (trust.setPasskey(passkey)) null else "The passkey could not be saved.")
        }
    }

    private fun newId() = UUID.randomUUID().toString()

    private fun add(transfer: NearbyTransfer, ticket: NearbyTicket): String {
        tickets[transfer.id] = ticket
        transferList.update { list ->
            val old = list.filter { it.finished }.drop(TRANSFERS_MAX - 1).toSet()
            listOf(transfer) + (list - old)
        }
        notifications.show(transfer)
        return transfer.id
    }

    private fun edit(id: String, change: (NearbyTransfer) -> NearbyTransfer) {
        transferList.update { list -> list.map { if (it.id == id) change(it) else it } }
        transferList.value.find { it.id == id }?.let(notifications::show)
    }
}
