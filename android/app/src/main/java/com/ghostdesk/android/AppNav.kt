package com.ghostdesk.android

import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.core.content.ContextCompat
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.FileTransferService
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.TransferStateStore
import com.ghostdesk.android.ui.hub.AddEditMachineDialog
import com.ghostdesk.android.ui.hub.HubScreen
import com.ghostdesk.android.ui.hub.HubViewModel
import com.ghostdesk.android.ui.logs.LogsScreen
import com.ghostdesk.android.ui.qr.QrScannerScreen
import com.ghostdesk.android.ui.settings.SettingsSheet
import com.ghostdesk.android.ui.viewer.ViewerActivity

private enum class AppRoute {
    HUB,
    QR_SCANNER,
    LOGS
}

@Composable
fun AppNav(
    viewModel: HubViewModel,
    onLaunchViewer: (SavedMachine) -> Unit
) {
    val context = LocalContext.current
    val machines by viewModel.machines.collectAsState()
    val statuses by viewModel.statuses.collectAsState()
    val transferState by TransferStateStore.state.collectAsState()
    val isRefreshing by viewModel.isRefreshing.collectAsState()
    val settings by viewModel.settings.collectAsState()
    val message by viewModel.message.collectAsState()

    var route by remember { mutableStateOf(AppRoute.HUB) }
    var showAddDialog by remember { mutableStateOf(false) }
    var editingMachine by remember { mutableStateOf<SavedMachine?>(null) }
    var showSettings by remember { mutableStateOf(false) }
    var pendingShareMachine by remember { mutableStateOf<SavedMachine?>(null) }

    val notifPermLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestPermission()
    ) { granted ->
        AppLog.i("Perms", "POST_NOTIFICATIONS granted=$granted")
    }

    val filePickerLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.OpenMultipleDocuments()
    ) { uris ->
        val target = pendingShareMachine
        pendingShareMachine = null
        if (target != null && uris.isNotEmpty()) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
                ContextCompat.checkSelfPermission(context, Manifest.permission.POST_NOTIFICATIONS) !=
                PackageManager.PERMISSION_GRANTED
            ) {
                notifPermLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
            }
            AppLog.i("Transfer", "Starting upload of ${uris.size} file(s) to ${target.name}")
            FileTransferService.startUpload(context, target, uris)
            viewModel.postMessage(
                if (uris.size == 1) "Uploading file to ${target.name}…"
                else "Uploading ${uris.size} files to ${target.name}…"
            )
        }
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
                    pendingShareMachine = machine
                    filePickerLauncher.launch(arrayOf("*/*"))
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
                onOpenSettings = { showSettings = true }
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
            onOpenLogs = {
                showSettings = false
                route = AppRoute.LOGS
            },
            onDismiss = { showSettings = false }
        )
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
