package com.ghostdesk.android

import android.app.DownloadManager
import android.content.Intent
import android.net.Uri
import android.widget.Toast
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.statusBars
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.TransferStateStore
import com.ghostdesk.android.nearby.BleStatus
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.reach.relayLimitNotice
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.account.AccountScreen
import com.ghostdesk.android.ui.call.CallBar
import com.ghostdesk.android.ui.call.RingDialog
import com.ghostdesk.android.ui.call.RingScreen
import com.ghostdesk.android.ui.call.ShareAsk
import com.ghostdesk.android.ui.call.askThen
import com.ghostdesk.android.ui.call.callTime
import com.ghostdesk.android.ui.cast.CastBar
import com.ghostdesk.android.ui.chat.ChatListScreen
import com.ghostdesk.android.ui.chat.LocalAsk
import com.ghostdesk.android.ui.folders.FoldersTab
import com.ghostdesk.android.ui.hub.FindPersonSheet
import com.ghostdesk.android.ui.hub.HubActions
import com.ghostdesk.android.ui.hub.HubItem
import com.ghostdesk.android.ui.hub.HubPerson
import com.ghostdesk.android.ui.hub.HubPurpose
import com.ghostdesk.android.ui.hub.HubScreen
import com.ghostdesk.android.ui.hub.HubViewModel
import com.ghostdesk.android.ui.hub.PersonActions
import com.ghostdesk.android.ui.hub.pasteToOwn
import com.ghostdesk.android.ui.hub.shownTransfers
import com.ghostdesk.android.ui.live.LiveAsk
import com.ghostdesk.android.ui.live.LiveBar
import com.ghostdesk.android.ui.logs.LogsScreen
import com.ghostdesk.android.ui.nearby.FindWithoutNetwork
import com.ghostdesk.android.ui.nearby.rememberBluetoothSetup
import com.ghostdesk.android.ui.qr.QrLinkQuestion
import com.ghostdesk.android.ui.qr.pastedCode
import com.ghostdesk.android.ui.settings.ServerLinkQuestion
import com.ghostdesk.android.ui.settings.SettingsPage
import com.ghostdesk.android.ui.settings.SettingsPageScreen
import com.ghostdesk.android.ui.settings.SettingsTab
import com.ghostdesk.android.ui.share.PendingShare
import com.ghostdesk.android.ui.share.ShareTarget
import com.ghostdesk.android.ui.shell.MainShell
import com.ghostdesk.android.ui.tv.TvHome
import com.ghostdesk.android.ui.viewer.ViewerActivity
import com.ghostdesk.android.ui.walkie.WalkieScreen

@Composable
fun AppNav(
    viewModel: HubViewModel,
    onLaunchViewer: (SavedMachine) -> Unit,
    onSendFiles: (ShareTarget, List<Uri>) -> Unit
) {
    val context = LocalContext.current
    val tv = LocalTv.current
    var tvFocus by rememberSaveable { mutableStateOf<String?>(null) }
    val castShown by NearbyHub.cast.shown.collectAsState()
    val statuses by viewModel.statuses.collectAsState()
    val transferState by TransferStateStore.state.collectAsState()
    val isRefreshing by viewModel.isRefreshing.collectAsState()
    val settings by viewModel.settings.collectAsState()
    val message by viewModel.message.collectAsState()
    val groups by viewModel.groups.collectAsState()
    val pending by viewModel.connect.pending.collectAsState()
    val grant by viewModel.connect.grant.collectAsState()
    val opening by viewModel.opening.collectAsState()
    val account by NearbyHub.account.collectAsState()
    val accountBusy by viewModel.accountBusy.collectAsState()
    val accountError by viewModel.accountError.collectAsState()
    val nearbyTransfers by viewModel.nearbyTransfers.collectAsState()
    val ownCode by viewModel.ownCode.collectAsState()

    val paired by NearbyHub.pairedDevices.collectAsState()
    val relayLimit by NearbyHub.net.relayLimit.collectAsState()
    val stack = rememberRouteStack()
    val chats by NearbyHub.chat.threads.collectAsState()
    val walkie by NearbyHub.walkie.state.collectAsState()
    fun back() {
        if (stack.size > 1) stack.removeAt(stack.lastIndex)
    }
    BackHandler(enabled = stack.size > 1) { back() }
    val open = rememberOpenDialogs()
    val changingAccount by viewModel.changingAccount.collectAsState()

    val filePickerLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenMultipleDocuments()
    ) { uris ->
        val target = viewModel.pickTarget
        viewModel.pickTarget = null
        if (uris.isNotEmpty()) {
            if (target != null) onSendFiles(target, uris)
            else viewModel.postMessage("Android closed the app meanwhile. Choose the device again.")
        }
    }
    fun pickFilesFor(target: ShareTarget) {
        viewModel.pickTarget = target
        filePickerLauncher.launch(arrayOf("*/*"))
    }

    fun addFriendOf(item: HubItem): (() -> Unit)? =
        item.device?.takeIf { !item.own && !item.friend && !item.removed }?.let { device ->
            {
                val problem = NearbyHub.addFriend(device, viewModel::postMessage)
                viewModel.postMessage(problem ?: "Asked ${item.name} to be friends")
            }
        }

    // One's own devices are nobody to write to; a device leads to its person's chat.
    fun chatOf(item: HubItem): (() -> Unit)? = item.takeIf { it.key.startsWith("d:") && !it.removed && !it.own }?.let {
        {
            val id = it.key.removePrefix("d:")
            stack.showChat(chats.find { thread -> id in thread.ids || id in thread.devices }?.id ?: id)
        }
    }

    // Without the microphone the call opens muted, and says so.
    val calling = askThen()

    fun personActions(person: HubPerson): PersonActions {
        val near = person.items.firstOrNull { it.device != null }
        val devices = person.items.map { it.key.removePrefix("d:") }
        return PersonActions(
            onStranger = { open.stranger = (near ?: person.items.firstOrNull())?.key },
            onAdd = near?.let(::addFriendOf),
            onAccept = { NearbyHub.acceptFriend(person.key) },
            onRefuse = { NearbyHub.refuseFriend(person.key) },
            onTakeBack = { NearbyHub.cancelFriend(person.key) },
            onChat = {
                val own = chats.find { it.id == person.key }
                    ?: chats.find { thread -> (devices + person.key).any { it in thread.ids || it in thread.devices } }
                stack.showChat(own?.id ?: (near ?: person.items.first()).key.removePrefix("d:"))
            },
            onCall = { calling { NearbyHub.calls.call(person.key, viewModel::postMessage) } },
            onControl = { NearbyHub.setFriendRemote(person.key, it) },
            onEnd = { NearbyHub.endFriend(person.key) }
        )
    }

    fun itemActions(item: HubItem): HubActions {
        val device = item.device
        val machine = item.machine
        val name = item.name
        val sendFiles: (() -> Unit)? = (device?.let(ShareTarget::Nearby) ?: machine?.let(ShareTarget::Computer))
            ?.let { target -> { pickFilesFor(target) } }
        fun absent() = viewModel.postMessage("$name is not nearby")
        return HubActions(
            onOpen = {
                when {
                    opening != null && machine?.id == opening -> Unit
                    !item.computer -> sendFiles?.invoke() ?: absent()
                    item.own && device != null -> viewModel.connect.start(item, HubPurpose.View)
                    machine != null -> viewModel.open(machine, onLaunchViewer)
                    device != null -> open.stranger = item.key
                    else -> absent()
                }
            },
            // Kept for a device that is away, where it is dimmed and says why.
            onSendFiles = sendFiles ?: item.takeIf { it.own || it.friend }?.let { { absent() } },
            onPaste = when {
                item.own && device != null -> {
                    val older: (() -> Unit)? = if (item.computer) ({ viewModel.connect.start(item, HubPurpose.Paste) }) else null
                    { pasteToOwn(context, device, name, viewModel::postMessage, older) }
                }
                item.computer && machine != null -> {
                    { viewModel.pasteLocalClipboardToMachine(machine) }
                }
                else -> null
            },
            onPairAgain = device?.takeIf { item.removed }?.let { { NearbyHub.pairAgain(it)?.let(viewModel::postMessage) } },
            onEdit = machine?.let {
                {
                    open.editing = it
                    open.adding = true
                }
            },
            onRemove = machine?.let { { viewModel.deleteMachine(it.id) } },
            onAddFriend = addFriendOf(item),
            onEndFriend = item.takeIf { it.friend }?.let { { NearbyHub.endFriend(it.key.removePrefix("d:")) } },
            onRemote = item.takeIf { (it.own || it.friend) && it.key.startsWith("d:") && !it.removed }?.let {
                { stack.add(AppRoute.Feature(FeatureRoutes.REMOTE, it.key.removePrefix("d:"))) }
            },
            onFolders = item.takeIf { (it.own || it.friend) && it.key.startsWith("d:") && !it.removed }?.let {
                { stack.add(AppRoute.Feature(FeatureRoutes.FOLDERS, it.key.removePrefix("d:"))) }
            },
            onSound = item.takeIf { (it.own || it.friend) && it.key.startsWith("d:") && !it.removed }?.let {
                { stack.add(AppRoute.Feature(FeatureRoutes.AV, it.key.removePrefix("d:"))) }
            },
            onCast = item.takeIf { (it.own || it.friend) && it.key.startsWith("d:") && !it.removed }?.let {
                { stack.add(AppRoute.Feature(FeatureRoutes.CAST, it.key.removePrefix("d:"))) }
            },
            onLive = item.takeIf { (it.own || it.friend) && it.key.startsWith("d:") && !it.removed }?.let {
                { NearbyHub.live.look(it.key.removePrefix("d:"), "view", viewModel::postMessage) }
            },
            onLiveControl = item.takeIf { (it.own || it.friend) && !it.computer && it.key.startsWith("d:") && !it.removed }?.let {
                { NearbyHub.live.look(it.key.removePrefix("d:"), "control", viewModel::postMessage) }
            },
            onScreen = item.takeIf { (it.own || it.friend) && it.key.startsWith("d:") && !it.removed }?.let {
                { stack.add(AppRoute.Feature(FeatureRoutes.SCREEN, it.key.removePrefix("d:"))) }
            },
            onChat = chatOf(item),
            onConnection = item.takeIf { it.key.startsWith("d:") }?.let {
                { stack.add(AppRoute.Feature(FeatureRoutes.CONNECTION, it.key.removePrefix("d:"))) }
            },
            onCopyUrl = when {
                !item.computer || item.removed -> null
                device != null && (item.own || machine == null) -> { { viewModel.connect.start(item, HubPurpose.CopyUrl) } }
                machine != null -> { { viewModel.open(machine, viewModel::copyRemoteUrl) } }
                else -> null
            }
        )
    }

    /** A request made from a chat: the same ones as on the device's card. */
    fun ask(device: String, what: String) {
        val id = device
        when (what) {
            "control" -> groups.flatMap { it.items }.find { it.device?.id == id }?.let {
                if (!it.computer) NearbyHub.live.look(id, "control", viewModel::postMessage)
                else {
                    viewModel.connect.start(it, HubPurpose.View)
                    viewModel.postMessage("Asking ${it.name} for control")
                }
            }
            "screen" -> NearbyHub.live.look(id, "view", viewModel::postMessage)
            "folders" -> stack.add(AppRoute.Feature(FeatureRoutes.FOLDERS, id))
        }
    }
    // The device cards show what is said; a chat has no line for it.
    val inChat = when (val top = stack.last()) {
        is AppRoute.Feature -> top.route == FeatureRoutes.CHAT || top.route == FeatureRoutes.CHATS
        is AppRoute.Main -> top.tab == MainTab.CHATS
        else -> false
    }
    LaunchedEffect(message, inChat) {
        val said = message
        if (!inChat || said == null) return@LaunchedEffect
        Toast.makeText(context, said, Toast.LENGTH_LONG).show()
        viewModel.clearMessage()
    }

    LaunchedEffect(grant) {
        val granted = grant ?: return@LaunchedEffect
        viewModel.connect.taken()
        if (granted.purpose == HubPurpose.View) {
            open.stranger = null
            launchViewerActivity(context, viewModel, granted.machine, granted.trusted)
        } else {
            viewModel.useGrant(granted)
        }
    }

    val scanQr = { stack.add(AppRoute.Feature(FeatureRoutes.QR_SCAN)) }
    val showQr = { stack.add(AppRoute.Feature(FeatureRoutes.QR_SHOW)) }
    val shareLink = { stack.add(AppRoute.Feature(FeatureRoutes.LINK)) }
    // A call or live screen that begins shows its page; Back leaves it open behind its bar.
    val call by NearbyHub.calls.state.collectAsState()
    val callRoute = AppRoute.Feature(FeatureRoutes.CALL)
    LaunchedEffect(call.live) {
        if (!call.live) stack.removeAll { it == callRoute }
        else if (stack.lastOrNull() != callRoute) stack.add(callRoute)
    }
    val live by NearbyHub.live.state.collectAsState()
    val liveView by NearbyHub.live.view.collectAsState()
    val liveRoute = AppRoute.Feature(FeatureRoutes.LIVE)
    val liveViewing = live.live && !live.incoming
    LaunchedEffect(liveViewing) {
        if (!liveViewing) stack.removeAll { it == liveRoute }
        else if (stack.lastOrNull() != liveRoute) stack.add(liveRoute)
    }
    val callBar = call.live && stack.lastOrNull() != callRoute
    val liveBar = live.live && (live.incoming || stack.lastOrNull() != liveRoute)
    val bar = callBar || liveBar
    val answering = askThen()
    fun answer() = answering { NearbyHub.calls.answer() }
    Column {
        if (callBar) CallBar(nearbyPlain(call.name), callTime(call)) { stack.add(callRoute) }
        if (liveBar) LiveBar(
            nearbyPlain(live.name), shown = live.incoming, top = !callBar,
            onBack = { stack.add(liveRoute) }, onStop = NearbyHub.live::hangUp
        )
        Box(if (bar) Modifier.weight(1f).consumeWindowInsets(WindowInsets.statusBars) else Modifier.weight(1f)) {
            // The first start may scan instead of typing.
            val scanning = (stack.last() as? AppRoute.Feature)?.route == FeatureRoutes.QR_SCAN
            if ((!settings.setupDone || changingAccount) && !scanning) {
                AccountScreen(
                    current = account,
                    changing = changingAccount,
                    busy = accountBusy,
                    error = accountError,
                    onSave = viewModel::saveAccount,
                    onLater = {
                        viewModel.clearAccountError()
                        if (changingAccount) viewModel.changingAccount.value = false else NearbyHub.setupLater()
                    },
                    onScan = if (changingAccount || tv) null else ({ scanQr(); Unit })
                )
            } else when (val route = stack.last()) {
                is AppRoute.Main -> if (tv && route.tab == MainTab.SETTINGS) {
                    BackHandler { stack.show(MainTab.DEVICES) }
                    SettingsTab(settings, account, paired.size, { stack.show(MainTab.DEVICES) }, onShowQr = { showQr() }) {
                        stack.add(AppRoute.Settings(it))
                    }
                } else if (tv) {
                    TvHome(
                        groups = groups,
                        actionsFor = ::itemActions,
                        shown = castShown,
                        onOpenWalkie = { stack.add(AppRoute.Feature(FeatureRoutes.WALKIE)) },
                        onOpenShares = { stack.add(AppRoute.Feature(FeatureRoutes.SHARES)) },
                        onOpenChats = { stack.add(AppRoute.Feature(FeatureRoutes.CHATS)) },
                        onOpenSettings = { stack.show(MainTab.SETTINGS) },
                        focus = tvFocus,
                        onFocus = { tvFocus = it },
                        message = message,
                        onClearMessage = viewModel::clearMessage
                    )
                } else {
                    val bleSetup = rememberBluetoothSetup(viewModel::updateSettings)
                    val scanNearby: () -> Unit = {
                        NearbyHub.scanNow()
                        viewModel.refreshAllStatuses()
                        viewModel.postMessage("Scanning for nearby devices…")
                        val bleState = NearbyHub.bleStatus.value
                        if (bleState == BleStatus.NO_PERMISSION || bleState == BleStatus.OFF) bleSetup()
                    }
                    MainShell(
                        route.tab, unread = chats.filterNot { it.blocked }.sumOf { it.unread }, onTab = stack::show,
                        onAir = walkie.channel != null
                    ) {
                        when (route.tab) {
                            MainTab.CHATS -> CompositionLocalProvider(LocalAsk provides ::ask) {
                                ChatListScreen(
                                    null, onOpen = { stack.showChat(it) }, onChannels = { stack.add(AppRoute.Feature(FeatureRoutes.WALKIE)) },
                                    onPhoto = { stack.add(AppRoute.Feature(FeatureRoutes.PHOTO, it)) },
                                    onNotify = { stack.add(AppRoute.Settings(SettingsPage.NOTIFY)) }
                                )
                            }
                            MainTab.FOLDERS -> FoldersTab({ viewModel.share.value = PendingShare(it, own = true) }) { stack.add(AppRoute.Feature(FeatureRoutes.FOLDERS, it)) }
                            MainTab.SETTINGS -> SettingsTab(settings, account, paired.size) { stack.add(AppRoute.Settings(it)) }
                            MainTab.DEVICES -> HubScreen(
                                groups = groups,
                                statuses = statuses,
                                transferState = transferState,
                                isRefreshing = isRefreshing,
                                message = message,
                                onClearMessage = viewModel::clearMessage,
                                waiting = (pending.map { it.key } + groups.flatMap { it.items }
                                    .filter { opening != null && it.machine?.id == opening }.map { it.key }).toSet(),
                                actionsFor = ::itemActions,
                                personActionsFor = ::personActions,
                                onCancelTransfer = { TransferStateStore.cancelRequested.set(true) },
                                onAddByLink = {
                                    open.editing = null
                                    open.adding = true
                                },
                                onScanQr = { scanQr() },
                                onShowQr = { showQr() },
                                onShareLink = { shareLink() },
                                onPasteCode = {
                                    val code = pastedCode(context) // read now: only the app in front may
                                    if (code == null) viewModel.postMessage("There is no Lightsout code in the clipboard.")
                                    else {
                                        NearbyHub.qr.pasted = code
                                        scanQr()
                                    }
                                },
                                onAddByUsername = viewModel.finder::show,
                                onRefresh = viewModel::refreshAllStatuses,
                                nearbyTransfers = shownTransfers(nearbyTransfers),
                                ownCode = ownCode,
                                onCancelNearby = NearbyHub::cancel,
                                onDismissNearby = viewModel::dismissTransfer,
                                onOpenDownloads = {
                                    runCatching { context.startActivity(Intent(DownloadManager.ACTION_VIEW_DOWNLOADS)) }
                                        .onFailure { viewModel.postMessage("No app can show the Downloads folder") }
                                },
                                onOpenTransfers = { stack.add(AppRoute.Feature(FeatureRoutes.TRANSFERS)) },
                                onOpenBluetooth = { stack.add(AppRoute.Feature(FeatureRoutes.REMOTE)) },
                                onScanNearby = scanNearby,
                                walkie = walkie,
                                onScanWalkie = NearbyHub.walkie::scan,
                                findNearby = {
                                    FindWithoutNetwork(
                                        settings.bluetoothWithoutNetwork,
                                        viewModel::updateSettings,
                                        hasDevices = groups.any { g -> g.items.any { it.device != null } }
                                    )
                                },
                                castBar = { CastBar { stack.add(AppRoute.Feature(FeatureRoutes.CAST)) } },
                                relayNotice = relayLimitNotice(relayLimit.what)
                            )
                        }
                    }
                }
                is AppRoute.Settings -> SettingsPageScreen(
                    route.page, viewModel, ::back, { shareLink() }, { stack.add(AppRoute.Logs) },
                    onOpenServers = { stack.add(AppRoute.Settings(SettingsPage.SERVERS)) },
                    onScanQr = { scanQr() }
                )
                AppRoute.Logs -> {
                    LogsScreen(onBack = ::back)
                }
                is AppRoute.Feature -> CompositionLocalProvider(LocalAsk provides ::ask) {
                    FeatureRoute(route, stack, ::back, viewModel::postMessage) {
                        viewModel.clearAccountError()
                        viewModel.changingAccount.value = true
                    }
                }
            }
        }
    }
    if (call.ask.isNotEmpty()) ShareAsk()
    if (live.ask.isNotEmpty() || live.friendLook) LiveAsk()
    if (call.phase == CallPhase.RINGING_IN) {
        val name = nearbyPlain(call.name)
        if (tv) RingDialog(name, ::answer, NearbyHub.calls::hangUp) else {
            BackHandler {} // answered or declined, not left
            RingScreen(name, ::answer, NearbyHub.calls::hangUp, call.contact)
        }
    }

    QrLinkQuestion { said ->
        viewModel.postMessage(said)
    }

    ServerLinkQuestion(
        onAdd = { link -> NearbyHub.net.masters.serverAdd(link) },
        onDone = viewModel::postMessage
    )

    FindPersonSheet(viewModel.finder, settings.internet, account != null, viewModel::updateSettings, viewModel::postMessage)

    AppDialogs(viewModel, open, groups, ::pickFilesFor, ::addFriendOf, ::chatOf, onLaunchViewer, onSendFiles)
}

fun launchViewerActivity(
    context: android.content.Context,
    viewModel: HubViewModel,
    machine: SavedMachine,
    /** False for another person's computer. Its granted address is never saved. */
    trusted: Boolean = true
) {
    val s = viewModel.settings.value
    if (machine.id.isNotEmpty()) viewModel.machineRepo.markConnected(machine.id)
    val intent = ViewerActivity.createIntent(
        context = context,
        machine = machine,
        keepAwake = s.keepScreenAwake,
        autoSyncClipboard = s.autoSyncClipboard,
        themeMode = s.themeMode,
        trusted = trusted
    )
    context.startActivity(intent)
}
