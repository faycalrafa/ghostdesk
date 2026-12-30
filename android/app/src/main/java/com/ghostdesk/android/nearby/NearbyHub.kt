package com.ghostdesk.android.nearby

import android.annotation.SuppressLint
import android.content.Context
import android.net.Uri
import android.os.SystemClock
import com.ghostdesk.android.av.AV_SERVICE
import com.ghostdesk.android.av.AndroidAvDevices
import com.ghostdesk.android.av.AvAsks
import com.ghostdesk.android.av.AvForegroundService
import com.ghostdesk.android.av.AvService
import com.ghostdesk.android.av.avNeedsConsent
import com.ghostdesk.android.call.CallDesk
import com.ghostdesk.android.call.CallHub
import com.ghostdesk.android.live.LiveHub
import com.ghostdesk.android.master.ServerCards
import com.ghostdesk.android.cast.CastService
import com.ghostdesk.android.cast.createCastService
import com.ghostdesk.android.cast.createFolderHost
import com.ghostdesk.android.chat.CHAT_SERVICE
import com.ghostdesk.android.chat.ChatOwner
import com.ghostdesk.android.chat.ChatMail
import com.ghostdesk.android.chat.ChatService
import com.ghostdesk.android.chat.ChatVoice
import com.ghostdesk.android.chat.createChat
import com.ghostdesk.android.chat.createMail
import com.ghostdesk.android.chat.forCall
import com.ghostdesk.android.chat.forWalkie
import com.ghostdesk.android.chat.loadFetches
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.data.SettingsRepository
import com.ghostdesk.android.folders.FOLDER_SERVICE
import com.ghostdesk.android.folders.FolderHost
import com.ghostdesk.android.folders.FolderLook
import com.ghostdesk.android.folders.LocalFiles
import com.ghostdesk.android.reach.AndroidNetworks
import com.ghostdesk.android.reach.NetHub
import com.ghostdesk.android.reach.createNet
import com.ghostdesk.android.reach.ReachNative
import com.ghostdesk.android.reach.createReach
import com.ghostdesk.android.remote.RemoteLinks
import com.ghostdesk.android.remote.remoteTarget
import com.ghostdesk.android.screen.ScreenService
import com.ghostdesk.android.screen.createScreenService
import com.ghostdesk.android.transfers.FolderEntries
import com.ghostdesk.android.transfers.TransferLog
import com.ghostdesk.android.transfers.entryOf
import com.ghostdesk.android.walkie.AndroidWalkieCodec
import com.ghostdesk.android.walkie.AndroidWalkieSound
import com.ghostdesk.android.walkie.WalkieService
import java.io.File
import java.net.Socket
import java.util.concurrent.Future
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch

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
    private val guard = NearbyGuard({ ownTailnetAddress(context) }) { nearbySubnets(context) + DirectNetwork.subnets }
    private val kept = NearbyTransfers { transfer -> notifications.show(transfer); entryOf(transfer)?.let { log.put(it) } }
    private val accesses = NearbyAccesses()
    private val listener = NearbyListener({ socket -> socket.inetAddress?.let { guard.enter(it, socket.localAddress, socket::closeQuietly) } }, ::serve)

    private val deviceList = MutableStateFlow(emptyList<NearbyDevice>())
    private val visibleNow = MutableStateFlow(false)
    private val pairingNow = MutableStateFlow<NearbyPairing?>(null)

    /** Filled while the app is open, and to pair by itself while "Receive in the background" is on. */
    val devices: StateFlow<List<NearbyDevice>> = deviceList.asStateFlow()

    /** Newest first, with the last finished ones. */
    val transfers: StateFlow<List<NearbyTransfer>> = kept.list
    /** Whether other devices can find this phone and ask it now. */
    val visible: StateFlow<Boolean> = visibleNow.asStateFlow()

    /** Requests to control a computer, newest first. */
    val access: StateFlow<List<NearbyAccess>> get() = accesses.list
    /** The pairing that runs, or the last one. */
    val pairing: StateFlow<NearbyPairing?> = pairingNow.asStateFlow()
    /** The service channels and the requests for one. Only after [settings]. */
    lateinit var services: NearbyServices
        private set
    /** Messages and their history. Only after [settings]. */
    lateinit var chat: ChatService
        private set

    lateinit var voice: ChatVoice private set; lateinit var walkie: WalkieService private set // only after [settings]
    lateinit var calls: CallHub private set; lateinit var live: LiveHub private set // only after [settings]
    /** Every transfer, running and past. Only after [settings]. */
    lateinit var log: TransferLog private set
    internal lateinit var sends: NearbySends; private set
    internal lateinit var folderEntries: FolderEntries; private set
    lateinit var folders: FolderHost private set // shared folders, both directions; only after [settings]
    lateinit var av: AvService private set // speaker, microphone, webcam and sound; only after [settings]
    lateinit var cast: CastService private set // casting; only after [settings]
    internal lateinit var extras: NearbyExtras; private set // only after [settings]

    /** Pictures of screens, both directions. Only after [settings]. */
    lateinit var screen: ScreenService
        private set

    internal lateinit var can: CanService; private set
    lateinit var link: LinkService; private set
    /** Also the absent ones. Only after [settings]. */
    val friends: StateFlow<List<NearbyFriend>> get() = friendStore.list

    /** Requests to be friends: who asked us, and whom we asked. */
    val asked: StateFlow<List<NearbyFriendAsk>> get() = friendStore.asked
    val asks: StateFlow<List<NearbyFriendAsk>> get() = friendStore.asks

    /** Also the absent ones. Like [account] and everything about pairing, only after [settings]. */
    val pairedDevices: StateFlow<List<NearbyPaired>> get() = trust.devices

    /** The username; null without an account. */
    val account: StateFlow<String?> get() = trust.user

    /** BLE readiness. Only after [settings]. */
    val bleStatus: StateFlow<BleStatus> get() = ble.status

    private lateinit var context: Context
    private lateinit var repository: SettingsRepository
    private lateinit var notifications: NearbyNotifications
    private lateinit var discovery: NearbyDiscovery
    private lateinit var mesh: NearbyMeshCoordinator
    private lateinit var ble: NearbyBle
    private lateinit var trust: NearbyTrust
    private lateinit var pairer: NearbyPairer
    private lateinit var friendStore: NearbyFriends
    private lateinit var friendService: NearbyFriendService
    internal lateinit var qr: NearbyQrDesk; private set // only after [settings]
    private lateinit var avAsks: AvAsks; private lateinit var parts: NearbyParts
    internal lateinit var net: NetHub; private set // over the Internet; only after [settings]
    private lateinit var owner: ChatOwner; private lateinit var mail: ChatMail
    val person: Person? get() = owner.person() // null when none can be made; reads files the first time

    // Only on the worker.
    private var needs = NearbyNeeds()
    private var nextLook: ScheduledFuture<*>? = null
    private var notified = emptySet<String>()

    private val identity by lazy { NearbyIdentity.load() } // tried again after a failure

    /** The only [SettingsRepository] to use: another one would overwrite its changes. */
    @Synchronized
    fun settings(context: Context): SettingsRepository {
        if (!::repository.isInitialized) {
            this.context = context.applicationContext
            repository = SettingsRepository(this.context)
            notifications = NearbyNotifications(this.context)
            val own = File(this.context.noBackupFilesDir, "nearby")
            log = TransferLog(File(own, "transfers.json")); folderEntries = FolderEntries(log)
            parts = NearbyParts(File(own, "parts.json"), drop = NearbyStorage(this.context)::drop)
            sends = NearbySends(this.context, NearbyOutbox(File(own, "outbox.json")), parts, kept, desk)
            trust = NearbyTrust(File(this.context.noBackupFilesDir, "nearby"))
            if (trust.accountLost) repository.update { it.copy(setupDone = false) }
            pairer = NearbyPairer({ identity }, trust, { repository.settings.value.who }, ::ownName, { d, t -> dial(d, t) },
                SystemClock::elapsedRealtime, onPause = { notifications.showPause() },
                onUnpaired = { notifications.removePaired(it) }, onPairing = ::onPairing,
                onParted = { id, left -> owner.parted(id, if (left) NearbyParted.LEFT else NearbyParted.THERE) })
            friendStore = NearbyFriends(File(this.context.noBackupFilesDir, "nearby"), { runCatching { identity.id }.getOrDefault("") })
            services = NearbyServices(::ownName, { pairer.user() }, ::dial, trust::find, trust::removed,
                { pairer.admits(it) || repository.settings.value.who == NearbyWho.PAIRED && isFriend(it) },
                visibleNow::value, SystemClock::elapsedRealtime, friend = ::isFriend,
                ensureFast = { link.ensureFast(it) }, current = ::current)
            link = createLinkService(this.context, { services }, { identity }, { listener.port ?: 0 }, ::current, { transfers.value }, { access.value }) { worker.execute { mergeDevices() } }
            services.register(link)
            friendService = NearbyFriendService(friendStore, services, { trust.find(it) != null }, trust::removed, { owner.card() }, ::current, { identity.id }, { qr.codes.take(QrKind.FRIEND, it) })
            services.register(friendService)
            qr = NearbyQrDesk(trust, friendStore, { friendService }, { identity }, ::ownName, { listener.port },
                { mesh.ownIps() }, ::current, { ownTailnetAddress(this.context) }, ::applyAccount) { mesh to net }
            owner = ChatOwner(File(this.context.noBackupFilesDir, "nearby"), { identity.id },
                { trust.user.value ?: ownName() }, trust, friendStore)
            chat = createChat(this.context, services, owner, { trust.find(it)?.name ?: friendStore.find(it)?.name.orEmpty() },
                notifications::showChat, notifications::removeChat, ::forget) { repository.settings.value.who }.also(services::register)
            mail = createMail(services, chat, { identity }, { owner.person() }) { repository.settings.value.who }.also { services.register(it.node) }
            RemoteLinks.target = remoteTarget(this.context, { trust.find(it) != null }, friendStore::find) { (::calls.isInitialized && calls.controls(it)) || (::live.isInitialized && live.controls(it)) }
            can = CanService({ d, svc, args, tag, cb -> if (trust.find(d.id) == null && !isFriend(d.id)) "unpaired" else services.open(d, svc, args, tag, onResult = cb) }, { com.ghostdesk.android.remote.RemoteAccessibilityService.hands() != null }, { (::calls.isInitialized && calls.view.value.screen) || (::live.isInitialized && live.sharing) }, com.ghostdesk.android.data.ApkUpdater.currentAppVersion(this.context)).also(services::register)
            services.register(RemoteLinks)
            walkie = WalkieService(
                services, AndroidWalkieSound(this.context), AndroidWalkieCodec(), { repository.settings.value }, repository::update, ::ownName,
                { deviceList.value }, { trust.find(it) != null || isFriend(it) }, people = chat.forWalkie()
            )
            services.register(walkie)
            voice = ChatVoice(chat, AndroidWalkieSound(this.context), ::AndroidWalkieCodec, walkie.state::value)
            folders = createFolderHost(this.context, services, { trust.find(it) != null || isFriend(it) },
                { if (link.ensureFast(it)) current(it) else null }) { cast }
            folders.look = FolderLook(File(this.context.noBackupFilesDir, "folders/shared-with-me.json")) { device, tag, failed -> services.open(device, FOLDER_SERVICE, tag = tag) { ch, why -> if (ch == null) failed(why) } }
            services.register(folders); LocalFiles.volumes(this.context)
            avAsks = AvAsks(this.context)
            av = AvService(
                { device, args, tag, failed -> services.open(device, AV_SERVICE, args, tag) { ch, _ -> if (ch == null) failed("") } },
                { trust.find(it) != null }, ::isFriend, AndroidAvDevices(this.context),
                { AvForegroundService.start(this.context) })
            services.register(av)
            cast = createCastService(this.context, services, trust::find, friendStore::find, { needs.app }, ::current) { change() }
            extras = NearbyExtras(this.context, services, { trust.find(it) != null }) { needs.app }
            screen = createScreenService(this.context, services, { trust.find(it) != null }, friendStore::find, ::current, notifications::showLooked)
            val stream = { socket: Socket, id: String -> guard.enterReach(id, socket::closeQuietly)?.let { listener.track(socket, it) } ?: socket.close() }
            val reach = createReach(worker, { services }, { identity }, ::ownName, { repository.settings.value.who == NearbyWho.EVERYONE },
                { trust.find(it) != null }, ::isFriend, { needs.browse }, deviceList::value, { mesh.outer() }, stream) { mesh.onReach(it) }
            services.register(reach); nearbyReachDial = reach
            calls = CallHub(this.context, services, chat.forCall(), deviceList::value, { owner.card() }, reach) { ::live.isInitialized && live.sharing }
            live = LiveHub(this.context, services, chat.forCall(), deviceList::value, { owner.card() }, reach, { calls.engine }) { calls.view.value.screen }
            val desk = CallDesk(calls, live).also(services::register); reach.onDatagram = desk::datagram
            net = createNet(File(this.context.noBackupFilesDir, "nearby"), AndroidNetworks(this.context), { identity }, ::ownName, repository, trust, friendStore, deviceList::value, reach, stream, mail,
                { name -> runCatching { this.context.assets.open(name).bufferedReader().use { it.readText() } }.getOrNull() }) { NearbyService.awake(this.context) }
            friendService.servers = ServerCards(net.masters)
            calls.internet = net::online; calls.knock = net::want; live.internet = net::online; live.knock = net::want
            mesh = NearbyMeshCoordinator(
                this.context, worker, { identity }, { listener.port?.takeIf { visibleNow.value } }, ::ownName,
                pairer::user, { repository.settings.value.who == NearbyWho.EVERYONE }, pairer::trusts,
                { trust.devices.value.map { it.id }.toSet() + friendStore.list.value.flatMap { listOf(it.id) + it.card?.devices.orEmpty() } }, deviceList::value,
                { repository.settings.value.lookBehindRouter }, { ReachNative.traceOuter(1_000) }, ::mergeDevices
            )
            discovery = NearbyDiscovery(this.context, worker, mesh::onNetworkChanged, mesh::onNetwork)
            ble = NearbyBle(this.context, worker, guard, { identity }, { trust.account()?.secret }, listener::track, { mergeDevices() })
            friendStore.onChange = { worker.execute(::friendsChanged) }
            val scope = CoroutineScope(SupervisorJob() + worker.asCoroutineDispatcher())
            scope.launch { folders.visit.state.collect(folderEntries::follow) }; sends.restore(); chat.loadFetches()
            scope.launch { repository.settings.collect { change() } }; scope.launch { trust.user.collect { owner.refresh(); change() } }
            scope.launch { trust.devices.collect { owner.refresh(); pruneFriends(); mesh.prune(); mergeDevices() } }
            scope.launch { trust.removedDevices.collect { pruneFriends(); mesh.prune(); mergeDevices() } }
            scope.launch { services.prompts.collect { showPrompts() } }; scope.launch { services.busy.collect { change() } }
            scope.launch { walkie.state.map { (it.channel != null) to (it.channel?.talking == true) }.distinctUntilChanged().collect { change() } }
        }
        return repository
    }

    /* ---- life cycle ---- */

    internal val onScreen: Boolean get() = needs.app // an activity of the app is on screen
    fun appStarted(context: Context) { settings(context); change { it.copy(activities = it.activities + 1) } } // an activity's `onStart`
    /** From the same activity's `onStop`. It counts a little later, so turning the screen ends nothing. */
    fun appStopped() {
        if (::voice.isInitialized) { voice.screen(false); walkie.screen(false) } // stops screen-held PTT while keeping notification reply alive
        change(2_000) { it.copy(activities = maxOf(0, it.activities - 1)) }
    }

    internal fun serviceStarted(context: Context) { settings(context); change { it.copy(service = true) } }
    internal fun serviceStopped() = change { it.copy(service = false) }

    internal fun serviceRefused(context: Context, e: Exception) { // without this the switch would claim something untrue
        AppLog.w(TAG, "Android refused the background service: $e")
        if (needs.app) settings(context).run { if (settings.value.receiveInBackground) update { it.copy(receiveInBackground = false) } }
    }

    private fun change(delayMs: Long = 0, edit: (NearbyNeeds) -> NearbyNeeds = { it }) {
        worker.schedule({
            try {
                needs = edit(needs).copy(
                    settings = repository.settings.value, busy = transfers.value.any { it.running } || services.busy.value || cast.state.value.active,
                    account = trust.user.value != null, walkie = walkie.state.value.channel != null
                )
                walkie.screen(needs.app); voice.screen(needs.app)
                refresh()
                showPrompts()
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
        val everyone = needs.settings.who == NearbyWho.EVERYONE
        discovery.announce(id, if (everyone) ownName() else "Lightsout", port, if (everyone) pairer.user() else "")
        discovery.browse(needs.browse, id)
        mesh.browse(needs.browse, id)
        ble.update(needs)
        net.update(needs.app, needs.browse)
        look()
    }

    private fun stop() {
        visibleNow.value = false
        listener.close(); kept.cancelAll()
        walkie.leave(); pairer.cancel { true }; listener.cancelAll(); services.closeAll(); net.update(false, false)
        discovery.announce("", "", null); discovery.browse(false, ""); mesh.browse(false, ""); ble.stop()
    }

    /** Immediately refreshes mDNS, Tailscale/LAN mesh gossip, and BLE discovery. */
    fun scanNow() = worker.execute { if (::discovery.isInitialized) { discovery.rescan(); mesh.scanNow(); ble.scanBrief(needs) } }

    /** Triggers a 20-second BLE scan while something waits to be sent. */
    fun bleScanBrief() = worker.execute { if (::ble.isInitialized) ble.scanBrief(needs) }
    /** After a permission or the adapter changed. */
    fun refreshBluetooth() = change()
    /** Pauses BLE scanning while the Bluetooth HID controller is connected. */
    fun setBluetoothHidConnected(connected: Boolean) = worker.execute { if (::ble.isInitialized) ble.setHidConnected(connected) }

    /** Pairing or removing a device ends its friendship. */
    private fun pruneFriends() = friendStore.prune { trust.find(it) != null }

    private fun isFriend(id: String) = !trust.removed(id) && friendStore.find(id) != null
    /** After friends or requests changed here or on another own device. Only on the worker. */
    private fun friendsChanged() {
        pruneFriends() // a new pairing may have made a friend an own device
        friendService.servers?.prune(friendStore.list.value)
        owner.changed() // the other own devices learn it
        mergeDevices()
    }

    /** Without the app on screen a request waits in a notification. Only on the worker. */
    private fun showPrompts() {
        // Microphone and camera have their own screen, also while the app is open.
        val (consent, others) = services.prompts.value.partition(::avNeedsConsent)
        avAsks.show(consent, needs.app)
        val waiting = if (needs.app) emptyList() else others
        val ids = waiting.map { it.id }.toSet()
        (notified - ids).forEach(notifications::removeRequest)
        waiting.filter { it.id !in notified }.forEach { notifications.showPrompt(it, trust.user.value) }
        notified = ids
    }

    private fun mergeDevices() {
        val merged = mesh.merge(trust.devices.value, trust.removedDevices.value, pairer::mismatched, link.direct, ble.devices.value)
        deviceList.value = merged; chat.devicesChanged(merged); mail.devicesChanged(merged); look(); sends.wake()
        friendService.flush(); notifications.showRequests(friendStore.asked.value, trust.user.value)
    }

    private fun current(id: String): NearbyDevice? = withDirect(deviceList.value.find { it.id == id }, link.direct, id)

    /** Pairs the devices of the account by themselves, and again shortly while one is left. Only on the worker. */
    private fun look() {
        nextLook?.cancel(false)
        nextLook = null
        if (needs.run && pairer.autoStep(deviceList.value)) {
            nextLook = worker.schedule({ mergeDevices() }, NEARBY_AUTO_CHECK_MS, TimeUnit.MILLISECONDS)
        }
    }

    private fun onPairing(pairing: NearbyPairing) {
        pairingNow.value = pairing
        if (pairing.state == NearbyPairState.PAIRED) {
            notifications.showPaired(pairing)
            worker.execute { owner.allow(pairing.peerId) }
        }
        // Later: the pairer is locked while it reports.
        if (pairing.finished) worker.execute { mergeDevices() }
    }

    private fun ownName(): String = phoneName(context)
    private fun dial(device: NearbyDevice, ticket: NearbyTicket, used: (NearbyRoute) -> Unit = {}): NearbyLink =
        reach(device, { ownTailnetAddress(context) }, identity, ticket, SystemClock::elapsedRealtime, NearbyWaits(), ble::connectBluetooth, used)

    private fun serve(socket: Socket, visit: NearbyGuard.Visit, ticket: NearbyTicket) {
        receiveFiles(
            socket, visit, identity, visibleNow::value, NearbyStorage(context), tracker(from = socket),
            SystemClock::elapsedRealtime, ticket = ticket, name = ::ownName, pairing = pairer, services = services,
            answerIps = mesh::ownIps, answerPeers = mesh::peerHints, join = qr::serveJoin, parts = parts
        )
    }

    /** Sends the files behind [uris] to [device]; [own]: chosen in `My files`. Returns what is wrong when nothing can be started. */
    fun send(context: Context, device: NearbyDevice, uris: List<Uri>, own: Boolean = false): String? {
        settings(context)
        return sends.send(device, uris, own)
    }

    private val desk = SendDesk(::current, { can.resumes(it) }, { tracker(it) }, { change() }, { needs.run }) { device, sources, ticket, events, tid, settle ->
        sendFiles(device, { ownTailnetAddress(context) }, identity, ownName(), sources, ticket, events, SystemClock::elapsedRealtime, user = pairer.user(),
            dialBluetooth = ble::connectBluetooth, ensureFast = link::ensureFast, current = ::current, tid = tid, settle = settle)
    }

    /** Of a transfer or of a service. False when the request has already ended or been answered. */
    fun answer(id: String, accept: Boolean): Boolean {
        if (kept.ticket(id)?.answer(accept) == true) return true
        if (!::services.isInitialized) return false
        val asked = services.prompts.value.find { it.id == id }
        if (!services.answer(id, accept)) return false
        // The other button of a chat request is "Block".
        if (!accept && asked?.service == CHAT_SERVICE) inChat { block(asked.peer.id, asked.peer.name) }
        return true
    }

    /** Runs [action] away from the screen, since it writes files. */
    fun inChat(action: ChatService.() -> Unit): Unit = worker.execute {
        try {
            chat.action()
        } catch (e: Exception) {
            AppLog.e(TAG, "Chat failed: ${e.javaClass.simpleName}")
        }
    }

    /** Closing a socket may block for a moment, and this is called from the screen. */
    fun cancel(id: String): Unit = worker.execute { if (::sends.isInitialized) sends.cancel(id) else kept.ticket(id)?.cancel() }
    /** Takes a finished transfer off the list. */
    fun dismiss(id: String) = kept.dismiss(id)
    /* ---- the account and pairing ---- */

    /** Sets or changes the username and passkey. [done] gets what is wrong, or null, on another thread: this takes a moment. */
    fun setAccount(user: String, passkey: String, done: (String?) -> Unit) {
        nearbyAccountProblem(user, passkey)?.let { return done(it) }
        thread(name = "nearby-account", isDaemon = true) { done(applyAccount(NearbyAccount.make(user, passkey))) }
    }
    /** As [setAccount]. */
    fun removeAccount(done: (String?) -> Unit): Unit =
        thread(name = "nearby-account", isDaemon = true) { done(applyAccount(null)) }.let {}

    /** The owner does not want an account for now, and is not asked again. */
    fun setupLater() = repository.update { it.copy(setupDone = true) }
    /** Ends every pairing with the old account, and tells those that can be reached. Blocks. */
    private fun applyAccount(account: NearbyAccount?): String? {
        val before = trust.devices.value
        val listed = deviceList.value.filter { device -> before.any { it.id == device.id } }
        val old = trust.account()
        if (!pairer.setAccount(account)) return "The account could not be saved."
        // Another account, or none: another person.
        if (old != null && (old.user != account?.user || !old.secret.contentEquals(account.secret))) owner.renew()
        repository.update { it.copy(setupDone = true) }
        accesses.clear()
        before.forEach { notifications.removePaired(it.id) }
        listed.forEach { tellUnpaired(it, { ownTailnetAddress(context) }, identity, left = true) }
        return null
    }

    /** Pairs with a device that was removed or whose pairing is gone. Returns what is wrong when it cannot start. */
    fun pairAgain(device: NearbyDevice): String? = pairer.pairAgain(device)
    /** Removes a paired device, which stays away until [pairAgain]. */
    fun unpair(id: String) = worker.execute {
        if (trust.find(id) == null || !trust.block(id)) return@execute
        notifications.removePaired(id)
        owner.parted(id, NearbyParted.HERE)
        deviceList.value.find { it.id == id }?.let { tellUnpaired(it, { ownTailnetAddress(context) }, identity, left = false) }
    }

    /** Another own device removed it; one that was never paired here stays away too. */
    private fun forget(id: String) = if (trust.find(id) != null) unpair(id) else worker.execute { trust.block(id) }

    /* ---- friends ---- */

    /** Asks [device] to be friends. Returns what is wrong when nothing can be started; [refused] gets, on another thread, why not. */
    fun addFriend(device: NearbyDevice, refused: (String) -> Unit): String? = friendService.ask(device, refused)
    /* Each takes a person id or a device id. */
    fun acceptFriend(key: String): Future<*> = worker.submit { friendService.accept(key) }
    fun refuseFriend(key: String): Future<*> = worker.submit { friendService.refuse(key) }
    fun cancelFriend(key: String): Future<*> = worker.submit { friendService.cancel(key) }
    fun endFriend(key: String): Future<*> = worker.submit { friendService.end(key) }
    fun setFriendRemote(key: String, remote: Boolean): Future<*> = worker.submit { friendStore.setRemote(key, remote) }

    /**
     * Asks to control [device]; [access] tells how it goes, under the returned id. Null when it is no computer or too many
     * requests are waiting.
     */
    fun connect(device: NearbyDevice): String? =
        accesses.start(device, { link.forScreen(it, ::current) }) { asked, ticket -> // the screen needs a fast route
            requestAccess(asked, { ownTailnetAddress(context) }, identity, ownName(), pairer.user(), ticket, SystemClock::elapsedRealtime)
        }

    /** Closing a socket may block for a moment, and this is called from the screen. */
    fun cancelConnect(id: String): Unit = accesses.ticket(id)?.let { worker.execute { it.cancel() } } ?: Unit
    /** Keeps the transfer [id] up to date, or the one that comes in over [from]. */
    private fun tracker(id: String = "", from: Socket? = null) = NearbyTracker(
        id, from, SystemClock::elapsedRealtime,
        heard = { peer, hello -> from?.let { mesh.tailnet.heard(peer, hello, it.inetAddress, it.localAddress); mesh.ingest(peer, hello, it.inetAddress, hello.port) } },
        paired = trust::find, ownUser = { trust.user.value },
        add = { transfer, ticket ->
            kept.add(transfer, ticket).also { if (transfer.incoming && !visibleNow.value) ticket.cancel() }
        },
        edit = kept::edit, active = { change() }, // starts the service, to finish even when the app is left
        end = kept::done
    )
}
