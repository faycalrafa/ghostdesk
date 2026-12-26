package com.ghostdesk.android.ui.nearby

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.LinkState
import com.ghostdesk.android.nearby.LinkStatus
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.hairlineBorder

/** What the banner of the direct connection says; null for nothing. */
internal fun linkSentence(status: LinkStatus, name: String): String? = when {
    status.state == LinkState.ASKING || status.state == LinkState.STARTING -> "Opening a direct connection to $name…"
    status.state == LinkState.UP -> null
    status.why == "busy" -> "$name is busy. Try again later."
    status.why == "denied" -> "$name did not allow the direct connection."
    status.why == "radio" -> "No direct connection: Wi-Fi is not available on one of the devices."
    status.why == "timeout" -> "$name did not answer in time."
    else -> null
}

/** Over every screen while a direct connection opens, and afterwards why it failed. */
@Composable
fun LinkBanner(devices: List<NearbyDevice>) {
    val status by NearbyHub.link.status.collectAsState()
    var dismissed by remember { mutableStateOf<LinkStatus?>(null) }
    val name = nearbyPlain(status.name.ifEmpty { devices.find { it.id == status.device }?.name.orEmpty() })
    val sentence = linkSentence(status, name) ?: return
    val opening = status.state != LinkState.OFF
    if (!opening && status == dismissed) return
    Box(Modifier.fillMaxSize().navigationBarsPadding().padding(16.dp), contentAlignment = Alignment.BottomCenter) {
        Surface(
            modifier = Modifier.fillMaxWidth(),
            shape = MaterialTheme.shapes.medium,
            color = MaterialTheme.colorScheme.surfaceContainerHigh,
            border = hairlineBorder()
        ) {
            Column {
                Row(Modifier.padding(start = 14.dp, end = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        sentence, style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurface,
                        modifier = Modifier.weight(1f).padding(vertical = 8.dp).semantics { liveRegion = LiveRegionMode.Polite }
                    )
                    TextButton(onClick = { if (opening) NearbyHub.link.cancel() else dismissed = status }) {
                        Text(if (opening) "Cancel" else "Dismiss")
                    }
                }
                if (opening) LinearProgressIndicator(Modifier.fillMaxWidth())
            }
        }
    }
}
