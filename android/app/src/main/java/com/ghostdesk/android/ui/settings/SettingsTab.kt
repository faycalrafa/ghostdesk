package com.ghostdesk.android.ui.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.AccountCircle
import androidx.compose.material.icons.outlined.Dns
import androidx.compose.material.icons.outlined.Info
import androidx.compose.material.icons.outlined.Lock
import androidx.compose.material.icons.outlined.Notifications
import androidx.compose.material.icons.outlined.Palette
import androidx.compose.material.icons.outlined.Public
import androidx.compose.material.icons.outlined.QrCode2
import androidx.compose.material.icons.outlined.SystemUpdate
import androidx.compose.material.icons.outlined.TouchApp
import androidx.compose.material.icons.outlined.Wifi
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.ApkUpdater
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.hub.HubViewModel
import com.ghostdesk.android.ui.shell.PageBar
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine

enum class SettingsPage(val title: String, internal val icon: ImageVector) {
    ACCOUNT("Account and devices", Icons.Outlined.AccountCircle),
    PRIVACY("Privacy", Icons.Outlined.Lock),
    NOTIFY("Notifications", Icons.Outlined.Notifications),
    REMOTE("Remote control", Icons.Outlined.TouchApp),
    CONNECTION("Connection", Icons.Outlined.Wifi),
    INTERNET("Over the internet", Icons.Outlined.Public),
    SERVERS("Servers", Icons.Outlined.Dns),
    APPEARANCE("Appearance", Icons.Outlined.Palette),
    UPDATES("Updates", Icons.Outlined.SystemUpdate),
    ABOUT("About and logs", Icons.Outlined.Info)
}

/** What the line of a group says: how it is set now. */
internal fun settingsLine(page: SettingsPage, settings: AppSettings, account: String?, devices: Int, remoteOn: Boolean, version: String, missing: Set<NotifyNeed>): String =
    when (page) {
        SettingsPage.ACCOUNT -> "${account?.let(::nearbyPlain) ?: "Not set"} · ${if (devices == 1) "1 device" else "$devices devices"}"
        SettingsPage.PRIVACY -> when (settings.who) {
            NearbyWho.EVERYONE -> "Everyone nearby"
            NearbyWho.PAIRED -> "Paired devices only"
            NearbyWho.NOBODY -> "Nobody"
        }
        SettingsPage.NOTIFY -> notifyLine(missing)
        SettingsPage.REMOTE -> if (remoteOn) "On" else "Off · this phone cannot be controlled"
        SettingsPage.CONNECTION -> if (settings.bluetoothWithoutNetwork) "Bluetooth on" else "Bluetooth off"
        SettingsPage.INTERNET -> if (settings.internet) "On" else "Off"
        SettingsPage.SERVERS -> "Your own and friends' servers"
        SettingsPage.APPEARANCE -> if (settings.themeMode == ThemeMode.DARK) "Dark" else "Light"
        SettingsPage.UPDATES -> "v$version"
        SettingsPage.ABOUT -> "Source code, licence and app logs"
    }

/** The groups of the settings; each opens its page. [onBack] only on a TV, where this is no part of the bar. */
@Composable
internal fun SettingsTab(
    settings: AppSettings, account: String?, devices: Int, onBack: (() -> Unit)? = null,
    /** Only on a TV, which shows codes and has no `+`. */
    onShowQr: (() -> Unit)? = null, onOpen: (SettingsPage) -> Unit
) {
    val context = LocalContext.current
    val version = remember { ApkUpdater.currentAppVersion(context) }
    val remoteOn by rememberRemoteOn()
    val missing by rememberNotifyMissing()
    val tv = LocalTv.current
    SettingsFrame("Settings", onBack, gap = 10.dp) {
        if (onShowQr != null) PageRow(Icons.Outlined.QrCode2, "Show my QR code", onShowQr) {
            RowLine("A phone scans it to add a friend or a device")
        }
        for (page in SettingsPage.entries) {
            if (page == SettingsPage.SERVERS || tv && page == SettingsPage.NOTIFY) continue
            val warns = page == SettingsPage.REMOTE && !remoteOn || page == SettingsPage.NOTIFY && missing.isNotEmpty()
            PageRow(
                page.icon, page.title, { onOpen(page) },
                tint = if (warns) LocalAppTokens.current.warning else MaterialTheme.colorScheme.onSurface
            ) {
                RowLine(
                    settingsLine(page, settings, account, devices, remoteOn, version, missing),
                    if (warns) LocalAppTokens.current.warning else MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    }
}

/** A page that scrolls, not wider than can be read well. */
@Composable
internal fun SettingsFrame(title: String, onBack: (() -> Unit)?, gap: Dp = 16.dp, content: @Composable ColumnScope.() -> Unit) = Scaffold(
    Modifier.tvPadding(), containerColor = MaterialTheme.colorScheme.background, topBar = { PageBar(title, onBack) }
) { padding ->
    Box(Modifier.fillMaxSize().padding(padding).verticalScroll(rememberScrollState()), contentAlignment = Alignment.TopCenter) {
        Column(Modifier.widthIn(max = 640.dp).padding(16.dp), verticalArrangement = Arrangement.spacedBy(gap), content = content)
    }
}

/** One page with what it changes. */
@Composable
internal fun SettingsPageScreen(
    page: SettingsPage, viewModel: HubViewModel, onBack: () -> Unit, onShareLink: () -> Unit, onOpenLogs: () -> Unit,
    onOpenServers: () -> Unit = {}, onScanQr: () -> Unit = {}
) {
    val settings by viewModel.settings.collectAsState()
    val account by NearbyHub.account.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val ownCode by viewModel.ownCode.collectAsState()
    SettingsFrame(page.title, onBack) {
        when (page) {
            SettingsPage.ACCOUNT -> AccountPage(
                account, paired, ownCode,
                onChange = {
                    viewModel.clearAccountError()
                    viewModel.changingAccount.value = true
                },
                onRemove = viewModel::removeAccount, onUnpair = NearbyHub::unpair
            )
            SettingsPage.PRIVACY -> PrivacyPage(settings, viewModel::updateSettings)
            SettingsPage.NOTIFY -> NotifyPage()
            SettingsPage.REMOTE -> RemotePage(onShareLink)
            SettingsPage.CONNECTION -> ConnectionPage(settings, viewModel::updateSettings)
            SettingsPage.INTERNET -> InternetPage(settings, account, ownCode, viewModel::updateSettings, onOpenServers)
            SettingsPage.SERVERS -> ServersRoutePage(onScanQr, viewModel::postMessage)
            SettingsPage.APPEARANCE -> AppearancePage(settings, viewModel::updateSettings)
            SettingsPage.UPDATES -> UpdatePage()
            SettingsPage.ABOUT -> AboutPage(onOpenLogs)
        }
    }
}
