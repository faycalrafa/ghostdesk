package com.ghostdesk.android.ui.settings

import android.Manifest
import android.content.Intent
import android.net.Uri
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.OpenInNew
import androidx.compose.material.icons.outlined.BugReport
import androidx.compose.material.icons.outlined.Code
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.account.AccountSetting
import com.ghostdesk.android.ui.account.FaceSetting
import com.ghostdesk.android.ui.hub.OwnCode
import com.ghostdesk.android.ui.nearby.PairedDevices
import com.ghostdesk.android.ui.nearby.WhoChoice
import com.ghostdesk.android.ui.nearby.bluetoothLine
import com.ghostdesk.android.ui.nearby.rememberBluetoothSetup
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine
import com.ghostdesk.android.ui.shell.Segments

/** Changes the settings that are there at that moment. */
internal typealias SettingsUpdate = ((AppSettings) -> AppSettings) -> Unit

@Composable
internal fun AccountPage(
    account: String?, paired: List<NearbyPaired>, ownCode: String, onChange: () -> Unit, onRemove: () -> Unit, onUnpair: (String) -> Unit
) {
    FaceSetting(account ?: "You")
    SettingsCard { Box(Modifier.padding(vertical = 8.dp)) { AccountSetting(account, onChange, onRemove) } }
    SettingsCard { Box(Modifier.padding(vertical = 8.dp)) { PairedDevices(paired, onUnpair) } }
    if (ownCode.isNotEmpty()) SettingsCard { OwnCode(ownCode, Modifier) }
}

@Composable
internal fun PrivacyPage(settings: AppSettings, onUpdate: SettingsUpdate) {
    var refused by remember { mutableStateOf(false) }
    val notifications = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        refused = !granted
        if (granted) onUpdate { it.copy(receiveInBackground = true) }
    }
    SettingsCard { Box(Modifier.padding(vertical = 8.dp)) { WhoChoice(settings.who, onChoose = { who -> onUpdate { it.copy(who = who) } }) } }
    if (!LocalTv.current) SettingsCard {
        SettingSwitchRow(
            title = "Receive in the background",
            subtitle = if (refused) "Allow notifications for Lightsout in Android's settings first" else "Shows a small permanent notification",
            checked = settings.receiveInBackground,
            onCheckedChange = { checked ->
                if (checked && Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    // Answers at once when it was allowed before.
                    notifications.launch(Manifest.permission.POST_NOTIFICATIONS)
                } else {
                    onUpdate { it.copy(receiveInBackground = checked) }
                }
            }
        )
    }
}

@Composable
internal fun ConnectionPage(settings: AppSettings, onUpdate: SettingsUpdate) {
    val bluetooth = rememberBluetoothSetup(onUpdate)
    SettingsCard {
        SettingSwitchRow(
            title = "Use Bluetooth when there is no network",
            subtitle = bluetoothLine(settings.bluetoothWithoutNetwork),
            checked = settings.bluetoothWithoutNetwork,
            onCheckedChange = { checked -> if (checked) bluetooth() else onUpdate { it.copy(bluetoothWithoutNetwork = false) } }
        )
    }
    SettingsCard {
        SettingSwitchRow(
            title = "Auto-reconnect last computer",
            subtitle = "Open your most recently used host on launch",
            checked = settings.autoReconnectLast,
            onCheckedChange = { checked -> onUpdate { it.copy(autoReconnectLast = checked) } }
        )
        if (!LocalTv.current) {
            CardLine()
            SettingSwitchRow(
                title = "Auto-sync clipboard",
                subtitle = "Push phone clipboard to host when returning to the viewer",
                checked = settings.autoSyncClipboard,
                onCheckedChange = { checked -> onUpdate { it.copy(autoSyncClipboard = checked) } }
            )
        }
    }
}

@Composable
internal fun AppearancePage(settings: AppSettings, onUpdate: SettingsUpdate) {
    Segments(listOf("Dark", "Light"), if (settings.themeMode == ThemeMode.DARK) 0 else 1) { at ->
        onUpdate { it.copy(themeMode = if (at == 0) ThemeMode.DARK else ThemeMode.LIGHT) }
    }
    SettingsCard {
        SettingSwitchRow(
            title = "Keep screen awake",
            subtitle = "Prevent sleep while viewing a remote desktop",
            checked = settings.keepScreenAwake,
            onCheckedChange = { checked -> onUpdate { it.copy(keepScreenAwake = checked) } }
        )
    }
}

@Composable
internal fun AboutPage(onOpenLogs: () -> Unit) {
    val context = LocalContext.current
    PageRow(Icons.Outlined.Code, "Built by faycalrafa (Faycal Rafa)", {
        val intent = Intent(Intent.ACTION_VIEW, Uri.parse("https://github.com/faycalrafa/ghostdesk"))
        runCatching { context.startActivity(intent) }.onFailure { AppLog.w("Settings", "No browser: $it") }
    }, trailing = {
        Icon(
            Icons.AutoMirrored.Outlined.OpenInNew, contentDescription = "Open repository", tint = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.size(20.dp)
        )
    }) { Text("github.com/faycalrafa/ghostdesk · AGPL-3.0", style = CodeTextStyle, color = LocalAppTokens.current.codeText) }
    PageRow(Icons.Outlined.BugReport, "App logs & monitoring", onOpenLogs) { RowLine("What the app did, to copy when something fails") }
}
