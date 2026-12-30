package com.ghostdesk.android.ui.hub

import android.content.ClipData
import android.content.ClipboardManager
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.ContentCopy
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.ownAdvertisedIps
import com.ghostdesk.android.nearby.ownTailnetAddress
import com.ghostdesk.android.nearby.waysOf
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.settings.CardLine
import com.ghostdesk.android.ui.settings.SettingsCard
import com.ghostdesk.android.ui.shell.PageBar
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

@Composable
fun ConnectionPage(target: String, onBack: () -> Unit, say: (String) -> Unit = {}) {
    val context = LocalContext.current
    val devices by NearbyHub.devices.collectAsState()
    val answers by NearbyHub.can.answers.collectAsState()
    val netState by NearbyHub.net.state.collectAsState()
    val masterState by NearbyHub.net.masterState.collectAsState()
    val threads by NearbyHub.chat.threads.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()

    val isChat = target.startsWith("c:")
    val key = target.removePrefix("c:").removePrefix("d:")
    val thread = if (isChat) threads.find { it.id == key || key in it.ids } else null
    val targetIds = if (isChat) (thread?.devices?.ifEmpty { listOf(key) } ?: listOf(key)) else listOf(key)
    val matchingDevices = targetIds.mapNotNull { id -> devices.find { it.id == id } }
    val nodeNames = remember(devices) { devices.filter { d -> d.routes.any { it.via.isEmpty() } && d.paired }.map { it.name } }
    val context0 = context.applicationContext
    val ownIps by produceState(emptyList<String>(), devices) {
        value = withContext(Dispatchers.IO) { (ownAdvertisedIps(context0) + listOfNotNull(ownTailnetAddress(context0)?.hostAddress)).distinct() }
    }
    val live by NearbyHub.live.state.collectAsState()
    val liveView by NearbyHub.live.view.collectAsState()
    fun media(id: String): String? = liveView.relay?.takeIf { live.live && live.device == id }?.let { if (it.isEmpty()) "Direct" else "Through a relay at $it" }
    val knocked by NearbyHub.net.knocked.collectAsState()
    val limit by NearbyHub.net.relayLimit.collectAsState()
    fun away(id: String, name: String) = blockedWhy(Feature.LIVE, nearbyPlain(name), false, null, null, reach = standOf(id in knocked, limit).reach, date = standOf(id in knocked, limit).date)

    LaunchedEffect(targetIds, matchingDevices.map { it.id }) {
        while (true) {
            matchingDevices.forEach { NearbyHub.can.look(it) }
            delay(60_000L)
        }
    }

    var netWays by remember { mutableStateOf<Map<String, Pair<String, Long>>>(emptyMap()) }
    LaunchedEffect(matchingDevices) {
        netWays = withContext(Dispatchers.IO) {
            matchingDevices.mapNotNull { d -> NearbyHub.net.way(d.id)?.let { d.id to it } }.toMap()
        }
    }

    val title = when {
        isChat -> thread?.name?.ifEmpty { null } ?: friends.find { it.id == key }?.name ?: "Info"
        else -> matchingDevices.firstOrNull()?.name ?: paired.find { it.id == key }?.name ?: friends.find { it.id == key }?.name ?: "Connection"
    }

    val groups = if (isChat) {
        if (targetIds.isEmpty()) emptyList()
        else targetIds.map { id ->
            val dev = devices.find { it.id == id }
            val ans = answers[id]
            val ways = if (dev != null) waysOf(dev, ans, netWays[id]) else emptyList()
            val label = dev?.name ?: friends.find { it.id == id }?.name ?: paired.find { it.id == id }?.name ?: "Device"
            connectionFacts(dev, ways, ans, netState, nodeNames, ownIps, title = label, masters = masterState, mediaPath = media(id), awayReason = away(id, label))
        }
    } else {
        val dev = matchingDevices.firstOrNull()
        val ans = answers[key]
        val ways = if (dev != null) waysOf(dev, ans, netWays[key]) else emptyList()
        listOf(connectionFacts(dev, ways, ans, netState, nodeNames, ownIps, title = title, masters = masterState, mediaPath = media(key), awayReason = away(key, title)))
    }

    val copyText = groups.joinToString("\n\n") { g -> if (groups.size > 1) "${g.title}\n${connectionText(g)}" else connectionText(g) }

    ConnectionView(title = if (isChat) "Info" else "Connection", groups = groups, onBack = onBack, onCopy = {
        context.getSystemService(ClipboardManager::class.java)?.setPrimaryClip(ClipData.newPlainText("Connection", copyText))
        say("Copied")
    })
}

@Composable
internal fun ConnectionView(
    title: String,
    groups: List<ConnectionFacts>,
    onBack: () -> Unit,
    onCopy: () -> Unit
) {
    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            PageBar(title, onBack) {
                IconButton(onCopy, Modifier.tvFocus()) {
                    Icon(Icons.Outlined.ContentCopy, contentDescription = "Copy")
                }
            }
        }
    ) { padding ->
        if (groups.isEmpty()) {
            GhostState(GhostMood.CALM, "Nothing known yet", "Connect to this device to see details.", Modifier.fillMaxSize().padding(padding))
            return@Scaffold
        }
        SelectionContainer {
            Column(
                Modifier.fillMaxSize().padding(padding).verticalScroll(rememberScrollState()).padding(horizontal = 16.dp, vertical = 12.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                for (facts in groups) {
                    if (groups.size > 1) {
                        Text(facts.title, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurface)
                    }
                    if (facts.now.isNotEmpty()) FactsSection("Now", facts.now)
                    if (facts.otherWays.isNotEmpty()) FactsSection("Other ways", facts.otherWays)
                    if (facts.whenAway.isNotEmpty()) FactsSection("When away", facts.whenAway)
                    if (facts.server.isNotEmpty()) FactsSection("Server", facts.server)
                    if (facts.media.isNotEmpty()) FactsSection("Sound and pictures", facts.media)
                }
                Spacer(Modifier.height(16.dp))
            }
        }
    }
}

@Composable
private fun FactsSection(heading: String, lines: List<ConnectionLine>) {
    Text(heading, style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
    SettingsCard {
        lines.forEachIndexed { i, line ->
            if (i > 0) CardLine()
            Row(
                Modifier.fillMaxWidth().padding(vertical = 10.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.Top
            ) {
                Text(line.label, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.weight(1f))
                Text(
                    line.value,
                    style = if (line.code) CodeTextStyle.ltr() else MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurface,
                    modifier = Modifier.weight(1.2f)
                )
            }
        }
    }
}
