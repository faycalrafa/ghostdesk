package com.ghostdesk.android

import android.app.DownloadManager
import android.content.Intent
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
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
import com.ghostdesk.android.ui.hub.nearbyOf
import com.ghostdesk.android.ui.hub.shownTransfers
import com.ghostdesk.android.ui.logs.LogsScreen
import com.ghostdesk.android.ui.nearby.NearbyRequestDialog
import com.ghostdesk.android.ui.nearby.PairingDialogs
import com.ghostdesk.android.ui.qr.QrScannerScreen
import com.ghostdesk.android.ui.settings.SettingsSheet
import com.ghostdesk.android.ui.share.ShareFlow
import com.ghostdesk.android.ui.share.ShareTarget
import com.ghostdesk.android.ui.viewer.ViewerActivity

private enum class AppRoute {
    HUB,
    QR_SCANNER,
    LOGS
}

@Composable
fun AppNav(
    viewModel: HubViewModel,
    onLaunchViewer: (SavedMachine) -> Unit,
    onSendFiles: (ShareTarget, List<Uri>) -> Unit
) {
    val context = LocalContext.current
    val machines by viewModel.machines.collectAsState()
    val statuses by viewModel.statuses.collectAsState()
    val transferState by TransferStateStore.state.collectAsState()
    val isRefreshing by viewModel.isRefreshing.collectAsState()
    val settings by viewModel.settings.collectAsState()
    val message by viewModel.message.collectAsState()
    val nearbyDevices by viewModel.nearbyDevices.collectAsState()
    val nearbyTransfers by viewModel.nearbyTransfers.collectAsState()
    val ownCode by viewModel.ownCode.collectAsState()
    val share by viewModel.share.collectAsState()
    val allNearby by NearbyHub.devices.collectAsState()
    val pairedDevices by NearbyHub.pairedDevices.collectAsState()
    val hasPasskey by NearbyHub.hasPasskey.collectAsState()
    val pairing by viewModel.pairing.shown.collectAsState()
    val passkeyPrompt by viewModel.pairing.prompt.collectAsState()

    var route by remember { mutableStateOf(AppRoute.HUB) }
    var showAddDialog by remember { mutableStateOf(false) }
    var editingMachine by remember { mutableStateOf<SavedMachine?>(null) }
    var showSettings by rememberSaveable { mutableStateOf(false) }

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

    when (route) {
        AppRoute.HUB -> {
            HubScreen(
                machines = machines,
                statuses = statuses,
                transferState = transferState,
                isRefreshing = isRefreshing,
                message = message,
                onClearMessage = viewModel::clearMessage,
                onConnect = onLaunchViewer,
                onShareFile = { machine ->
                    pickFilesFor(ShareTarget.Computer(machine))
                },
                onPasteClipboard = viewModel::pasteLocalClipboardToMachine,
                onCancelTransfer = { TransferStateStore.cancelRequested.set(true) },
                onScanQr = { route = AppRoute.QR_SCANNER },
                onAddManual = {
                    editingMachine = null
                    showAddDialog = true
                },
                onEdit = { machine ->
                    editingMachine = machine
                    showAddDialog = true
                },
                onDelete = { machine -> viewModel.deleteMachine(machine.id) },
                onRefresh = viewModel::refreshAllStatuses,
                onOpenSettings = { showSettings = true },
                nearbyDevices = nearbyDevices,
                nearbyTransfers = shownTransfers(nearbyTransfers),
                ownCode = ownCode,
                onSendNearby = { device -> pickFilesFor(ShareTarget.Nearby(device)) },
                onPairNearby = { device -> viewModel.pairing.start(device)?.let(viewModel::postMessage) },
                pairable = remember(machines, allNearby) {
                    machines.mapNotNull { machine -> nearbyOf(machine, allNearby)?.takeIf { !it.paired }?.let { machine.id to it } }.toMap()
                },
                onCancelNearby = NearbyHub::cancel,
                onDismissNearby = viewModel::dismissTransfer,
                onOpenDownloads = {
                    runCatching { context.startActivity(Intent(DownloadManager.ACTION_VIEW_DOWNLOADS)) }
                        .onFailure { viewModel.postMessage("No app can show the Downloads folder") }
                }
            )
        }
        AppRoute.QR_SCANNER -> {
            QrScannerScreen(
                onBack = { route = AppRoute.HUB },
                onManualEntry = {
                    route = AppRoute.HUB
                    editingMachine = null
                    showAddDialog = true
                },
                onQrDecoded = { payload ->
                    route = AppRoute.HUB
                    viewModel.handleQrPayload(payload) { saved ->
                        onLaunchViewer(saved)
                    }
                }
            )
        }
        AppRoute.LOGS -> {
            LogsScreen(onBack = { route = AppRoute.HUB })
        }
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
                        onLaunchViewer(saved)
                    }
                }
            }
        )
    }

    if (showSettings) {
        SettingsSheet(
            settings = settings,
            onUpdate = viewModel::updateSettings,
            hasPasskey = hasPasskey,
            onSetPasskey = viewModel.pairing::askOwnPasskey,
            onRemovePasskey = viewModel.pairing::removePasskey,
            pairedDevices = pairedDevices,
            onUnpair = NearbyHub::unpair,
            onOpenLogs = {
                showSettings = false
                route = AppRoute.LOGS
            },
            onDismiss = { showSettings = false }
        )
    }

    share?.let { waiting ->
        ShareFlow(
            share = waiting,
            machines = machines,
            devices = nearbyDevices,
            onSelect = { target ->
                viewModel.share.value = null
                if (waiting.uris.isNotEmpty()) onSendFiles(target, waiting.uris)
                else if (target is ShareTarget.Computer) viewModel.sendText(target.machine, waiting.text.orEmpty())
            },
            onDismiss = { viewModel.share.value = null },
            onMessage = viewModel::postMessage
        )
    }

    // Last, so these lie above everything else, but only one at a time: the others wait. The oldest request comes first.
    val request = nearbyTransfers.lastOrNull { it.incoming && it.state == null }
    PairingDialogs(viewModel.pairing, hasPasskey, free = request == null && share == null && !showAddDialog)
    if (request != null && pairing == null && passkeyPrompt == null) {
        NearbyRequestDialog(request, onAnswer = { NearbyHub.answer(request.id, it) })
    }
}

fun launchViewerActivity(
    context: android.content.Context,
    viewModel: HubViewModel,
    machine: SavedMachine
) {
    val s = viewModel.settings.value
    viewModel.machineRepo.markConnected(machine.id)
    val intent = ViewerActivity.createIntent(
        context = context,
        machine = machine,
        keepAwake = s.keepScreenAwake,
        autoSyncClipboard = s.autoSyncClipboard,
        themeMode = s.themeMode
    )
    context.startActivity(intent)
}
