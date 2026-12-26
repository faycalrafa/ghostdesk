package com.ghostdesk.android.ui.chat

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material3.Badge
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.chat.ChatThread
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState

private const val WIDE_DP = 840

internal fun chatTitle(thread: ChatThread?, id: String, listed: String?): String =
    nearbyPlain(listed ?: thread?.name.orEmpty()).ifEmpty { nearbyCode(id).orEmpty() }

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun ChatListScreen(onBack: () -> Unit, onOpen: (String) -> Unit) {
    BoxWithConstraints(Modifier.fillMaxSize()) {
        if (maxWidth < WIDE_DP.dp) {
            ChatList(onBack, onOpen)
            return@BoxWithConstraints
        }
        // Wide enough for the chosen chat beside the list.
        var chosen by rememberSaveable { mutableStateOf("") }
        BackHandler(enabled = chosen.isNotEmpty()) { chosen = "" }
        Row(Modifier.fillMaxSize()) {
            Box(Modifier.width(320.dp).fillMaxHeight()) { ChatList(onBack) { chosen = it } }
            Box(Modifier.weight(1f).fillMaxHeight(), contentAlignment = Alignment.Center) {
                if (chosen.isEmpty()) GhostState(GhostMood.CALM, "Chats", "Choose a chat.", Modifier.padding(24.dp))
                else key(chosen) { ChatScreen(chosen) { chosen = "" } }
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun ChatList(onBack: () -> Unit, onOpen: (String) -> Unit) {
    val threads by NearbyHub.chat.threads.collectAsState()
    val devices by NearbyHub.devices.collectAsState()
    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            TopAppBar(
                modifier = Modifier.panelEdge(atTop = false),
                colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.surface),
                title = { Text("Chats", style = MaterialTheme.typography.titleLarge) },
                navigationIcon = {
                    IconButton(onClick = onBack, modifier = Modifier.tvFocus()) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back") }
                }
            )
        }
    ) { padding ->
        if (threads.isEmpty()) {
            Box(Modifier.fillMaxSize().padding(padding), contentAlignment = Alignment.Center) {
                GhostState(GhostMood.CALM, "No chats yet", "Choose Chat in the menu of a device.", Modifier.padding(24.dp))
            }
        } else {
            LazyColumn(Modifier.fillMaxSize().padding(padding)) {
                items(threads.sortedByDescending { it.messages.lastOrNull()?.at ?: 0L }, key = { it.id }) { thread ->
                    ListItem(
                        modifier = Modifier.tvFocus().clickable { onOpen(thread.id) },
                        headlineContent = {
                            Text(
                                chatTitle(thread, thread.id, devices.find { it.id == thread.id }?.name),
                                maxLines = 1, overflow = TextOverflow.Ellipsis
                            )
                        },
                        supportingContent = {
                            val text = if (thread.blocked) "Blocked" else thread.messages.lastOrNull()?.text.orEmpty()
                            Text(text, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        },
                        trailingContent = { if (thread.unread > 0 && !thread.blocked) Badge { Text("${thread.unread}") } }
                    )
                    HorizontalDivider()
                }
            }
        }
    }
}
