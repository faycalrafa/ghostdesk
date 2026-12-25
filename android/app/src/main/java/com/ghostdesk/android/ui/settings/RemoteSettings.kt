package com.ghostdesk.android.ui.settings

import android.accessibilityservice.AccessibilityServiceInfo
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.os.Build
import android.provider.Settings
import android.view.accessibility.AccessibilityManager
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.LifecycleResumeEffect
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.remote.RemoteAccessibilityService
import com.ghostdesk.android.theme.hairlineBorder

private fun serviceOn(context: Context): Boolean =
    context.getSystemService(AccessibilityManager::class.java)
        .getEnabledAccessibilityServiceList(AccessibilityServiceInfo.FEEDBACK_ALL_MASK)
        .any {
            val service = it.resolveInfo.serviceInfo
            service.packageName == context.packageName && service.name == RemoteAccessibilityService::class.java.name
        }

/** What the accessibility service is for, whether it is on, and the way to Android's switch. */
@Composable
fun RemoteSettings() {
    val context = LocalContext.current
    var on by remember { mutableStateOf(serviceOn(context)) }
    LifecycleResumeEffect(context) {
        on = serviceOn(context)
        onPauseOrDispose {}
    }
    val small = MaterialTheme.typography.bodySmall
    val quiet = MaterialTheme.colorScheme.onSurfaceVariant
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text("Remote control of this device", style = MaterialTheme.typography.labelMedium, color = quiet)
        Text(
            "GhostDesk's accessibility service lets your own devices and the friends you allow press, tap and type " +
                "here. It acts only while one of them controls this device, and keeps nothing.",
            style = small, color = quiet
        )
        Text(
            if (on) "The service is on." else "The service is off; only volume and media keys work.",
            style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface
        )
        if (!on && Build.VERSION.SDK_INT >= 33) {
            Text(
                "If Android blocks the switch: App info › ⋮ › Allow restricted settings.",
                style = small, color = quiet
            )
        }
        OutlinedButton(
            shape = MaterialTheme.shapes.small,
            border = hairlineBorder(),
            onClick = {
                try {
                    context.startActivity(Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS))
                } catch (e: ActivityNotFoundException) {
                    AppLog.w("Remote", "No accessibility settings: $e")
                }
            }
        ) { Text("Accessibility settings") }
    }
}
