package com.ghostdesk.android.ui.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Dns
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.master.*
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

internal val pendingServerLink = MutableStateFlow<String?>(null)

internal const val SERVER_ADD_BODY =
    "This server will see your internet address and which of your devices and friends you connect to. It cannot read anything."

internal val SERVER_SEES_PARAGRAPHS = listOf(
    "Your server can see the internet address and the device ID of every connected device; which devices send each other a knock or leave a message; which addresses use the relay, when, for how long and how many bytes. With the owner's list it also knows which devices are yours and which are friends'.",
    "It cannot see names, messages, files, screens, sound, or what a connection is used for.",
    "It keeps the list of allowed devices, this month's and last month's byte counts, and sealed messages for up to 48 hours.",
    "Its log has none of this: no addresses, no device IDs, no names."
)

internal fun serversSummary(servers: List<ServerState>): String = when {
    servers.isEmpty() -> "No server yet"
    servers.size == 1 -> "1 server · ${serverStateLabel(servers.first())}"
    else -> "${servers.count { it.state == "up" }} of ${servers.size} connected"
}

@Composable
internal fun ServersRoutePage(onScanQr: () -> Unit, onMessage: (String) -> Unit) {
    val masterState by NearbyHub.net.masterState.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val nameOf: (String) -> String = remember(friends, paired) {
        { id ->
            friends.firstOrNull { it.person == id || it.id == id || it.card?.id == id || id in it.card?.devices.orEmpty() }?.name
                ?: paired.firstOrNull { it.id == id }?.name
                ?: id.take(8)
        }
    }
    ServersPage(
        servers = masterState.servers,
        friendName = nameOf,
        onScanQr = onScanQr,
        onToggleFriends = { id, on -> NearbyHub.net.masters.serverFriends(id, on) },
        onRemove = { id -> NearbyHub.net.masters.serverRemove(id) },
        onCmd = { id, json, expect -> NearbyHub.net.masters.serverCmd(id, json, expect) },
        onMessage = onMessage
    )
}

@Composable
internal fun ServersPage(
    servers: List<ServerState>,
    friendName: (String) -> String,
    onScanQr: () -> Unit,
    onToggleFriends: (String, Boolean) -> Unit,
    onRemove: (String) -> Unit,
    onCmd: (String, String, String?) -> Result<String>,
    onMessage: (String) -> Unit
) {
    var adding by remember { mutableStateOf(false) }
    var openId by remember { mutableStateOf<String?>(null) }
    var people by remember { mutableStateOf<ServerPeople?>(null) }
    var loading by remember { mutableStateOf(false) }
    var sheetError by remember { mutableStateOf<String?>(null) }
    var invite by remember { mutableStateOf<Pair<String, Long>?>(null) }
    val scope = rememberCoroutineScope()

    fun loadPeople(id: String) {
        loading = true
        sheetError = null
        scope.launch {
            val res = withContext(Dispatchers.IO) { onCmd(id, buildPeopleCmd(), "people") }
            loading = false
            res.onSuccess { raw -> people = parseServerPeople(raw) }
                .onFailure { sheetError = it.message ?: "Could not load people." }
        }
    }

    LaunchedEffect(openId) {
        people = null
        invite = null
        sheetError = null
        openId?.let(::loadPeople)
    }

    if (servers.isEmpty()) {
        GhostState(
            GhostMood.CALM, "No server yet", "Without one, some networks allow messages only.",
            Modifier.fillMaxWidth().padding(vertical = 16.dp)
        ) {
            Button(
                { adding = true }, Modifier.heightIn(min = 48.dp).tvFocus(MaterialTheme.shapes.small),
                shape = MaterialTheme.shapes.small
            ) { Text("Add a server") }
        }
    } else {
        for (server in servers) {
            val warns = server.state == "private" || server.state == "month"
            PageRow(
                Icons.Outlined.Dns, serverRowTitle(server), if (isOwnedServer(server)) ({ openId = server.id }) else null,
                tint = if (warns) LocalAppTokens.current.warning else MaterialTheme.colorScheme.onSurface
            ) {
                RowLine(
                    serverStateLabel(server),
                    if (warns) LocalAppTokens.current.warning else MaterialTheme.colorScheme.onSurfaceVariant
                )
                if (server.by.isNotEmpty()) RowLine("From ${friendName(server.by)}")
            }
        }
        Button(
            { adding = true }, Modifier.heightIn(min = 48.dp).tvFocus(MaterialTheme.shapes.small),
            shape = MaterialTheme.shapes.small
        ) { Text("Add a server") }
    }

    SettingsCard {
        Column(Modifier.padding(vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("What a server sees", Modifier.semantics { heading() }, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurface)
            for (paragraph in SERVER_SEES_PARAGRAPHS) Text(paragraph, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }

    if (adding) AddServerDialog(onScanQr = { adding = false; onScanQr() }, onDismiss = { adding = false }) { link ->
        adding = false
        pendingServerLink.value = link
    }

    val openServer = openId?.let { id -> servers.firstOrNull { it.id == id && isOwnedServer(it) } }
    if (openServer != null) ServerSheet(
        server = openServer, people = people, loading = loading, error = sheetError, invite = invite,
        nameOf = friendName,
        onToggleFriends = { onToggleFriends(openServer.id, it) },
        onCreateInvite = { uses, days ->
            scope.launch {
                val res = withContext(Dispatchers.IO) { onCmd(openServer.id, buildInviteCmd(uses, days), "invite") }
                res.onSuccess { raw -> invite = parseServerInvite(raw); loadPeople(openServer.id) }
                    .onFailure { sheetError = it.message ?: "Could not create invite." }
            }
        },
        onUninvite = { code ->
            scope.launch {
                withContext(Dispatchers.IO) { onCmd(openServer.id, buildUninviteCmd(code), null) }
                loadPeople(openServer.id)
            }
        },
        onRemovePerson = { dev ->
            scope.launch {
                withContext(Dispatchers.IO) { onCmd(openServer.id, buildRemoveCmd(dev), null) }
                loadPeople(openServer.id)
            }
        },
        onRemoveServer = { onRemove(openServer.id); onMessage("Removed ${openServer.id}") },
        onDismiss = { openId = null }
    )
}

@Composable
private fun AddServerDialog(onScanQr: () -> Unit, onDismiss: () -> Unit, onLink: (String) -> Unit) {
    var typed by remember { mutableStateOf("") }
    var invalid by remember { mutableStateOf(false) }
    AlertDialog(
        onDismissRequest = onDismiss,
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        title = { Text("Add a server") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(
                    value = typed,
                    onValueChange = { typed = it; invalid = false },
                    label = { Text("Server link") },
                    singleLine = true,
                    isError = invalid,
                    supportingText = if (invalid) { { Text("This is not a server link.") } } else null,
                    textStyle = CodeTextStyle.copy(color = MaterialTheme.colorScheme.onSurface),
                    shape = MaterialTheme.shapes.medium
                )
                TextButton(onClick = onScanQr, modifier = Modifier.tvFocus(), shape = MaterialTheme.shapes.small) {
                    Text("Scan QR code")
                }
            }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
        confirmButton = {
            TextButton(onClick = {
                val link = typed.trim()
                if (isServerLink(link)) onLink(link) else invalid = true
            }) { Text("Continue") }
        }
    )
}

@Composable
internal fun ServerLinkQuestion(allowPrivate: Boolean = false, onAdd: (String) -> Result<String>, onDone: (String) -> Unit) {
    val raw by pendingServerLink.collectAsState()
    val link = raw ?: return
    val entry = remember(link, allowPrivate) { parseServerLink(link, allowPrivate) }
    if (entry == null) {
        LaunchedEffect(link) {
            pendingServerLink.value = null
            onDone("This is not a valid server link.")
        }
        return
    }
    AlertDialog(
        onDismissRequest = { pendingServerLink.value = null },
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        title = { Text("Add ${serverHostOf(entry.signalUrl)}?") },
        text = { Text(SERVER_ADD_BODY) },
        dismissButton = { TextButton(onClick = { pendingServerLink.value = null }) { Text("Cancel") } },
        confirmButton = {
            TextButton(onClick = {
                pendingServerLink.value = null
                onAdd(link).onSuccess { onDone("Added ${entry.id}") }
                    .onFailure { onDone(it.message ?: "Could not add server.") }
            }) { Text("Add server") }
        }
    )
}
