package com.ghostdesk.android.ui.folders

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Description
import androidx.compose.material.icons.outlined.Folder
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.TransferStateStore
import com.ghostdesk.android.folders.FolderEntry
import com.ghostdesk.android.folders.ShareLevel
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.appSwitchColors
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.tvFocus
import java.text.DateFormat
import java.util.Date
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch

/** Folder work asks Android and writes files, and outlives the screen that began it. */
internal val folderIo = CoroutineScope(SupervisorJob() + Dispatchers.IO)

internal fun CoroutineScope.launchWork(action: () -> Unit) { launch { action() } }
internal fun CoroutineScope.launchRefresh() = launchWork { NearbyHub.folders.refresh() }

/** A name from another device, without what could reorder or hide text. */
internal fun shownText(name: String): String =
    name.filterNot { it.isISOControl() || Character.getType(it) == Character.FORMAT.toInt() }

private val PLAYABLE = setOf("mp4", "mkv", "webm", "mov", "mp3", "m4a", "ogg", "flac", "wav", "jpg", "jpeg", "png", "webp", "gif")

internal fun playable(name: String): Boolean = name.substringAfterLast('.', "").lowercase() in PLAYABLE

internal fun folderWhy(word: String): String = when (word) {
    "permission" -> "This is not allowed here."
    "missing" -> "It is not there any more."
    "exists" -> "That name is taken, or the folder is not empty."
    "space" -> "Not enough free space."
    "name" -> "That name cannot be used."
    "busy" -> "A transfer is already running."
    "many" -> "There are too many items."
    else -> "The disk or the connection failed."
}

internal fun levelWord(level: ShareLevel) = when (level) {
    ShareLevel.READ -> "Download only"
    ShareLevel.ADD -> "Download and upload"
    ShareLevel.FULL -> "Full"
}

private fun levelHint(level: ShareLevel) = when (level) {
    ShareLevel.READ -> "They can look and download. Nothing here changes."
    ShareLevel.ADD -> "They can also send files and make folders. Nothing is replaced or removed."
    ShareLevel.FULL -> "They can also rename, replace and delete."
}

/** A name of one file or folder; the other device checks it again. */
internal fun nameOk(name: String) =
    name.isNotEmpty() && name != "." && name != ".." && name.none { it == '/' || it.isISOControl() }

/**
 * One file or folder. [onRename], [onDownload] and [onDelete] are null when not allowed; [onLongClick] is null
 * when it cannot be selected.
 */
@OptIn(ExperimentalFoundationApi::class)
@Composable
internal fun EntryRow(
    entry: FolderEntry, selected: Boolean, selecting: Boolean, onClick: () -> Unit, onLongClick: (() -> Unit)?,
    onDownload: (() -> Unit)?, onRename: (() -> Unit)?, onDelete: (() -> Unit)?, onPlay: (() -> Unit)? = null,
    /** Beside its size and date. */
    note: String? = null
) {
    var menu by remember { mutableStateOf(false) }
    val about = listOfNotNull(
        if (entry.dir) "Folder" else TransferStateStore.formatBytes(entry.size),
        entry.mtime.takeIf { it > 0 }?.let { DateFormat.getDateInstance(DateFormat.MEDIUM).format(Date(it * 1000)) }, note
    ).joinToString(" · ")
    ListItem(
        modifier = Modifier.combinedClickable(onClick = onClick, onLongClick = onLongClick, onLongClickLabel = "Select")
            .semantics { if (selecting) this.selected = selected },
        leadingContent = {
            if (selecting && onLongClick != null) Checkbox(checked = selected, onCheckedChange = null)
            else Icon(if (entry.dir) Icons.Outlined.Folder else Icons.Outlined.Description, contentDescription = null)
        },
        headlineContent = { Text(shownText(entry.name)) },
        supportingContent = { Text(about) },
        trailingContent = if (selecting || onPlay == null && onDownload == null && onRename == null && onDelete == null) null else ({
            IconButton(onClick = { menu = true }) {
                Icon(Icons.Outlined.MoreVert, contentDescription = "Options for ${shownText(entry.name)}")
            }
            DropdownMenu(menu, { menu = false }, containerColor = MaterialTheme.colorScheme.surfaceContainerHigh) {
                for ((text, action) in listOf("Play" to onPlay, "Download" to onDownload, "Rename" to onRename, "Delete" to onDelete)) {
                    if (action != null) DropdownMenuItem(text = { Text(text) }, onClick = { menu = false; action() })
                }
            }
        })
    )
}

@Composable
internal fun FolderDialog(
    title: String, confirm: String, enabled: Boolean, onConfirm: () -> Unit, onDismiss: () -> Unit, danger: Boolean = false,
    body: @Composable () -> Unit
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        title = { Text(title) },
        text = body,
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
        confirmButton = { TextButton(enabled = enabled, onClick = { onDismiss(); onConfirm() }) {
                Text(confirm, color = if (danger) LocalAppTokens.current.danger else Color.Unspecified)
            }
        }
    )
}

@Composable
internal fun NameDialog(title: String, value: String, onName: (String) -> Unit, onDismiss: () -> Unit) {
    var name by remember { mutableStateOf(value) }
    FolderDialog(title, "Save", nameOk(name), { if (name != value) onName(name) }, onDismiss) {
        OutlinedTextField(name, { name = it }, label = { Text("Name") }, singleLine = true)
    }
}

/** Names what goes; more than one file, or a folder, needs a second tick. */
@Composable
internal fun DeleteDialog(entries: List<FolderEntry>, onDelete: () -> Unit, onDismiss: () -> Unit) {
    val twice = entries.size > 1 || entries.any { it.dir }
    var sure by remember { mutableStateOf(false) }
    FolderDialog("Delete these?", "Delete", !twice || sure, onDelete, onDismiss) {
        Column(Modifier.verticalScroll(rememberScrollState())) {
            for (entry in entries) Text(shownText(entry.name) + if (entry.dir) " (Folder)" else "")
            if (twice) Row(
                Modifier.fillMaxWidth().toggleable(sure, role = Role.Checkbox) { sure = it }.heightIn(min = 48.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Checkbox(checked = sure, onCheckedChange = null)
                Spacer(Modifier.width(12.dp))
                Text("I understand that they are deleted for good.")
            }
        }
    }
}

@Composable
private fun Heading(text: String) =
    Text(text, style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)

@Composable
private fun ChoiceText(title: String, hint: String? = null) = Column {
    Text(title, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurface)
    if (hint != null) Text(hint, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

@Composable
internal fun LevelChoice(level: ShareLevel, onChoose: (ShareLevel) -> Unit) {
    Column {
        Heading("What they may do")
        for (choice in ShareLevel.entries) {
            Row(
                Modifier.fillMaxWidth().selectable(level == choice, role = Role.RadioButton) { onChoose(choice) }
                    .tvFocus().heightIn(min = 56.dp).padding(vertical = 6.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                RadioButton(selected = level == choice, onClick = null)
                Spacer(Modifier.width(12.dp))
                ChoiceText(levelWord(choice), levelHint(choice))
            }
        }
    }
}

/** [devices] are ids with their names: own devices and friends. */
@Composable
internal fun DeviceSwitches(devices: List<Pair<String, String>>, ticked: List<String>, onChange: (List<String>) -> Unit) {
    val on = devices.map { it.first }.filter { it in ticked }
    Column {
        Heading("Who can see it")
        if (on.isEmpty() && devices.isNotEmpty()) {
            Text("Nobody can see this yet", style = MaterialTheme.typography.bodySmall, color = LocalAppTokens.current.warning)
        }
        for ((id, name) in devices) {
            Row(
                Modifier.fillMaxWidth()
                    .toggleable(id in on, role = Role.Switch) { onChange(if (it) on + id else on - id) }
                    .tvFocus().heightIn(min = 56.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(Modifier.weight(1f)) { ChoiceText(shownText(name)) }
                Switch(checked = id in on, onCheckedChange = null, colors = appSwitchColors())
            }
        }
        if (devices.isEmpty()) Text("No paired devices or friends yet.", style = MaterialTheme.typography.bodySmall)
    }
}
