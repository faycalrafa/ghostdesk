package com.ghostdesk.android.ui.settings

import android.content.ClipData
import android.content.ClipboardManager
import android.os.Build
import android.os.PersistableBundle
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.Dns
import androidx.compose.material.icons.outlined.PersonAdd
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.master.ServerInvite
import com.ghostdesk.android.master.ServerPeople
import com.ghostdesk.android.master.ServerPerson
import com.ghostdesk.android.master.ServerState
import com.ghostdesk.android.master.buildServerInviteLink
import com.ghostdesk.android.master.formatServerBytes
import com.ghostdesk.android.master.isServerOwnerRole
import com.ghostdesk.android.master.serverLimitDate
import com.ghostdesk.android.master.serverRowTitle
import com.ghostdesk.android.master.serverStateLabel
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.hub.ActionRow
import com.ghostdesk.android.ui.hub.SheetAction
import com.ghostdesk.android.ui.qr.QrPicture
import com.ghostdesk.android.ui.shell.AppSheet
import com.ghostdesk.android.ui.shell.IconTile

@Composable
internal fun ServerSheet(
    server: ServerState,
    people: ServerPeople?,
    loading: Boolean,
    error: String?,
    invite: Pair<String, Long>?,
    nameOf: (String) -> String = { it.take(8) },
    onToggleFriends: (Boolean) -> Unit,
    onCreateInvite: (Int, Int) -> Unit,
    onUninvite: (String) -> Unit,
    onRemovePerson: (String) -> Unit,
    onRemoveServer: () -> Unit,
    onDismiss: () -> Unit
) {
    var confirmingRemove by remember { mutableStateOf(false) }
    var inviteOpen by remember { mutableStateOf(false) }
    var usesText by remember { mutableStateOf("1") }
    var daysText by remember { mutableStateOf("7") }
    val context = LocalContext.current

    if (confirmingRemove) {
        AlertDialog(
            onDismissRequest = { confirmingRemove = false },
            modifier = Modifier.dialogHairline(),
            containerColor = MaterialTheme.colorScheme.surfaceContainer,
            tonalElevation = 0.dp,
            shape = MaterialTheme.shapes.extraLarge,
            title = { Text("Remove ${server.id}?") },
            text = { Text("This device will stop using this server.") },
            dismissButton = { TextButton(onClick = { confirmingRemove = false }) { Text("Cancel") } },
            confirmButton = {
                TextButton(onClick = { confirmingRemove = false; onDismiss(); onRemoveServer() }) {
                    Text("Remove", color = LocalAppTokens.current.danger)
                }
            }
        )
        return
    }

    AppSheet(onDismiss) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconTile(Icons.Outlined.Dns, Modifier.size(48.dp))
            Spacer(Modifier.width(14.dp))
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(serverRowTitle(server), Modifier.semantics { heading() }, style = MaterialTheme.typography.titleLarge)
                Text(serverStateLabel(server), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
        if (people != null && people.limit > 0L) {
            Spacer(Modifier.height(12.dp))
            Text(
                "${formatServerBytes(people.bytes)} of ${formatServerBytes(people.limit)} this month",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurface
            )
        }
        Spacer(Modifier.height(12.dp))
        CardLine()
        SettingSwitchRow(
            title = "My friends may use it",
            checked = server.friends,
            onCheckedChange = onToggleFriends
        )
        if (error != null) {
            Text(error, Modifier.padding(vertical = 8.dp), style = MaterialTheme.typography.bodySmall, color = LocalAppTokens.current.danger)
        } else if (loading && people == null) {
            Text("Loading people…", Modifier.padding(vertical = 8.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        val canManage = isServerOwnerRole(server.role) || people != null
        val allPeople = people?.let { it.own + it.friends + it.guests }.orEmpty()
        if (allPeople.isNotEmpty()) {
            CardLine()
            Spacer(Modifier.height(8.dp))
            Text("People", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            for (person in allPeople) {
                PersonUsageRow(person, nameOf(person.device), removable = person.group != "Own") { onRemovePerson(person.device) }
            }
        }
        if (canManage) {
            CardLine()
            ActionRow(SheetAction("Invite somebody", Icons.Outlined.PersonAdd) {}, onClick = { inviteOpen = !inviteOpen })
            if (inviteOpen) {
                val uses = usesText.toIntOrNull()
                val days = daysText.toIntOrNull()
                val valid = uses in 1..50 && days in 1..90
                Column(Modifier.padding(vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        OutlinedTextField(
                            value = usesText, onValueChange = { usesText = it.filter(Char::isDigit).take(2) },
                            label = { Text("Uses") }, singleLine = true, modifier = Modifier.weight(1f),
                            shape = MaterialTheme.shapes.medium
                        )
                        OutlinedTextField(
                            value = daysText, onValueChange = { daysText = it.filter(Char::isDigit).take(2) },
                            label = { Text("Days") }, singleLine = true, modifier = Modifier.weight(1f),
                            shape = MaterialTheme.shapes.medium
                        )
                    }
                    Button(
                        onClick = { if (uses != null && days != null) onCreateInvite(uses, days) },
                        enabled = valid,
                        modifier = Modifier.heightIn(min = 48.dp).tvFocus(MaterialTheme.shapes.small),
                        shape = MaterialTheme.shapes.small
                    ) { Text("Create invite") }
                    if (invite != null) {
                        val link = buildServerInviteLink(server.url, invite.first)
                        Column(
                            Modifier.fillMaxWidth().padding(top = 8.dp),
                            horizontalAlignment = Alignment.CenterHorizontally,
                            verticalArrangement = Arrangement.spacedBy(8.dp)
                        ) {
                            QrPicture(link, "QR code to add ${server.id}")
                            Text(link, style = CodeTextStyle, color = MaterialTheme.colorScheme.onSurfaceVariant)
                            TextButton(
                                onClick = {
                                    val clip = ClipData.newPlainText("Server link", link)
                                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                                        clip.description.extras = PersistableBundle().apply { putBoolean("android.content.extra.IS_SENSITIVE", true) }
                                    }
                                    context.getSystemService(ClipboardManager::class.java)?.setPrimaryClip(clip)
                                },
                                modifier = Modifier.heightIn(min = 48.dp).tvFocus(MaterialTheme.shapes.small),
                                shape = MaterialTheme.shapes.small
                            ) { Text("Copy") }
                        }
                    }
                }
            }
            for (inv in people?.invites.orEmpty()) {
                InviteUsageRow(inv) { onUninvite(inv.code) }
            }
        }
        CardLine()
        Spacer(Modifier.height(4.dp))
        ActionRow(SheetAction("Remove ${server.id}", Icons.Outlined.DeleteOutline, danger = true) {}, onClick = { confirmingRemove = true })
    }
}

@Composable
private fun PersonUsageRow(person: ServerPerson, name: String, removable: Boolean, onRemove: () -> Unit) {
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(name, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurface)
            Text(
                "${person.group} · ${formatServerBytes(person.bytes)}",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        if (removable) IconButton(onClick = onRemove, modifier = Modifier.tvFocus()) {
            Icon(Icons.Outlined.DeleteOutline, contentDescription = "Remove $name", tint = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

@Composable
private fun InviteUsageRow(invite: ServerInvite, onUninvite: () -> Unit) {
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(invite.code, style = CodeTextStyle, color = MaterialTheme.colorScheme.onSurface)
            val till = if (invite.till > 0L) " · until ${serverLimitDate(invite.till)}" else ""
            Text("${invite.left} left$till", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        IconButton(onClick = onUninvite, modifier = Modifier.tvFocus()) {
            Icon(Icons.Outlined.DeleteOutline, contentDescription = "Remove invite ${invite.code}", tint = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}
