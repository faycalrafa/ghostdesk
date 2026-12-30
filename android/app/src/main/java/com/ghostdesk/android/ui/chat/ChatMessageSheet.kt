package com.ghostdesk.android.ui.chat

import android.widget.Toast
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.Reply
import androidx.compose.material.icons.outlined.ContentCopy
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.DesktopWindows
import androidx.compose.material.icons.outlined.Download
import androidx.compose.material.icons.outlined.FolderShared
import androidx.compose.material.icons.outlined.Image
import androidx.compose.material.icons.outlined.InsertDriveFile
import androidx.compose.material.icons.outlined.PhotoCamera
import androidx.compose.material.icons.outlined.Screenshot
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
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
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.hub.ActionRow
import com.ghostdesk.android.ui.hub.ActionTile
import com.ghostdesk.android.ui.hub.SheetAction
import com.ghostdesk.android.ui.shell.AppSheet

internal val REACTIONS = listOf("👍", "❤️", "😂", "😮", "😢", "🙏")

/** The choices for one message; null means it does not apply. */
internal class MessageChoices(
    val mine: String = "", val react: ((String) -> Unit)? = null, val reply: (() -> Unit)? = null, val copy: (() -> Unit)? = null,
    val save: (() -> Unit)? = null, val delete: () -> Unit = {},
    /** What the tick of this message stands for, when it needs words. */
    val note: String? = null
)

@Composable
internal fun MessageSheet(choices: MessageChoices, onDismiss: () -> Unit) = AppSheet(onDismiss) {
    choices.note?.let {
        Text(it, Modifier.padding(bottom = 8.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    val react = choices.react
    if (react != null) Row(Modifier.fillMaxWidth().padding(bottom = 8.dp), horizontalArrangement = Arrangement.SpaceBetween) {
        for (emoji in REACTIONS) Box(
            Modifier.size(48.dp).tvFocus(CircleShape).clip(CircleShape)
                .background(if (emoji == choices.mine) MaterialTheme.colorScheme.primaryContainer else androidx.compose.ui.graphics.Color.Transparent)
                .toggleable(emoji == choices.mine, role = Role.Checkbox) { onDismiss(); react(if (it) emoji else "") },
            contentAlignment = Alignment.Center
        ) { Text(emoji, fontSize = 22.sp) }
    }
    val rows = listOfNotNull(
        choices.reply?.let { SheetAction("Reply", Icons.AutoMirrored.Outlined.Reply, run = it) },
        choices.copy?.let { SheetAction("Copy", Icons.Outlined.ContentCopy, run = it) },
        choices.save?.let { SheetAction("Save", Icons.Outlined.Download, run = it) },
        SheetAction("Delete", Icons.Outlined.DeleteOutline, danger = true, run = choices.delete)
    )
    for (action in rows) ActionRow(action) {
        onDismiss()
        action.run()
    }
}

@Composable
internal fun AttachSheet(
    onPhotos: () -> Unit, onCamera: () -> Unit, onFile: () -> Unit, asks: List<String>, onAsk: (String) -> Unit, why: Map<String, String> = emptyMap(), onDismiss: () -> Unit
) = AppSheet(onDismiss) {
    val context = LocalContext.current
    Text("Attach", Modifier.padding(bottom = 16.dp).semantics { heading() }, style = MaterialTheme.typography.titleLarge)
    val tiles = listOf(
        SheetAction("Photos", Icons.Outlined.Image, run = onPhotos), SheetAction("Camera", Icons.Outlined.PhotoCamera, run = onCamera),
        SheetAction("File", Icons.Outlined.InsertDriveFile, run = onFile)
    )
    Row(Modifier.height(IntrinsicSize.Min), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for (action in tiles) ActionTile(action, Modifier.weight(1f).fillMaxHeight()) { onDismiss(); action.run() }
    }
    val rows = listOf(
        "control" to SheetAction("Ask to control their computer", Icons.Outlined.DesktopWindows, blocked = why["control"]) { onAsk("control") },
        "screen" to SheetAction("Ask to see their screen", Icons.Outlined.Screenshot, blocked = why["screen"]) { onAsk("screen") },
        "folders" to SheetAction("Open their shared folders", Icons.Outlined.FolderShared, blocked = why["folders"]) { onAsk("folders") }
    ).filter { it.first in asks }.map { it.second }
    if (rows.isNotEmpty()) HorizontalDivider(Modifier.padding(top = 16.dp, bottom = 8.dp), color = LocalAppTokens.current.hairline)
    for (action in rows) ActionRow(action) {
        if (action.blocked != null) Toast.makeText(context, action.blocked, Toast.LENGTH_SHORT).show()
        else {
            onDismiss()
            action.run()
        }
    }
}

/** Whether a call of this contact rings. */
@Composable
internal fun CallsDialog(name: String, talk: ChatTalk, onSave: (ChatTalk) -> Unit, onDismiss: () -> Unit) {
    var chosen by remember { mutableStateOf(if (talk == ChatTalk.OFF) ChatTalk.OFF else ChatTalk.ASK) }
    AlertDialog(
        onDismissRequest = onDismiss,
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        title = { Text("Calls from $name") },
        text = {
            Column(Modifier.selectableGroup()) {
                for ((value, words) in listOf(ChatTalk.ASK to "Ring", ChatTalk.OFF to "Off")) Row(
                    Modifier.fillMaxWidth().tvFocus().heightIn(min = 48.dp).selectable(chosen == value, role = Role.RadioButton) { chosen = value },
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)
                ) {
                    RadioButton(chosen == value, null)
                    Text(words, style = MaterialTheme.typography.bodyLarge)
                }
            }
        },
        dismissButton = { TextButton(onClick = onDismiss, modifier = Modifier.tvFocus()) { Text("Cancel") } },
        confirmButton = { TextButton(onClick = { onDismiss(); onSave(chosen) }, modifier = Modifier.tvFocus()) { Text("Save") } }
    )
}

/** A question with a loss: cancel first. */
@Composable
internal fun LossDialog(title: String, text: String, confirm: String, onConfirm: () -> Unit, onDismiss: () -> Unit) = AlertDialog(
    onDismissRequest = onDismiss,
    modifier = Modifier.dialogHairline(),
    containerColor = MaterialTheme.colorScheme.surfaceContainer,
    tonalElevation = 0.dp,
    title = { Text(title) },
    text = { Text(text) },
    dismissButton = { TextButton(onClick = onDismiss, modifier = Modifier.tvFocus()) { Text("Cancel") } },
    confirmButton = {
        TextButton(onClick = { onDismiss(); onConfirm() }, modifier = Modifier.tvFocus()) { Text(confirm, color = LocalAppTokens.current.danger) }
    }
)
