package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.nearbyCodeLine
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.ui.shell.AppSheet

/** What can be done with another person's computer. Closing it while it waits takes the request back. */
@Composable
fun StrangerSheet(
    item: HubItem, waiting: Boolean, onSendFiles: () -> Unit, onAsk: () -> Unit, onCancel: () -> Unit, onDismiss: () -> Unit,
    onAddFriend: (() -> Unit)? = null, onChat: (() -> Unit)? = null
) {
    AppSheet(onDismiss) { StrangerContent(item, waiting, onSendFiles, onAsk, onAddFriend, onChat, onCancel) }
}

@Composable
internal fun StrangerContent(
    item: HubItem, waiting: Boolean, onSendFiles: () -> Unit, onAsk: () -> Unit, onAddFriend: (() -> Unit)? = null,
    onChat: (() -> Unit)? = null, onCancel: () -> Unit
) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(bottom = 8.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        Column {
            Text(item.name, style = MaterialTheme.typography.titleLarge, color = MaterialTheme.colorScheme.onSurface)
            item.device?.let {
                Text(nearbyCodeLine(it), style = CodeTextStyle, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
        val button = Modifier.fillMaxWidth().heightIn(min = 48.dp)
        if (waiting) {
            Text(
                text = "Waiting for ${hubOwner(item)} to allow it…",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurface,
                modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite }
            )
            LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
            OutlinedButton(onClick = onCancel, modifier = button, shape = MaterialTheme.shapes.small, border = hairlineBorder()) {
                Text("Cancel")
            }
        } else {
            Button(onClick = onSendFiles, modifier = button, shape = MaterialTheme.shapes.small) { Text("Send files") }
            if (item.computer) {
                OutlinedButton(onClick = onAsk, modifier = button, shape = MaterialTheme.shapes.small, border = hairlineBorder()) {
                    Text("Ask to connect")
                }
            }
            if (onChat != null) {
                OutlinedButton(onClick = onChat, modifier = button, shape = MaterialTheme.shapes.small, border = hairlineBorder()) {
                    Text("Chat")
                }
            }
            if (onAddFriend != null) {
                OutlinedButton(onClick = onAddFriend, modifier = button, shape = MaterialTheme.shapes.small, border = hairlineBorder()) {
                    Text("Add friend")
                }
            }
        }
    }
}
