package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.Chat
import androidx.compose.material.icons.outlined.DesktopWindows
import androidx.compose.material.icons.outlined.SettingsRemote
import androidx.compose.material.icons.outlined.UploadFile
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.ltr

/** Up to this many devices get large cards; more would only make the list long. */
internal const val LARGE_CARDS_MAX = 2

/** A device with the things done most as buttons, while there are only a few. The rest is in its menu. */
@Composable
internal fun LargeDeviceCard(item: HubItem, status: MachineStatus?, waiting: Boolean, actions: HubActions, radio: Boolean = false) {
    var options by remember { mutableStateOf(false) }
    if (options) DeviceSheet(item, status, waiting, actions) { options = false }
    Surface(
        modifier = Modifier.fillMaxWidth().clip(MaterialTheme.shapes.large).cardClicks(actions.onOpen, actions.onConnection ?: { options = true }),
        shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.surfaceContainer, border = hairlineBorder()
    ) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Surface(Modifier.size(56.dp), shape = MaterialTheme.shapes.medium, color = MaterialTheme.colorScheme.primaryContainer) {
                    Box(contentAlignment = Alignment.Center) {
                        Icon(hubIcon(item), contentDescription = null, tint = MaterialTheme.colorScheme.onSurface, modifier = Modifier.size(28.dp))
                    }
                }
                Spacer(Modifier.width(14.dp))
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text(
                        item.name, style = MaterialTheme.typography.titleLarge, color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 2, overflow = TextOverflow.Ellipsis
                    )
                    hubDetail(item)?.let {
                        Text(it, style = CodeTextStyle.ltr(), color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 3, overflow = TextOverflow.Ellipsis)
                    }
                    StatusLine(item, status, waiting)
                }
                if (radio) RadioMark()
                PasteButton(item, actions)
                CardMenu(item.name) { options = true }
            }
            val buttons = listOfNotNull(
                if (item.computer) CardButton("Control", Icons.Outlined.DesktopWindows, true, actions.onOpen)
                else actions.onSendFiles?.let { CardButton("Send", Icons.Outlined.UploadFile, true, it, "Send files") },
                actions.onRemote?.let { CardButton("Remote", Icons.Outlined.SettingsRemote, false, it) },
                actions.onChat?.let { CardButton("Chat", Icons.AutoMirrored.Outlined.Chat, false, it) }
            )
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                for (button in buttons) Direct(button, item.name)
            }
        }
    }
}

private class CardButton(val label: String, val icon: ImageVector, val main: Boolean, val onClick: () -> Unit, val name: String = label)

@Composable
private fun RowScope.Direct(button: CardButton, device: String) {
    val colors = MaterialTheme.colorScheme
    Button(
        onClick = button.onClick,
        modifier = Modifier.weight(1f).height(48.dp).semantics { contentDescription = "${button.name}, $device" },
        shape = MaterialTheme.shapes.medium, contentPadding = PaddingValues(horizontal = 6.dp),
        border = if (button.main) null else hairlineBorder(),
        colors = if (button.main) ButtonDefaults.buttonColors()
        else ButtonDefaults.buttonColors(containerColor = colors.surfaceContainerHigh, contentColor = colors.onSurface)
    ) {
        // Large type leaves room for one of the two.
        if (LocalDensity.current.fontScale < LARGE_TYPE) {
            Icon(button.icon, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(6.dp))
        }
        Text(button.label, style = MaterialTheme.typography.labelLarge, maxLines = 1, softWrap = false)
    }
}
