package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.Chat
import androidx.compose.material.icons.outlined.Call
import androidx.compose.material.icons.outlined.PersonRemove
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.ui.settings.SettingSwitchRow
import com.ghostdesk.android.ui.shell.AppSheet
import com.ghostdesk.android.ui.shell.Avatar

/** A friend: their devices, and what counts for all of them. */
@Composable
internal fun PersonSheet(
    person: HubPerson, statuses: Map<String, MachineStatus>, waiting: Set<String>, actionsFor: (HubItem) -> HubActions,
    actions: PersonActions, onDismiss: () -> Unit
) {
    var device by remember { mutableStateOf<String?>(null) }
    var ending by remember { mutableStateOf(false) }
    person.items.find { it.key == device }?.let { item ->
        DeviceSheet(item, item.machine?.let { statuses[it.id] }, item.key in waiting, actionsFor(item), onDismiss)
        return
    }
    if (ending) {
        EndFriendDialog(person.name, onDismiss, actions.onEnd)
        return
    }
    AppSheet(onDismiss) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Avatar(person.name, null, 48.dp, person = person.key)
            Spacer(Modifier.width(14.dp))
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(person.name, Modifier.semantics { heading() }, style = MaterialTheme.typography.titleLarge)
                PersonLine(person.online, personStatus(person, false))
            }
        }
        if (person.old) Text(
            "Update the app on ${person.name}'s device.", Modifier.padding(top = 12.dp),
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        Spacer(Modifier.height(20.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            val tiles = listOfNotNull(
                SheetAction("Call", Icons.Outlined.Call, run = actions.onCall).takeIf { !person.old },
                SheetAction("Chat", Icons.AutoMirrored.Outlined.Chat, run = actions.onChat)
            )
            for (tile in tiles) ActionTile(tile, Modifier.weight(1f)) {
                onDismiss()
                tile.run()
            }
        }
        Text(
            "Devices", Modifier.padding(start = 4.dp, top = 16.dp, bottom = 4.dp).semantics { heading() },
            style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        for (item in person.items) {
            val state = if (item.device != null) "Online" else "Offline"
            ActionRow(SheetAction("${item.name} · $state", hubIcon(item)) {}) { device = item.key }
        }
        HorizontalDivider(Modifier.padding(vertical = 8.dp), color = LocalAppTokens.current.hairline)
        SettingSwitchRow("May control my devices without asking", checked = person.remote, onCheckedChange = actions.onControl)
        ActionRow(SheetAction("Remove friend", Icons.Outlined.PersonRemove, danger = true) {}) { ending = true }
    }
}
