package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Cast
import androidx.compose.material.icons.outlined.ChatBubbleOutline
import androidx.compose.material.icons.outlined.Computer
import androidx.compose.material.icons.outlined.ContentPaste
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.Edit
import androidx.compose.material.icons.outlined.FolderShared
import androidx.compose.material.icons.outlined.Headphones
import androidx.compose.material.icons.outlined.Link
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material.icons.outlined.PersonAdd
import androidx.compose.material.icons.outlined.PersonRemove
import androidx.compose.material.icons.outlined.SettingsInputAntenna
import androidx.compose.material.icons.outlined.SettingsRemote
import androidx.compose.material.icons.outlined.Smartphone
import androidx.compose.material.icons.outlined.Tv
import androidx.compose.material.icons.outlined.UploadFile
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.nearby.NEARBY_OWN_USER_WARNING
import com.ghostdesk.android.nearby.nearbyCodeLine
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.ltr

internal const val LARGE_TYPE = 1.3f

/** What a card offers; null means it does not apply. */
data class HubActions(
    val onOpen: () -> Unit,
    val onSendFiles: (() -> Unit)? = null,
    val onPaste: (() -> Unit)? = null,
    val onPairAgain: (() -> Unit)? = null,
    val onEdit: (() -> Unit)? = null,
    val onRemove: (() -> Unit)? = null,
    val onAddFriend: (() -> Unit)? = null,
    /** Asked about first. */
    val onEndFriend: (() -> Unit)? = null,
    val onChat: (() -> Unit)? = null,
    val onRemote: (() -> Unit)? = null,
    val onFolders: (() -> Unit)? = null,
    val onSound: (() -> Unit)? = null,
    val onCast: (() -> Unit)? = null
)

/** For a device of which only its [type] is known. */
internal fun deviceIcon(type: String): ImageVector = if (type == "phone") Icons.Outlined.Smartphone else Icons.Outlined.Computer

fun hubIcon(item: HubItem): ImageVector = when {
    item.device?.form == "tv" -> Icons.Outlined.Tv
    item.computer -> Icons.Outlined.Computer
    else -> Icons.Outlined.Smartphone
}

/** The one line under a name, the first that applies; the second value says how it is doing, if known. */
internal fun hubStatus(item: HubItem, status: MachineStatus?, waiting: Boolean): String {
    val device = item.device
    val machine = item.machine
    return when {
        waiting -> "Connecting…"
        item.removed -> "Removed"
        item.mismatch -> "Your username, but another passkey"
        item.lookalike -> NEARBY_OWN_USER_WARNING
        item.own && device == null -> "Offline"
        item.own -> "Ready"
        item.friend && machine == null -> if (device == null) "Offline" else "Friend"
        device != null && machine == null -> "Files need their OK"
        else -> {
            val text = when (status) {
                is MachineStatus.Online -> "Online · ${status.rttMs} ms"
                is MachineStatus.AuthRequired -> "Token needed · ${status.rttMs} ms"
                is MachineStatus.Offline -> "Offline"
                MachineStatus.Checking -> "Checking…"
                else -> "Tap to connect"
            }
            val platform = machine?.platform.orEmpty()
            if (platform.isBlank()) text else "$text · ${platform.replaceFirstChar { it.uppercase() }}"
        }
    }
}

/**
 * The address of a saved computer, or else the code of a stranger's device, which alone tells it apart. Own devices and
 * friends have proved who they are.
 */
internal fun hubDetail(item: HubItem): String? =
    if ((item.own || item.friend) && !item.removed) null else item.machine?.displayHost ?: item.device?.let(::nearbyCodeLine)

/** A saved computer, a device, or both. */
@Composable
fun DeviceCard(
    item: HubItem, status: MachineStatus?, waiting: Boolean, actions: HubActions,
    /** It has a walkie-talkie channel open. */
    radio: Boolean = false
) {
    val dim = MaterialTheme.colorScheme.onSurfaceVariant
    val detail = hubDetail(item)

    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .clip(MaterialTheme.shapes.medium)
            .clickable(onClick = actions.onOpen),
        shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainer,
        border = hairlineBorder()
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(start = 16.dp, top = 12.dp, bottom = 12.dp, end = 6.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            // In large type the icon leaves a device code no room for its line.
            if (detail == null || LocalDensity.current.fontScale < LARGE_TYPE) {
                Surface(
                    modifier = Modifier.size(40.dp),
                    shape = MaterialTheme.shapes.small,
                    color = MaterialTheme.colorScheme.primaryContainer
                ) {
                    Box(contentAlignment = Alignment.Center) {
                        Icon(hubIcon(item), contentDescription = null, tint = MaterialTheme.colorScheme.onSurface, modifier = Modifier.size(20.dp))
                    }
                }
                Spacer(Modifier.width(14.dp))
            }
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    item.name, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 2, overflow = TextOverflow.Ellipsis
                )
                if (detail != null) {
                    Spacer(Modifier.height(2.dp))
                    Text(detail, style = CodeTextStyle.ltr(), color = dim, maxLines = 3, overflow = TextOverflow.Ellipsis)
                }
                Spacer(Modifier.height(4.dp))
                StatusLine(item, status, waiting)
            }
            if (radio) RadioMark()
            CardMenu(item.name, actions)
        }
    }
}

/** A dot and one line: how the device is doing. */
@Composable
internal fun StatusLine(item: HubItem, status: MachineStatus?, waiting: Boolean) {
    val tokens = LocalAppTokens.current
    val dim = MaterialTheme.colorScheme.onSurfaceVariant
    val dot: Color = when {
        item.removed || item.mismatch || item.lookalike -> tokens.warning
        item.own || item.friend && item.machine == null -> if (item.device != null) tokens.success else dim
        status is MachineStatus.Online -> tokens.success
        status is MachineStatus.AuthRequired -> tokens.warning
        status is MachineStatus.Offline -> tokens.danger
        else -> dim
    }
    Row(verticalAlignment = Alignment.CenterVertically) {
        Box(modifier = Modifier.size(7.dp).clip(CircleShape).background(dot))
        Spacer(Modifier.width(6.dp))
        Text(
            text = hubStatus(item, status, waiting), style = MaterialTheme.typography.labelSmall, color = dim,
            maxLines = 3, overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f, fill = false)
        )
        hubBadge(item.device)?.let { badge ->
            Spacer(Modifier.width(8.dp))
            Surface(shape = MaterialTheme.shapes.small, color = tokens.codeBackground) {
                Text(
                    badge, style = MaterialTheme.typography.labelSmall, color = dim, maxLines = 1,
                    modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp)
                )
            }
        }
    }
}

/** The device has a walkie-talkie channel open. */
@Composable
internal fun RadioMark() = Icon(
    Icons.Outlined.SettingsInputAntenna, contentDescription = "Walkie-talkie channel open",
    tint = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(start = 8.dp).size(18.dp)
)

@Composable
internal fun CardMenu(name: String, actions: HubActions) {
    val tokens = LocalAppTokens.current
    var expanded by remember { mutableStateOf(false) }
    var ending by remember { mutableStateOf(false) }
    val entries = listOf(
        Triple("Remote control", Icons.Outlined.SettingsRemote, actions.onRemote),
        Triple("Chat", Icons.Outlined.ChatBubbleOutline, actions.onChat),
        Triple("Send files", Icons.Outlined.UploadFile, actions.onSendFiles),
        Triple("Shared folders", Icons.Outlined.FolderShared, actions.onFolders),
        Triple("Sound & camera", Icons.Outlined.Headphones, actions.onSound),
        Triple("Cast", Icons.Outlined.Cast, actions.onCast),
        Triple("Paste to clipboard", Icons.Outlined.ContentPaste, actions.onPaste),
        Triple("Pair again", Icons.Outlined.Link, actions.onPairAgain),
        Triple("Add friend", Icons.Outlined.PersonAdd, actions.onAddFriend),
        Triple("End friendship", Icons.Outlined.PersonRemove, actions.onEndFriend?.let { { ending = true } }),
        Triple("Edit", Icons.Outlined.Edit, actions.onEdit),
        Triple("Remove", Icons.Outlined.DeleteOutline, actions.onRemove)
    )
    if (ending) {
        AlertDialog(
            onDismissRequest = { ending = false },
            modifier = Modifier.dialogHairline(),
            containerColor = MaterialTheme.colorScheme.surfaceContainer,
            tonalElevation = 0.dp,
            shape = MaterialTheme.shapes.extraLarge,
            title = { Text("End friendship with $name?") },
            text = { Text("It will have to ask again to be your friend.") },
            dismissButton = { TextButton(onClick = { ending = false }) { Text("Cancel") } },
            confirmButton = {
                TextButton(onClick = { ending = false; actions.onEndFriend?.invoke() }) {
                    Text("End friendship", color = tokens.danger)
                }
            }
        )
    }
    if (entries.all { it.third == null }) return
    Box {
        IconButton(onClick = { expanded = true }) {
            Icon(Icons.Outlined.MoreVert, contentDescription = "Options for $name", tint = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        DropdownMenu(
            expanded = expanded,
            onDismissRequest = { expanded = false },
            containerColor = MaterialTheme.colorScheme.surfaceContainerHigh
        ) {
            for ((text, icon, action) in entries) {
                if (action == null) continue
                val color = if (text == "Remove" || text == "End friendship") tokens.danger else MaterialTheme.colorScheme.onSurface
                DropdownMenuItem(
                    text = { Text(text, color = color) },
                    leadingIcon = { Icon(icon, contentDescription = null, tint = color) },
                    onClick = { expanded = false; action() }
                )
            }
        }
    }
}
