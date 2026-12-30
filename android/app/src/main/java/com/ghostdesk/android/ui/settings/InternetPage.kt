package com.ghostdesk.android.ui.settings

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Dns
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.reach.netRelayUrl
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine

internal fun netStateLine(state: String): String = when (state) {
    "ready" -> "Ready"
    "starting" -> "Connecting…"
    else -> "No connection"
}

/** The relays as typed, one per line; null when one of them is not a relay address. */
internal fun netRelayLines(text: String): List<String>? =
    text.lines().map { it.trim() }.filter { it.isNotEmpty() }.takeIf { lines -> lines.size <= 8 && lines.all(::netRelayUrl) }

@Composable
internal fun InternetPage(
    settings: AppSettings, account: String?, ownCode: String, onUpdate: SettingsUpdate, onOpenServers: () -> Unit = {}
) {
    val state by NearbyHub.net.state.collectAsState()
    val masterState by NearbyHub.net.masterState.collectAsState()
    SettingsCard {
        SettingSwitchRow(
            title = "Reach me over the internet",
            subtitle = "People who know your username and device code can find this device. They can then learn its " +
                "internet address. No account and no server of ours is used.",
            checked = settings.internet,
            onCheckedChange = { checked -> onUpdate { it.copy(internet = checked) } }
        )
        if (account == null) {
            CardLine()
            Text("Set a username and passkey first.", Modifier.padding(vertical = 12.dp), style = MaterialTheme.typography.bodyMedium)
        }
    }
    PageRow(Icons.Outlined.Dns, "Servers", onOpenServers) { RowLine(serversSummary(masterState.servers)) }
    if (!settings.internet) return
    if (account != null) SettingsCard {
        Text(netStateLine(state.state), Modifier.padding(vertical = 12.dp), style = MaterialTheme.typography.bodyLarge)
        CardLine()
        val context = LocalContext.current
        Row(Modifier.fillMaxWidth().heightIn(min = 64.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f).padding(vertical = 8.dp)) {
                Text(nearbyPlain(account), style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurface)
                Text(ownCode, style = CodeTextStyle.ltr(), color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            TextButton(
                onClick = {
                    context.getSystemService(ClipboardManager::class.java)
                        ?.setPrimaryClip(ClipData.newPlainText("Code", "$account $ownCode"))
                },
                modifier = Modifier.tvFocus(), shape = MaterialTheme.shapes.small
            ) { Text("Copy") }
        }
    }
    Relays(settings.internetRelays.ifEmpty { state.relayList }, onUpdate)
}

@Composable
private fun Relays(list: List<String>, onUpdate: SettingsUpdate) = SettingsCard {
    var open by rememberSaveable { mutableStateOf(false) }
    if (!open) {
        TextButton(onClick = { open = true }, modifier = Modifier.tvFocus(), shape = MaterialTheme.shapes.small) { Text("More") }
        return@SettingsCard
    }
    var typed by rememberSaveable { mutableStateOf<String?>(null) }
    var wrong by remember { mutableStateOf(false) }
    Column(Modifier.padding(vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        OutlinedTextField(
            value = typed ?: list.joinToString("\n"),
            onValueChange = {
                typed = it
                wrong = false
            },
            modifier = Modifier.fillMaxWidth(), label = { Text("Relays, one per line") }, minLines = 3, isError = wrong,
            supportingText = if (wrong) { { Text("This is not a relay address.") } } else null,
            textStyle = CodeTextStyle.copy(color = MaterialTheme.colorScheme.onSurface), shape = MaterialTheme.shapes.medium
        )
        Button(
            onClick = {
                val relays = netRelayLines(typed.orEmpty())
                if (relays == null) wrong = true
                else {
                    onUpdate { it.copy(internetRelays = relays) }
                    typed = null
                }
            },
            enabled = typed != null, modifier = Modifier.tvFocus(), shape = MaterialTheme.shapes.small
        ) { Text("Save") }
        TextButton(
            onClick = {
                onUpdate { it.copy(internetRelays = emptyList()) }
                typed = null
                wrong = false
            },
            modifier = Modifier.tvFocus(), shape = MaterialTheme.shapes.small
        ) { Text("Use the usual ones") }
    }
}
