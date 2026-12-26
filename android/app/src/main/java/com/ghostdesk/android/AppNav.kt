package com.ghostdesk.android

import android.app.DownloadManager
import android.content.Intent
import android.net.Uri
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.TransferStateStore
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.ui.hub.AddEditMachineDialog
import com.ghostdesk.android.ui.hub.HubScreen
import com.ghostdesk.android.ui.hub.HubViewModel
import com.ghostdesk.android.ui.account.AccountScreen
import com.ghostdesk.android.ui.cast.CastBar
import com.ghostdesk.android.ui.hub.HubActions
import com.ghostdesk.android.ui.hub.HubItem
import com.ghostdesk.android.ui.hub.HubPurpose
import com.ghostdesk.android.ui.hub.StrangerSheet
import com.ghostdesk.android.ui.hub.shownTransfers
import com.ghostdesk.android.ui.logs.LogsScreen
import com.ghostdesk.android.ui.nearby.FindWithoutNetwork
import com.ghostdesk.android.ui.nearby.LinkBanner
import com.ghostdesk.android.ui.nearby.NearbyRequestDialog
import com.ghostdesk.android.ui.nearby.PromptDialog
import com.ghostdesk.android.ui.settings.SettingsSheet
import com.ghostdesk.android.ui.share.ShareFlow
import com.ghostdesk.android.ui.share.ShareTarget
import com.ghostdesk.android.ui.tv.TvHome
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.viewer.ViewerActivity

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
    val share by viewModel.share.collectAsState()
    val pairedDevices by NearbyHub.pairedDevices.collectAsState()
    val prompts by NearbyHub.services.prompts.collectAsState()

    val stack = rememberRouteStack()
    val chats by NearbyHub.chat.threads.collectAsState()
    val walkie by NearbyHub.walkie.state.collectAsState()
    fun back() {
        if (stack.size > 1) stack.removeAt(stack.lastIndex)
    }
    BackHandler(enabled = stack.size > 1) { back() }
    var showAddDialog by remember { mutableStateOf(false) }
    var editingMachine by remember { mutableStateOf<SavedMachine?>(null) }
    var showSettings by rememberSaveable { mutableStateOf(false) }
    val changingAccount by viewModel.changingAccount.collectAsState()
    var strangerKey by rememberSaveable { mutableStateOf<String?>(null) }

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
                    device != null -> strangerKey = item.key
                    else -> absent()
                }
            },
            onSendFiles = sendFiles,
            onPaste = when {
                !item.computer -> null
                item.own && device != null -> {
                    { viewModel.connect.start(item, HubPurpose.Paste) }
                }
                machine != null -> {
                    { viewModel.pasteLocalClipboardToMachine(machine) }
                }
                else -> null
            },
            onPairAgain = device?.takeIf { item.removed }?.let { { NearbyHub.pairAgain(it)?.let(viewModel::postMessage) } },
            onEdit = machine?.let {
                {
                    editingMachine = it
                    showAddDialog = true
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
            onChat = item.takeIf { it.key.startsWith("d:") && !it.removed }?.let {
                { stack.add(AppRoute.Feature(FeatureRoutes.CHAT, it.key.removePrefix("d:"))) }
            }
        )
    }

    LaunchedEffect(grant) {
        val granted = grant ?: return@LaunchedEffect
        viewModel.connect.taken()
        if (granted.purpose == HubPurpose.View) {
            strangerKey = null
            launchViewerActivity(context, viewModel, granted.machine, granted.trusted)
        } else {
            viewModel.useGrant(granted)
        }
    }

    if (!settings.setupDone || changingAccount) {
        AccountScreen(
            current = account,
            changing = changingAccount,
            busy = accountBusy,
            error = accountError,
            onSave = viewModel::saveAccount,
            onLater = {
                viewModel.clearAccountError()
                if (changingAccount) viewModel.changingAccount.value = false else NearbyHub.setupLater()
            }
        )
    } else when (val route = stack.last()) {
        AppRoute.Hub -> if (tv) {
            TvHome(
                groups = groups,
                actionsFor = ::itemActions,
                shown = castShown,
                onOpenWalkie = { stack.add(AppRoute.Feature(FeatureRoutes.WALKIE)) },
                onOpenShares = { stack.add(AppRoute.Feature(FeatureRoutes.SHARES)) },
                onOpenChats = { stack.add(AppRoute.Feature(FeatureRoutes.CHATS)) },
                onOpenSettings = { showSettings = true },
                focus = tvFocus,
                onFocus = { tvFocus = it },
                message = message,
                onClearMessage = viewModel::clearMessage
            )
        } else {
            HubScreen(
                groups = groups,
                statuses = statuses,
                transferState = transferState,
                isRefreshing = isRefreshing,
                message = message,
                onClearMessage = viewModel::clearMessage,
                waiting = (pending.map { it.key } + groups.flatMap { it.items }
                    .filter { opening != null && it.machine?.id == opening }.map { it.key }).toSet(),
                actionsFor = ::itemActions,
                onCancelTransfer = { TransferStateStore.cancelRequested.set(true) },
                onAddByLink = {
                    editingMachine = null
                    showAddDialog = true
                },
                onRefresh = viewModel::refreshAllStatuses,
                onOpenSettings = { showSettings = true },
                nearbyTransfers = shownTransfers(nearbyTransfers),
                ownCode = ownCode,
                onCancelNearby = NearbyHub::cancel,
                onDismissNearby = viewModel::dismissTransfer,
                onOpenDownloads = {
                    runCatching { context.startActivity(Intent(DownloadManager.ACTION_VIEW_DOWNLOADS)) }
                        .onFailure { viewModel.postMessage("No app can show the Downloads folder") }
                },
                unreadChats = chats.filterNot { it.blocked }.sumOf { it.unread },
                onOpenChats = { stack.add(AppRoute.Feature(FeatureRoutes.CHATS)) },
                onOpenBluetooth = { stack.add(AppRoute.Feature(FeatureRoutes.REMOTE)) },
                walkie = walkie,
                onOpenWalkie = { stack.add(AppRoute.Feature(FeatureRoutes.WALKIE)) },
                onScanWalkie = NearbyHub.walkie::scan,
                findNearby = { FindWithoutNetwork(settings.bluetoothWithoutNetwork, viewModel::updateSettings) },
                castBar = { CastBar { stack.add(AppRoute.Feature(FeatureRoutes.CAST)) } }
            )
        }
        AppRoute.Logs -> {
            LogsScreen(onBack = ::back)
        }
        is AppRoute.Feature -> FeatureRoute(route, stack, ::back)
    }

    if (showAddDialog) {
        val currentEdit = editingMachine
        AddEditMachineDialog(
            initial = currentEdit,
            onDismiss = {
                showAddDialog = false
                editingMachine = null
            },
            onSave = { url, name, token ->
                showAddDialog = false
                editingMachine = null
                viewModel.saveFromInput(
                    rawUrl = url,
                    customName = name,
                    token = token,
                    existingId = currentEdit?.id
                ) { saved ->
                    if (currentEdit == null) {
                        viewModel.open(saved, onLaunchViewer)
                    }
                }
            }
        )
    }

    if (showSettings) {
        SettingsSheet(
            settings = settings,
            onUpdate = viewModel::updateSettings,
            pairedDevices = pairedDevices,
            account = account,
            onChangeAccount = {
                showSettings = false
                viewModel.clearAccountError()
                viewModel.changingAccount.value = true
            },
            onRemoveAccount = viewModel::removeAccount,
            onUnpair = NearbyHub::unpair,
            onOpenLogs = {
                showSettings = false
                stack.add(AppRoute.Logs)
            },
            onDismiss = { showSettings = false },
            onOpenShares = {
                showSettings = false
                stack.add(AppRoute.Feature(FeatureRoutes.SHARES))
            }
        )
    }

    groups.flatMap { it.items }.find { it.key == strangerKey }?.let { item ->
        StrangerSheet(
            item = item,
            waiting = pending.any { it.key == item.key },
            onSendFiles = {
                strangerKey = null
                item.device?.let { pickFilesFor(ShareTarget.Nearby(it)) }
            },
            onAsk = { viewModel.connect.start(item, HubPurpose.View) },
            onCancel = { viewModel.connect.cancel(item.key) },
            onDismiss = {
                strangerKey = null
                viewModel.connect.cancel(item.key)
            },
            onAddFriend = addFriendOf(item)?.let { add -> { strangerKey = null; add() } }
        )
    }

    // Sharing from a TV is not offered.
    share?.takeUnless { tv }?.let { waiting ->
        ShareFlow(
            share = waiting,
            groups = groups,
            onSelect = { target ->
                viewModel.share.value = null
                if (waiting.uris.isNotEmpty()) onSendFiles(target, waiting.uris)
                else viewModel.sendText(target, waiting.text.orEmpty())
            },
            onDismiss = { viewModel.share.value = null },
            onMessage = viewModel::postMessage
        )
    }

    val devices by NearbyHub.devices.collectAsState()
    LinkBanner(devices)

    // Last, so these lie above everything else, but only one at a time: the others wait. The oldest request comes first.
    val request = nearbyTransfers.lastOrNull { it.incoming && it.state == null }
    if (request != null) {
        NearbyRequestDialog(request, onAnswer = { NearbyHub.answer(request.id, it) })
    } else {
        prompts.firstOrNull()?.let { prompt ->
            PromptDialog(prompt, account, onAnswer = { NearbyHub.answer(prompt.id, it) })
        }
    }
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
