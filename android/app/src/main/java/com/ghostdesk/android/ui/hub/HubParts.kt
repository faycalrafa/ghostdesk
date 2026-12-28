package com.ghostdesk.android.ui.hub

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.Check
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.ContentCopy
import androidx.compose.material3.Button
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.TransferStateStore
import com.ghostdesk.android.data.TransferUiState
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.ownAdvertisedIps
import com.ghostdesk.android.nearby.ownTailnetAddress
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import kotlinx.coroutines.delay

/** What tells this phone apart, to be compared with what another device shows. */
@Composable
internal fun OwnCode(code: String, modifier: Modifier = Modifier.padding(start = 4.dp, top = 12.dp)) {
    val context = LocalContext.current
    var copied by remember { mutableStateOf(false) }
    LaunchedEffect(copied) {
        if (copied) {
            delay(2_000)
            copied = false
        }
    }
    val large = LocalDensity.current.fontScale >= LARGE_TYPE // the code needs its whole line then
    Row(modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(
                "This phone's code", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            Text(code, style = CodeTextStyle.ltr(), color = MaterialTheme.colorScheme.onSurface)
            val net by NearbyHub.net.state.collectAsState()
            val ways = remember(net) {
                ownWays(ownAdvertisedIps(context), ownTailnetAddress(context)?.hostAddress, net.state == "ready")
            }
            if (ways.isNotEmpty()) Text(
                ways, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        TextButton(onClick = {
            (context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager)
                .setPrimaryClip(ClipData.newPlainText("Code", code))
            copied = true
        }) {
            Icon(
                if (copied) Icons.Outlined.Check else Icons.Outlined.ContentCopy,
                contentDescription = if (!large) null else if (copied) "Copied" else "Copy", modifier = Modifier.size(18.dp)
            )
            if (!large) {
                Spacer(Modifier.width(8.dp))
                Text(if (copied) "Copied" else "Copy")
            }
        }
    }
}

@Composable
internal fun TransferProgressCard(
    state: TransferUiState,
    onCancel: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainerHigh,
        border = hairlineBorder()
    ) {
        Column(modifier = Modifier.padding(horizontal = 14.dp, vertical = 12.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = "Sending to ${state.machineName}",
                        style = MaterialTheme.typography.titleSmall,
                        color = MaterialTheme.colorScheme.onSurface
                    )
                    Text(
                        text = state.statusText.ifBlank { state.currentFile },
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
                IconButton(onClick = onCancel) {
                    Icon(
                        imageVector = Icons.Outlined.Close,
                        contentDescription = "Cancel upload",
                        tint = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            }
            Spacer(Modifier.height(6.dp))
            val frac = state.progressFraction
            if (frac != null) {
                LinearProgressIndicator(
                    progress = { frac },
                    modifier = Modifier.fillMaxWidth()
                )
            } else {
                LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
            }
            if (state.totalBytes > 0L) {
                Spacer(Modifier.height(4.dp))
                Text(
                    text = "${TransferStateStore.formatBytes(state.bytesSent)} / ${TransferStateStore.formatBytes(state.totalBytes)}",
                    style = CodeTextStyle,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    }
}

@Composable
internal fun EmptyHubState(
    modifier: Modifier,
    onAddByLink: () -> Unit
) {
    GhostState(
        GhostMood.SEARCHING,
        "Looking for devices",
        "Open Lightsout on another device in the same Wi-Fi or Tailscale network. It appears here by itself.",
        modifier
    ) {
        Button(onClick = onAddByLink, shape = MaterialTheme.shapes.small) {
            Icon(Icons.Outlined.Add, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(8.dp))
            Text("Add by link")
        }
    }
}
