package com.ghostdesk.android.ui.settings

import android.Manifest
import android.annotation.SuppressLint
import android.app.Activity
import android.app.NotificationManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.PowerManager
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.BatterySaver
import androidx.compose.material.icons.outlined.CheckCircle
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.Notifications
import androidx.compose.material.icons.outlined.NotificationsOff
import androidx.compose.material.icons.outlined.RingVolume
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.core.app.ActivityCompat
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.LifecycleResumeEffect
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine

/** What Android wants the owner to allow before messages and calls always reach this phone. */
internal enum class NotifyNeed(val title: String, val off: String, val on: String, val icon: ImageVector) {
    SHOW("Notifications", "Off · nothing tells you of messages, calls and requests", "Allowed", Icons.Outlined.Notifications),
    RING("Ring on the locked screen", "Off · a call shows only as a small notification", "Allowed", Icons.Outlined.RingVolume),
    WAKE(
        "Reach this phone while it sleeps", "Off · with the screen off, messages and calls can wait until you wake the phone",
        "Allowed · uses a little more battery", Icons.Outlined.BatterySaver
    )
}

/** From what Android says of the three: which are missing. A phone that does not receive in the background needs no [NotifyNeed.WAKE]. */
internal fun notifyMissing(shows: Boolean, rings: Boolean, wakes: Boolean, background: Boolean): Set<NotifyNeed> = buildSet {
    if (!shows) add(NotifyNeed.SHOW)
    if (!rings) add(NotifyNeed.RING)
    if (background && !wakes) add(NotifyNeed.WAKE)
}

/** The line of the settings group. */
internal fun notifyLine(missing: Set<NotifyNeed>): String = when {
    missing.isEmpty() -> "Everything is allowed"
    NotifyNeed.SHOW in missing -> "Off · nothing tells you of messages and calls"
    else -> "Some calls and messages may not reach you"
}

private fun missingOn(context: Context, background: Boolean): Set<NotifyNeed> {
    val manager = context.getSystemService(NotificationManager::class.java)
    val power = context.getSystemService(PowerManager::class.java)
    return notifyMissing(
        shows = manager?.areNotificationsEnabled() != false,
        rings = Build.VERSION.SDK_INT < 34 || manager?.canUseFullScreenIntent() != false,
        wakes = power?.isIgnoringBatteryOptimizations(context.packageName) != false,
        background = background
    )
}

/** Looked at again when the owner comes back from Android's settings. A television has none of this. */
@Composable
internal fun rememberNotifyMissing(): State<Set<NotifyNeed>> {
    val context = LocalContext.current
    val tv = LocalTv.current
    val settings by NearbyHub.settings(context).settings.collectAsState()
    val background = settings.receiveInBackground
    val missing = remember { mutableStateOf(emptySet<NotifyNeed>()) }
    LifecycleResumeEffect(context, background, tv) {
        missing.value = if (tv) emptySet() else missingOn(context, background)
        onPauseOrDispose {}
    }
    return missing
}

private fun Context.openSettings(vararg intents: Intent) {
    for (intent in intents) {
        if (runCatching { startActivity(intent) }.isSuccess) return
    }
    AppLog.w("Settings", "Android has no page for this")
}

private val Context.asPackage: Uri get() = Uri.fromParts("package", packageName, null)

private fun Context.openNotificationSettings() = openSettings(
    Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(Settings.EXTRA_APP_PACKAGE, packageName),
    Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, asPackage)
)

private fun Context.mayPost() = Build.VERSION.SDK_INT < 33 ||
    ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED

/** The way to each: Android's own question where there is one, else the page with the switch. */
// The phone has to be reached by other devices without a push service of any company, which is what the exemption is for.
@SuppressLint("BatteryLife")
@Composable
private fun rememberAllow(): (NotifyNeed) -> Unit {
    val context = LocalContext.current
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        if (!granted) context.openNotificationSettings() // Android asks only twice
    }
    return { need ->
        when (need) {
            NotifyNeed.SHOW -> if (Build.VERSION.SDK_INT >= 33 && !context.mayPost()) ask.launch(Manifest.permission.POST_NOTIFICATIONS)
            else context.openNotificationSettings()
            NotifyNeed.RING -> if (Build.VERSION.SDK_INT >= 34) context.openSettings(
                Intent(Settings.ACTION_MANAGE_APP_USE_FULL_SCREEN_INTENT, context.asPackage),
                Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, context.asPackage)
            )
            NotifyNeed.WAKE -> context.openSettings(
                Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, context.asPackage),
                Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS)
            )
        }
    }
}

@Composable
internal fun NotifyPage() {
    val missing by rememberNotifyMissing()
    NotifyPage(missing, rememberAllow())
}

@Composable
internal fun NotifyPage(missing: Set<NotifyNeed>, onAllow: (NotifyNeed) -> Unit) {
    val tokens = LocalAppTokens.current
    for (need in NotifyNeed.entries) {
        val off = need in missing
        PageRow(
            need.icon, need.title, if (off) ({ onAllow(need) }) else null, tint = if (off) tokens.warning else MaterialTheme.colorScheme.onSurface,
            trailing = {
                if (off) Text("Allow", style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.onSurface, modifier = Modifier.padding(end = 4.dp))
                else Icon(Icons.Outlined.CheckCircle, contentDescription = null, tint = tokens.success, modifier = Modifier.size(20.dp))
            }
        ) { RowLine(if (off) need.off else need.on, if (off) tokens.warning else MaterialTheme.colorScheme.onSurfaceVariant) }
    }
    Text(
        "Lightsout uses no push service of any company: your phone itself listens for your devices and friends. Some phones also have a list " +
            "of apps that may start by themselves; add Lightsout there if messages still come late.",
        Modifier.padding(horizontal = 4.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant
    )
}

/** Above the chats while something is missing: Android's question once by itself, then a card until it is closed. */
@Composable
internal fun NotifyCard(onOpen: () -> Unit) {
    val context = LocalContext.current
    val repository = remember(context) { NearbyHub.settings(context) }
    val settings by repository.settings.collectAsState()
    val missing by rememberNotifyMissing()
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        // Swept away without an answer, it is asked again another time.
        val answered = granted || context is Activity &&
            ActivityCompat.shouldShowRequestPermissionRationale(context, Manifest.permission.POST_NOTIFICATIONS)
        if (answered) repository.update { it.copy(notifyAsked = true) }
    }
    val asks = NotifyNeed.SHOW in missing && !settings.notifyAsked && Build.VERSION.SDK_INT >= 33 && !context.mayPost()
    LaunchedEffect(asks) { if (asks) ask.launch(Manifest.permission.POST_NOTIFICATIONS) }
    if (missing.isEmpty() || settings.notifyLater) return
    PageRow(
        Icons.Outlined.NotificationsOff, "Messages and calls may not reach you", onOpen, Modifier.padding(16.dp), LocalAppTokens.current.warning,
        trailing = {
            IconButton({ repository.update { it.copy(notifyLater = true) } }, Modifier.tvFocus()) {
                Icon(Icons.Outlined.Close, contentDescription = "Close", modifier = Modifier.size(20.dp))
            }
        }
    ) { RowLine("Android holds some of them back. Tap to allow them.") }
}
