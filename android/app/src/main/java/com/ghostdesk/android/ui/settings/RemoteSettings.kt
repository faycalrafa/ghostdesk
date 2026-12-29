package com.ghostdesk.android.ui.settings

import android.accessibilityservice.AccessibilityServiceInfo
import android.content.ClipData
import android.content.ClipboardManager
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.os.Build
import android.provider.Settings
import android.view.accessibility.AccessibilityManager
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.CheckCircle
import androidx.compose.material.icons.outlined.Share
import androidx.compose.material.icons.outlined.WarningAmber
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.State
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.LifecycleResumeEffect
import com.ghostdesk.android.call.projectsWithoutAsking
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.remote.RemoteAccessibilityService
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine

private fun serviceOn(context: Context): Boolean =
    context.getSystemService(AccessibilityManager::class.java)
        .getEnabledAccessibilityServiceList(AccessibilityServiceInfo.FEEDBACK_ALL_MASK)
        .any {
            val service = it.resolveInfo.serviceInfo
            service.packageName == context.packageName && service.name == RemoteAccessibilityService::class.java.name
        }

/** Whether GhostDesk's accessibility service is on; looked at again when the user comes back from Android's settings. */
@Composable
internal fun rememberRemoteOn(): State<Boolean> {
    val context = LocalContext.current
    val on = remember { mutableStateOf(serviceOn(context)) }
    LifecycleResumeEffect(context) {
        on.value = serviceOn(context)
        onPauseOrDispose {}
    }
    return on
}

/** What the accessibility service is for, whether it is on, and the way to Android's switch. */
@Composable
internal fun RemotePage(onShareLink: () -> Unit) {
    val on by rememberRemoteOn()
    RemotePage(on)
    OwnControlCard()
    if (!LocalTv.current) PageRow(Icons.Outlined.Share, "Share a control link", onShareLink) {
        RowLine("A browser can see and control this phone, after your yes")
    }
}

/** Whether own devices need a yes, and how they get video without Android's question. */
@Composable
private fun OwnControlCard() {
    val context = LocalContext.current
    val repository = remember { NearbyHub.settings(context) }
    val settings by repository.settings.collectAsState()
    var spared by remember { mutableStateOf(projectsWithoutAsking(context)) }
    LifecycleResumeEffect(context) {
        spared = projectsWithoutAsking(context)
        onPauseOrDispose {}
    }
    SettingsCard {
        SettingSwitchRow(
            title = "Let my devices control this phone",
            subtitle = "Your own devices control this phone at once while it is unlocked. You always see a notification with Stop.",
            checked = settings.ownControl,
            onCheckedChange = { checked -> repository.update { it.copy(ownControl = checked) } }
        )
        val command = "adb shell appops set ${context.packageName} PROJECT_MEDIA allow"
        Column(Modifier.padding(vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                Text("Smooth video without asking", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface)
                Text(
                    if (spared) "On" else "Off",
                    style = MaterialTheme.typography.bodyMedium,
                    color = if (spared) LocalAppTokens.current.success else MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            Text(
                "Android allows this only from a computer: $command",
                style = CodeTextStyle.ltr(), color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            TextButton(
                onClick = {
                    context.getSystemService(ClipboardManager::class.java)
                        ?.setPrimaryClip(ClipData.newPlainText("Command", command))
                },
                modifier = Modifier.tvFocus(), shape = MaterialTheme.shapes.small
            ) { Text("Copy") }
        }
    }
}

@Composable
internal fun RemotePage(on: Boolean) {
    val context = LocalContext.current
    val tokens = LocalAppTokens.current
    val quiet = MaterialTheme.colorScheme.onSurfaceVariant
    SettingsCard {
        Row(Modifier.padding(vertical = 8.dp), horizontalArrangement = Arrangement.spacedBy(14.dp)) {
            Icon(
                if (on) Icons.Outlined.CheckCircle else Icons.Outlined.WarningAmber, contentDescription = null,
                tint = if (on) tokens.success else tokens.warning, modifier = Modifier.size(24.dp)
            )
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(
                    if (on) "This phone can be controlled" else "Remote control is off", style = MaterialTheme.typography.titleMedium,
                    color = MaterialTheme.colorScheme.onSurface
                )
                Text(
                    if (on) "Your own devices and the friends you allow can press, tap and type here" + if (Build.VERSION.SDK_INT >= 30) ", and take a picture of the screen." else "."
                    else "Without it nobody can press, tap or type on this phone, nor use View screen on it. Only volume and media keys work.",
                    style = MaterialTheme.typography.bodyMedium, color = quiet
                )
            }
        }
    }
    val button = Modifier.fillMaxWidth().tvFocus().heightIn(min = 48.dp)
    val open = {
        try {
            context.startActivity(Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS))
        } catch (e: ActivityNotFoundException) {
            AppLog.w("Remote", "No accessibility settings: $e")
        }
    }
    if (on) OutlinedButton(
        open, button, shape = MaterialTheme.shapes.small, border = hairlineBorder(),
        colors = ButtonDefaults.outlinedButtonColors(contentColor = MaterialTheme.colorScheme.onSurface)
    ) { Text("Accessibility settings") }
    else Button(open, button, shape = MaterialTheme.shapes.small) { Text("Accessibility settings") }
    Column(Modifier.padding(horizontal = 4.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        if (!on) Text("Choose Lightsout there and switch it on.", style = MaterialTheme.typography.bodySmall, color = quiet)
        if (!on && Build.VERSION.SDK_INT >= 33) Text(
            "If Android blocks the switch: App info › ⋮ › Allow restricted settings.", style = MaterialTheme.typography.bodySmall, color = quiet
        )
        if (Build.VERSION.SDK_INT >= 30) Text(
            "A picture shows everything on the screen. Your own devices take one without asking while the phone is unlocked; friends are asked " +
                "about each time, and never see Lightsout itself. You get a notification after each picture.",
            style = MaterialTheme.typography.bodySmall, color = quiet
        )
        Text(
            "Lightsout's accessibility service acts only when one of these devices asks, and keeps nothing on this phone.",
            style = MaterialTheme.typography.bodySmall, color = quiet
        )
    }
}
