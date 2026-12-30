package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.Chat
import androidx.compose.material.icons.automirrored.outlined.ScreenShare
import androidx.compose.material.icons.outlined.Cast
import androidx.compose.material.icons.outlined.ContentCopy
import androidx.compose.material.icons.outlined.ContentPaste
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.DesktopWindows
import androidx.compose.material.icons.outlined.Edit
import androidx.compose.material.icons.outlined.FolderShared
import androidx.compose.material.icons.outlined.Headphones
import androidx.compose.material.icons.outlined.Info
import androidx.compose.material.icons.outlined.Link
import androidx.compose.material.icons.outlined.PersonAdd
import androidx.compose.material.icons.outlined.PersonRemove
import androidx.compose.material.icons.outlined.Screenshot
import androidx.compose.material.icons.outlined.SettingsRemote
import androidx.compose.material.icons.outlined.TouchApp
import androidx.compose.material.icons.outlined.UploadFile
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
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
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.disabled
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import android.widget.Toast
import com.ghostdesk.android.nearby.CanAnswer
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.nearby.nearbyCodeLine
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.shell.AppSheet
import com.ghostdesk.android.ui.shell.IconTile

internal class SheetAction(
    val title: String, val icon: ImageVector, val danger: Boolean = false,
    val blocked: String? = null, val run: () -> Unit
)

/** What is done often, in this order; only what applies. */
internal fun deviceTiles(
    actions: HubActions, computer: Boolean, name: String = "",
    device: NearbyDevice? = null, answer: CanAnswer? = null, stand: Stand = Stand(),
    /** A computer with a saved address, which takes some of this without being nearby. */
    saved: Boolean = false
): List<SheetAction> {
    fun why(f: Feature): String? =
        if (name.isEmpty() || saved && device == null && (f == Feature.CONTROL || f == Feature.SEND)) null
        else blockedWhy(f, name, computer, device, answer, reach = stand.reach, date = stand.date)
    return listOfNotNull(
        actions.onScreen?.let { SheetAction("View screen", Icons.Outlined.Screenshot, blocked = why(Feature.PICTURE), run = it) },
        if (computer) SheetAction("Control", Icons.Outlined.DesktopWindows, blocked = why(Feature.CONTROL), run = actions.onOpen)
        else actions.onLiveControl?.let { SheetAction("Control", Icons.Outlined.TouchApp, blocked = why(Feature.CONTROL), run = it) },
        actions.onLive?.let { SheetAction("See live", Icons.AutoMirrored.Outlined.ScreenShare, blocked = why(Feature.LIVE), run = it) },
        actions.onRemote?.let { SheetAction("Remote", Icons.Outlined.SettingsRemote, blocked = why(Feature.REMOTE), run = it) },
        actions.onChat?.let { SheetAction("Chat", Icons.AutoMirrored.Outlined.Chat, blocked = why(Feature.CHAT), run = it) },
        actions.onSendFiles?.let { SheetAction("Send files", Icons.Outlined.UploadFile, blocked = why(Feature.SEND), run = it) },
        actions.onFolders?.let { SheetAction("Folders", Icons.Outlined.FolderShared, blocked = why(Feature.FOLDERS), run = it) },
        actions.onSound?.let { SheetAction("Sound & camera", Icons.Outlined.Headphones, blocked = why(Feature.SOUND), run = it) },
        actions.onCast?.let { SheetAction("Cast", Icons.Outlined.Cast, blocked = why(Feature.CAST), run = it) }
    )
}

/** What is done rarely; what takes something away comes last. */
internal fun deviceRows(actions: HubActions): List<SheetAction> = listOfNotNull(
    actions.onConnection?.let { SheetAction("Connection", Icons.Outlined.Info, run = it) },
    actions.onCopyUrl?.let { SheetAction("Copy remote desktop URL", Icons.Outlined.ContentCopy, run = it) },
    actions.onPaste?.let { SheetAction("Paste to clipboard", Icons.Outlined.ContentPaste, run = it) },
    actions.onPairAgain?.let { SheetAction("Pair again", Icons.Outlined.Link, run = it) },
    actions.onAddFriend?.let { SheetAction("Add friend", Icons.Outlined.PersonAdd, run = it) },
    actions.onEdit?.let { SheetAction("Edit", Icons.Outlined.Edit, run = it) },
    actions.onEndFriend?.let { SheetAction(END_FRIENDSHIP, Icons.Outlined.PersonRemove, danger = true, run = it) },
    actions.onRemove?.let { SheetAction("Remove", Icons.Outlined.DeleteOutline, danger = true, run = it) }
)

private const val END_FRIENDSHIP = "End friendship"

/** Everything that can be done with one device. The end of a friendship is asked about first. */
@Composable
internal fun DeviceSheet(item: HubItem, status: MachineStatus?, waiting: Boolean, actions: HubActions, onDismiss: () -> Unit) {
    var ending by remember { mutableStateOf(false) }
    val context = LocalContext.current
    val answer = item.device?.let { dev ->
        val answers by NearbyHub.can.answers.collectAsState()
        LaunchedEffect(dev.id) { NearbyHub.can.look(dev) }
        answers[dev.id]
    }
    if (ending) {
        EndFriendDialog(item.name, onDismiss) { actions.onEndFriend?.invoke() }
        return
    }
    AppSheet(onDismiss) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconTile(hubIcon(item), Modifier.size(48.dp))
            Spacer(Modifier.width(14.dp))
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(item.name, Modifier.semantics { heading() }, style = MaterialTheme.typography.titleLarge)
                (item.device?.let(::nearbyCodeLine) ?: item.machine?.displayHost)?.let {
                    Text(it, style = CodeTextStyle.ltr(), color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                StatusLine(item, status, waiting)
            }
        }
        Spacer(Modifier.height(20.dp))
        val columns = if (LocalDensity.current.fontScale < LARGE_TYPE) 3 else 2
        Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
            for (line in deviceTiles(actions, item.computer, item.name, item.device, answer, standOf(item.key.removePrefix("d:")), item.machine != null).chunked(columns)) Row(
                Modifier.height(IntrinsicSize.Min), horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                for (action in line) ActionTile(action, Modifier.weight(1f).fillMaxHeight()) {
                    if (action.blocked != null) Toast.makeText(context, action.blocked, Toast.LENGTH_SHORT).show()
                    else { onDismiss(); action.run() }
                }
                repeat(columns - line.size) { Spacer(Modifier.weight(1f)) }
            }
        }
        val rows = deviceRows(actions)
        if (rows.isNotEmpty()) HorizontalDivider(Modifier.padding(top = 16.dp, bottom = 8.dp), color = LocalAppTokens.current.hairline)
        for (action in rows) ActionRow(action) {
            if (action.title == END_FRIENDSHIP) ending = true
            else {
                onDismiss()
                action.run()
            }
        }
    }
}

@Composable
internal fun ActionTile(action: SheetAction, modifier: Modifier, onClick: () -> Unit) = Surface(
    onClick, modifier.heightIn(min = 88.dp).alpha(if (action.blocked != null) 0.4f else 1f)
        .tvFocus(MaterialTheme.shapes.medium).semantics {
            role = Role.Button
            if (action.blocked != null) { disabled(); stateDescription = action.blocked }
        },
    shape = MaterialTheme.shapes.medium, color = MaterialTheme.colorScheme.primaryContainer, contentColor = MaterialTheme.colorScheme.onSurface,
    border = hairlineBorder()
) {
    Column(
        Modifier.padding(horizontal = 6.dp, vertical = 12.dp), horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterVertically)
    ) {
        Icon(action.icon, contentDescription = null, modifier = Modifier.size(24.dp))
        Text(action.title, style = MaterialTheme.typography.labelMedium, textAlign = TextAlign.Center)
    }
}

@Composable
internal fun ActionRow(action: SheetAction, onClick: () -> Unit) {
    val color = if (action.danger) LocalAppTokens.current.danger else MaterialTheme.colorScheme.onSurface
    Row(
        Modifier.fillMaxWidth().alpha(if (action.blocked != null) 0.4f else 1f).tvFocus().clip(MaterialTheme.shapes.small)
            .clickable(role = Role.Button, onClick = onClick)
            .semantics { if (action.blocked != null) { disabled(); stateDescription = action.blocked } }
            .heightIn(min = 48.dp).padding(horizontal = 4.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        Icon(action.icon, contentDescription = null, tint = color, modifier = Modifier.size(20.dp))
        Text(action.title, style = MaterialTheme.typography.bodyLarge, color = color)
    }
}

@Composable
internal fun EndFriendDialog(name: String, onDismiss: () -> Unit, onEnd: () -> Unit) = AlertDialog(
    onDismissRequest = onDismiss,
    modifier = Modifier.dialogHairline(),
    containerColor = MaterialTheme.colorScheme.surfaceContainer,
    tonalElevation = 0.dp,
    shape = MaterialTheme.shapes.extraLarge,
    title = { Text("End friendship with $name?") },
    text = { Text("It will have to ask again to be your friend.") },
    dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    confirmButton = {
        TextButton(onClick = { onDismiss(); onEnd() }) { Text(END_FRIENDSHIP, color = LocalAppTokens.current.danger) }
    }
)
