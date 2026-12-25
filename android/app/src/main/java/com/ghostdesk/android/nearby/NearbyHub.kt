package com.ghostdesk.android.nearby

import android.annotation.SuppressLint
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.SystemClock
import android.provider.Settings
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.MachineRepository
import com.ghostdesk.android.data.SettingsRepository
import java.io.IOException
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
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

private const val PORT = 7445
private const val TRANSFERS_MAX = 16
private const val PROGRESS_MS = 200L
private const val TAG = "Nearby"

/** What decides which parts of [NearbyHub] run. */
internal data class NearbyNeeds(
    /** Started activities. Two overlap while the screen turns. */
    val activities: Int = 0,
    val service: Boolean = false,
    /** A transfer is [NearbyTransfer.running]. */
    val busy: Boolean = false,
    val settings: AppSettings = AppSettings()
) {
    val app: Boolean get() = activities > 0
    val run: Boolean get() = app || service

    /** Found by others, and open to requests. The service may also run only to finish a transfer. */
    val visible: Boolean get() = settings.nearbyVisible && (app || service && settings.receiveInBackground)
    val browse: Boolean get() = app

    /** Android lets only an app on screen start the service, so this waits for that. */
    val startService: Boolean get() = app && !service && (settings.receiveInBackground || busy)
}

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

    /** Of every open incoming connection, also before it has asked anything. */
    private val incoming = ConcurrentHashMap.newKeySet<NearbyTicket>()

    private val deviceList = MutableStateFlow(emptyList<NearbyDevice>())
    private val transferList = MutableStateFlow(emptyList<NearbyTransfer>())
    private val visibleNow = MutableStateFlow(false)

    /** Filled only while the app is open. */
    val devices: StateFlow<List<NearbyDevice>> = deviceList.asStateFlow()

    /** Newest first, with the last finished ones. */
    val transfers: StateFlow<List<NearbyTransfer>> = transferList.asStateFlow()

    /** Whether other devices can find this phone and ask it right now. */
    val visible: StateFlow<Boolean> = visibleNow.asStateFlow()

    private lateinit var context: Context
    private lateinit var repository: SettingsRepository
    private lateinit var notifications: NearbyNotifications
    private lateinit var discovery: NearbyDiscovery
    private lateinit var tailnet: NearbyTailnet

    // Only on the worker.
    private var needs = NearbyNeeds()
    private var onNetwork = emptyList<NearbyDevice>()
    private var onTailnet = emptyList<NearbyDevice>()

    @Volatile // written only on the worker
    private var listener: ServerSocket? = null

    private val identity by lazy { NearbyIdentity.load() } // tried again after a failure

    /** The only [SettingsRepository] to use: another one would overwrite its changes. */
    @Synchronized
    fun settings(context: Context): SettingsRepository {
        if (!::repository.isInitialized) {
            this.context = context.applicationContext
            repository = SettingsRepository(this.context)
            notifications = NearbyNotifications(this.context)
            discovery = NearbyDiscovery(this.context, worker) { onNetwork = it; mergeDevices() }
            val computers = { savedTailnetHosts(MachineRepository.shared(this.context)) }
            tailnet = NearbyTailnet(worker, { ownTailnetAddress(this.context) }, computers, ::askWho) { onTailnet = it; mergeDevices() }
            CoroutineScope(SupervisorJob() + worker.asCoroutineDispatcher()).launch {
                repository.settings.collect { change() }
            }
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
        if (!needs.visible) closeListener() else if (listener == null) listener = listen()
        val port = listener?.localPort
        visibleNow.value = port != null
        discovery.announce(id, ownName(), port)
        discovery.browse(needs.browse, id)
        tailnet.browse(needs.browse, id)
    }

    private fun stop() {
        visibleNow.value = false
        closeListener()
        (tickets.values + incoming).forEach { it.cancel() }
        discovery.announce("", "", null)
        discovery.browse(false, "")
        tailnet.browse(false, "")
    }

    private fun mergeDevices() {
        deviceList.value = mergedDevices(onNetwork, onTailnet)
    }

    /** While hidden, this phone does not say who asks, not even by its key. */
    private fun askWho(host: String, port: Int, own: InetAddress): NearbyDevice {
        val open = listener?.takeIf { visibleNow.value }?.localPort
        return askHello(host, port, identity, if (open == null) NearbyHello() else NearbyHello(ownName(), "phone", open)) { peer, local ->
            isOverTailnet(peer, local, own)
        }
    }

    private fun closeListener() {
        listener?.close()
        listener = null
    }

    /** What the owner called this phone, or else its model. */
    private fun ownName(): String =
        nearbyName(Settings.Global.getString(context.contentResolver, Settings.Global.DEVICE_NAME) ?: Build.MODEL.orEmpty())

    /* ---- receiving ---- */

    private fun listen(): ServerSocket? {
        for (port in listOf(PORT, 0)) {
            val socket = ServerSocket()
            try {
                socket.reuseAddress = true
                socket.bind(InetSocketAddress(port))
                thread(name = "nearby-listen", isDaemon = true) { acceptFrom(socket) }
                return socket
            } catch (e: IOException) {
                socket.close()
                AppLog.w(TAG, "Port $port cannot be opened: $e")
            }
        }
        return null
    }

    private fun acceptFrom(listener: ServerSocket) {
        while (!listener.isClosed) {
            val socket = try {
                listener.accept()
            } catch (_: IOException) {
                // Closed, or out of descriptors for a moment.
                if (!listener.isClosed) Thread.sleep(200)
                continue
            }
            val visit = socket.inetAddress?.let { guard.enter(it, socket.localAddress) }
            if (visit == null) {
                runCatching { socket.close() }
                continue
            }
            thread(name = "nearby-receive", isDaemon = true) {
                val ticket = NearbyTicket()
                incoming += ticket
                if (listener.isClosed) ticket.cancel() // stopped before it was in the list
                try {
                    receiveFiles(
                        socket, visit, identity, visibleNow::value, NearbyStorage(context), Tracker(from = socket),
                        SystemClock::elapsedRealtime, ticket = ticket, name = ::ownName
                    )
                } catch (e: Throwable) { // nothing a stranger sends may end the app
                    AppLog.e(TAG, "Receiving failed: $e")
                } finally {
                    incoming -= ticket
                    visit.close()
                    socket.closeQuietly()
                }
            }
        }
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
