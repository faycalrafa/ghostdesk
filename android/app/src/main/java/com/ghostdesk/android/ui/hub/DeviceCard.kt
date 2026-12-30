package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Computer
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material.icons.outlined.SettingsInputAntenna
import androidx.compose.material.icons.outlined.Smartphone
import androidx.compose.material.icons.outlined.Tv
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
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
    val onCast: (() -> Unit)? = null,
    /** A picture of its screen. */
    val onScreen: (() -> Unit)? = null,
    val onCopyUrl: (() -> Unit)? = null,
    /** Its screen as it is now (`view`). */
    val onLive: (() -> Unit)? = null,
    /** Its screen with control (`control`); phones only. */
    val onLiveControl: (() -> Unit)? = null,
    /** Connection details page. */
    val onConnection: (() -> Unit)? = null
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
    var options by remember { mutableStateOf(false) }
    if (options) DeviceSheet(item, status, waiting, actions) { options = false }

    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .clip(MaterialTheme.shapes.medium)
            .cardClicks(actions.onOpen, actions.onConnection ?: { options = true }),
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
            PasteButton(item, actions)
            CardMenu(item.name) { options = true }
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
    // Where the two do not fit side by side, the badge goes below.
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), itemVerticalAlignment = Alignment.CenterVertically) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(modifier = Modifier.size(7.dp).clip(CircleShape).background(dot))
            Spacer(Modifier.width(6.dp))
            Text(
                text = hubStatus(item, status, waiting), style = MaterialTheme.typography.labelSmall, color = dim,
                maxLines = 3, overflow = TextOverflow.Ellipsis
            )
        }
        hubBadge(item.device)?.let { badge ->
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

/** Opens the sheet of the device, as a long press on its card does. */
@Composable
internal fun CardMenu(name: String, onOpen: () -> Unit) = IconButton(onClick = onOpen) {
    Icon(Icons.Outlined.MoreVert, contentDescription = "Options for $name", tint = MaterialTheme.colorScheme.onSurfaceVariant)
}

@OptIn(ExperimentalFoundationApi::class)
internal fun Modifier.cardClicks(onOpen: () -> Unit, onOptions: () -> Unit): Modifier =
    combinedClickable(onLongClickLabel = "Connection", onLongClick = onOptions, onClick = onOpen)
