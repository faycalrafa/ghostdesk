package com.ghostdesk.android.ui.settings

import android.Manifest
import android.content.Intent
import android.net.Uri
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.BugReport
import androidx.compose.material.icons.outlined.FolderShared
import androidx.compose.material.icons.outlined.OpenInNew
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.ghostdesk.android.data.ApkCheckResult
import com.ghostdesk.android.data.ApkReleaseInfo
import com.ghostdesk.android.data.ApkUpdater
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.data.TransferStateStore
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.appSwitchColors
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.account.AccountSetting
import com.ghostdesk.android.ui.nearby.PairedDevices
import com.ghostdesk.android.ui.nearby.WhoChoice
import com.ghostdesk.android.ui.nearby.bluetoothLine
import com.ghostdesk.android.ui.nearby.rememberBluetoothSetup
import kotlinx.coroutines.launch

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun SettingsSheet(
    settings: AppSettings,
    onUpdate: ((AppSettings) -> AppSettings) -> Unit,
    pairedDevices: List<NearbyPaired>,
    account: String?,
    onChangeAccount: () -> Unit,
    onRemoveAccount: () -> Unit,
    onUnpair: (String) -> Unit,
    onOpenLogs: () -> Unit,
    onDismiss: () -> Unit,
    onOpenShares: () -> Unit
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val currentVer = remember { ApkUpdater.currentAppVersion(context) }

    var checking by remember { mutableStateOf(false) }
    var updateInfo by remember { mutableStateOf<ApkReleaseInfo?>(null) }
    var updateStatus by remember { mutableStateOf<String?>(null) }
    var downloading by remember { mutableStateOf(false) }
    var dlProgress by remember { mutableStateOf<Float?>(null) }

    var notificationRefused by remember { mutableStateOf(false) }
    val notificationLauncher = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        notificationRefused = !granted
        if (granted) onUpdate { it.copy(receiveInBackground = true) }
    }

    val tv = LocalTv.current
    SettingsFrame(onDismiss) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(start = 20.dp, end = 20.dp, bottom = 32.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Text("Settings", style = MaterialTheme.typography.titleLarge, color = MaterialTheme.colorScheme.onSurface)

            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Appearance", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                    SegmentedButton(
                        selected = settings.themeMode == ThemeMode.DARK,
                        onClick = { onUpdate { it.copy(themeMode = ThemeMode.DARK) } },
                        shape = SegmentedButtonDefaults.itemShape(index = 0, count = 2),
                        modifier = Modifier.tvFocus()
                    ) { Text("Dark") }
                    SegmentedButton(
                        selected = settings.themeMode == ThemeMode.LIGHT,
                        onClick = { onUpdate { it.copy(themeMode = ThemeMode.LIGHT) } },
                        shape = SegmentedButtonDefaults.itemShape(index = 1, count = 2),
                        modifier = Modifier.tvFocus()
                    ) { Text("Light") }
                }
            }

            HorizontalDivider(color = LocalAppTokens.current.hairline)

            SettingSwitchRow(
                title = "Auto-reconnect last computer",
                subtitle = "Open your most recently used host on launch",
                checked = settings.autoReconnectLast,
                onCheckedChange = { checked -> onUpdate { it.copy(autoReconnectLast = checked) } }
            )
            SettingSwitchRow(
                title = "Keep screen awake",
                subtitle = "Prevent sleep while viewing a remote desktop",
                checked = settings.keepScreenAwake,
                onCheckedChange = { checked -> onUpdate { it.copy(keepScreenAwake = checked) } }
            )
            if (!tv) SettingSwitchRow(
                title = "Auto-sync clipboard",
                subtitle = "Push phone clipboard to host when returning to the viewer",
                checked = settings.autoSyncClipboard,
                onCheckedChange = { checked -> onUpdate { it.copy(autoSyncClipboard = checked) } }
            )

            HorizontalDivider(color = LocalAppTokens.current.hairline)

            if (!tv) SettingSwitchRow(
                title = "Receive in the background",
                subtitle = if (notificationRefused) "Allow notifications for GhostDesk in Android's settings first"
                else "Shows a small permanent notification",
                checked = settings.receiveInBackground,
                onCheckedChange = { checked ->
                    if (checked && Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        // Answers at once when it was allowed before.
                        notificationLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
                    } else {
                        onUpdate { it.copy(receiveInBackground = checked) }
                    }
                }
            )
            val bluetooth = rememberBluetoothSetup(onUpdate)
            SettingSwitchRow(
                title = "Use Bluetooth when there is no network",
                subtitle = bluetoothLine(settings.bluetoothWithoutNetwork),
                checked = settings.bluetoothWithoutNetwork,
                onCheckedChange = { checked ->
                    if (checked) bluetooth() else onUpdate { it.copy(bluetoothWithoutNetwork = false) }
                }
            )
            AccountSetting(account, onChangeAccount, onRemoveAccount)
            WhoChoice(settings.who, onChoose = { who -> onUpdate { it.copy(who = who) } })
            PairedDevices(pairedDevices, onUnpair)

            HorizontalDivider(color = LocalAppTokens.current.hairline)

            RemoteSettings()

            HorizontalDivider(color = LocalAppTokens.current.hairline)

            OutlinedButton(
                modifier = Modifier.fillMaxWidth().tvFocus(),
                shape = MaterialTheme.shapes.small,
                border = hairlineBorder(),
                onClick = onOpenShares
            ) {
                Icon(Icons.Outlined.FolderShared, contentDescription = null)
                Spacer(Modifier.padding(start = 8.dp))
                Text("Folders I share")
            }

            HorizontalDivider(color = LocalAppTokens.current.hairline)

            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Text("App updates", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    Text("v$currentVer", style = CodeTextStyle, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                val info = updateInfo
                if (updateStatus != null) {
                    Text(updateStatus!!, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                if (downloading) {
                    val p = dlProgress
                    if (p != null) LinearProgressIndicator(progress = { p }, modifier = Modifier.fillMaxWidth())
                    else LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(
                        enabled = !checking && !downloading,
                        modifier = Modifier.tvFocus(),
                        shape = MaterialTheme.shapes.small,
                        border = hairlineBorder(),
                        onClick = {
                            checking = true
                            updateStatus = "Checking GitHub Releases…"
                            scope.launch {
                                when (val res = ApkUpdater.checkLatestRelease(currentVer)) {
                                    is ApkCheckResult.UpdateAvailable -> {
                                        updateInfo = res.info
                                        updateStatus = "Update v${res.info.version} available (${TransferStateStore.formatBytes(res.info.sizeBytes)})"
                                    }
                                    is ApkCheckResult.UpToDate -> {
                                        updateInfo = null
                                        updateStatus = "Up to date (latest: v${res.latestVersion})"
                                    }
                                    is ApkCheckResult.Error -> {
                                        updateStatus = res.message
                                    }
                                }
                                checking = false
                            }
                        }
                    ) {
                        Text(if (checking) "Checking…" else "Check for update")
                    }
                    if (info != null) {
                        Button(
                            enabled = !downloading,
                            modifier = Modifier.tvFocus(),
                            shape = MaterialTheme.shapes.small,
                            onClick = {
                                downloading = true
                                dlProgress = 0f
                                updateStatus = "Downloading ${info.assetName}…"
                                scope.launch {
                                    val result = ApkUpdater.downloadApk(context, info) { got, total ->
                                        dlProgress = if (total > 0L) (got.toFloat() / total.toFloat()).coerceIn(0f, 1f) else null
                                        updateStatus = "Downloading ${TransferStateStore.formatBytes(got)} / ${TransferStateStore.formatBytes(total)}"
                                    }
                                    downloading = false
                                    dlProgress = null
                                    result.onSuccess { file ->
                                        updateStatus = "Opening installer…"
                                        ApkUpdater.launchApkInstaller(context, file)
                                    }.onFailure { err ->
                                        updateStatus = "Download failed: ${err.message}"
                                    }
                                }
                            }
                        ) {
                            Text("Download & install")
                        }
                    }
                }
            }

            HorizontalDivider(color = LocalAppTokens.current.hairline)

            OutlinedButton(
                modifier = Modifier.fillMaxWidth().tvFocus(),
                shape = MaterialTheme.shapes.small,
                border = hairlineBorder(),
                onClick = {
                    onDismiss()
                    onOpenLogs()
                }
            ) {
                Icon(Icons.Outlined.BugReport, contentDescription = null)
                Spacer(Modifier.padding(start = 8.dp))
                Text("App logs & monitoring")
            }

            HorizontalDivider(color = LocalAppTokens.current.hairline)

            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Credits", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                Surface(
                    modifier = Modifier
                        .fillMaxWidth()
                        .tvFocus(MaterialTheme.shapes.medium)
                        .clip(MaterialTheme.shapes.medium)
                        .clickable {
                            val intent = Intent(Intent.ACTION_VIEW, Uri.parse("https://github.com/faycalrafa/ghostdesk"))
                            context.startActivity(intent)
                        },
                    shape = MaterialTheme.shapes.medium,
                    color = MaterialTheme.colorScheme.surfaceContainerHigh,
                    border = hairlineBorder()
                ) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 14.dp, vertical = 12.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.SpaceBetween
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text("Built by faycalrafa (Faycal Rafa)", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface)
                            Text("github.com/faycalrafa/ghostdesk · AGPL-3.0", style = CodeTextStyle, color = LocalAppTokens.current.codeText)
                        }
                        Icon(
                            imageVector = Icons.Outlined.OpenInNew,
                            contentDescription = "Open repository",
                            tint = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
            }
            Spacer(Modifier.height(4.dp))
        }
    }
}

/** A sheet from below; on a TV the whole screen. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun SettingsFrame(onDismiss: () -> Unit, content: @Composable () -> Unit) {
    if (LocalTv.current) {
        Dialog(onDismissRequest = onDismiss, properties = DialogProperties(usePlatformDefaultWidth = false)) {
            Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.surfaceContainer) {
                Box(Modifier.tvPadding()) { content() }
            }
        }
    } else {
        ModalBottomSheet(
            onDismissRequest = onDismiss,
            sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
            containerColor = MaterialTheme.colorScheme.surfaceContainer,
            tonalElevation = 0.dp,
            shape = MaterialTheme.shapes.extraLarge
        ) { content() }
    }
}

@Composable
private fun SettingSwitchRow(
    title: String,
    subtitle: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .tvFocus()
            .toggleable(value = checked, role = Role.Switch, onValueChange = onCheckedChange)
            .heightIn(min = 48.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        Column(modifier = Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurface)
            Text(subtitle, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Switch(checked = checked, onCheckedChange = null, colors = appSwitchColors())
    }
}
