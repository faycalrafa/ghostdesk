package com.ghostdesk.android.ui.chat

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Image
import androidx.compose.material.icons.outlined.InsertDriveFile
import androidx.compose.material.icons.outlined.Mic
import androidx.compose.material.icons.outlined.SettingsInputAntenna
import androidx.compose.material3.Badge
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.chat.ChatKind
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatThread
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.shell.Avatar
import com.ghostdesk.android.ui.settings.NotifyCard
import com.ghostdesk.android.ui.shell.PageBar

private const val WIDE_DP = 840

internal fun chatTitle(thread: ChatThread?, id: String, listed: String?): String =
    nearbyPlain(listed ?: thread?.name.orEmpty()).ifEmpty { nearbyCode(id).orEmpty() }

/** A row of the list: a conversation, or somebody one could write to. */
internal data class ChatEntry(
    val id: String, val name: String, val online: Boolean, val blocked: Boolean = false, val unread: Int = 0,
    val last: ChatMessage? = null,
    /** Whose picture it shows. */
    val person: String = id
)

/** What the list shows: conversations, the newest first, and the people one could write to. */
internal data class ChatListState(
    val open: List<ChatEntry> = emptyList(), val others: List<ChatEntry> = emptyList(),
    /** The channel one is in. */
    val channel: String? = null
)

/** Who one could write to for the first time: nobody who is already a conversation, on any of their devices. */
internal fun newPeople(
    threads: List<ChatThread>, devices: List<NearbyDevice>, own: Set<String>, friends: List<NearbyFriend>
): List<ChatEntry> {
    val taken = threads.flatMap { it.ids + it.devices }.toSet() + own
    fun title(id: String, user: String, name: String) = chatTitle(null, id, user.ifEmpty { name })
    val people = friends.associateBy { it.id }
    // A chat is with a person: a stranger's device without a username is on the Devices page only.
    val near = devices.filter { !it.removed && it.id !in taken && (it.user.isNotEmpty() || it.id in people) }
        .distinctBy { people[it.id]?.key ?: it.id } // a friend once, however many devices are near
        .map { ChatEntry(it.id, title(it.id, it.user, it.name), true, person = people[it.id]?.key ?: it.id) }
    val met = near.mapNotNull { people[it.id]?.key }.toSet()
    val away = friends.filter { it.id !in taken && it.key !in met && near.none { entry -> entry.id == it.id } }
        .distinctBy { it.key }.map { ChatEntry(it.id, title(it.id, it.user, it.name), false, person = it.key) }
    return near + away
}

/** Without [onBack] it is a part of the app and not a page above one. */
@Composable
fun ChatListScreen(
    onBack: (() -> Unit)?, onOpen: (String) -> Unit, onChannels: () -> Unit, onPhoto: (String) -> Unit, onNotify: () -> Unit = {}
) {
    val threads by NearbyHub.chat.threads.collectAsState()
    val devices by NearbyHub.devices.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val walkie by NearbyHub.walkie.state.collectAsState()

    // One's own devices are nobody to write to.
    val own = paired.map { it.id }.toSet() + devices.filter { it.paired }.map { it.id }
    val open = threads.filter { it.id !in own }.sortedByDescending { it.messages.lastOrNull()?.at ?: 0L }.map { thread ->
        val listed = devices.find { it.id == thread.id }?.name.takeIf { thread.name.isEmpty() }
        ChatEntry(
            thread.id, chatTitle(thread, thread.id, listed), thread.online, thread.blocked, thread.unread,
            thread.messages.lastOrNull { !it.gone }
        )
    }
    val others = newPeople(threads, devices, own, friends)
    val channel = walkie.channel
    val state = ChatListState(
        open, others,
        channel?.takeIf { it.direct.isEmpty() }?.let { nearbyPlain(it.name) }
    )

    BoxWithConstraints(Modifier.fillMaxSize()) {
        if (maxWidth < WIDE_DP.dp) {
            ChatListView(state, onBack, onOpen, onChannels) {
                NotifyCard(onNotify)
                InternetCard()
            }
            return@BoxWithConstraints
        }
        // Wide enough for the chosen chat beside the list.
        var chosen by rememberSaveable { mutableStateOf("") }
        BackHandler(enabled = chosen.isNotEmpty()) { chosen = "" }
        Row(Modifier.fillMaxSize()) {
            Box(Modifier.width(320.dp).fillMaxHeight()) {
                ChatListView(state, onBack, { chosen = it }, onChannels) {
                    NotifyCard(onNotify)
                    InternetCard()
                }
            }
            Box(Modifier.weight(1f).fillMaxHeight(), contentAlignment = Alignment.Center) {
                if (chosen.isEmpty()) GhostState(GhostMood.CALM, "Chats", "Choose a conversation.", Modifier.padding(24.dp))
                else key(chosen) { ChatScreen(chosen, { chosen = "" }, onPhoto) }
            }
        }
    }
}

@Composable
internal fun ChatListView(
    state: ChatListState, onBack: (() -> Unit)?, onOpen: (String) -> Unit, onChannels: () -> Unit, notice: @Composable () -> Unit = {}
) {
    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            PageBar("Chats", onBack) {
                IconButton(onChannels, Modifier.tvFocus()) { Icon(Icons.Outlined.SettingsInputAntenna, contentDescription = "Channels") }
            }
        }
    ) { padding ->
        if (state.open.isEmpty() && state.others.isEmpty() && state.channel == null) {
            Box(Modifier.fillMaxSize().padding(padding), contentAlignment = Alignment.Center) {
                Column(Modifier.align(Alignment.TopCenter)) { notice() }
                GhostState(
                    GhostMood.CALM, "No chats yet", "Devices need the same Wi-Fi or Tailscale network, or Bluetooth.",
                    Modifier.padding(24.dp)
                )
            }
        } else LazyColumn(Modifier.fillMaxSize().padding(padding)) {
            item(key = "notice") { notice() }
            state.channel?.let { name -> item(key = "channel") { StateRow(name, "You are in this channel", onChannels) } }
            items(state.open, key = { it.id }) { ChatRow(it) { onOpen(it.id) } }
            if (state.others.isNotEmpty()) item(key = "new") {
                Text(
                    "New chat", Modifier.padding(start = 16.dp, top = 16.dp, bottom = 4.dp).semantics { heading() },
                    style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            items(state.others, key = { it.id }) { ChatRow(it) { onOpen(it.id) } }
        }
    }
}

/** Says once that the Internet switch is on, to whoever did not learn it on the first start. */
@Composable
private fun InternetCard() {
    val context = LocalContext.current
    val repository = remember(context) { NearbyHub.settings(context) }
    val settings by repository.settings.collectAsState()
    val account by NearbyHub.account.collectAsState()
    if (!settings.internet || settings.internetTold || account == null) return
    Surface(
        Modifier.fillMaxWidth().padding(16.dp), shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainer, border = hairlineBorder()
    ) {
        Column(Modifier.padding(start = 16.dp, end = 12.dp, top = 12.dp, bottom = 4.dp)) {
            Text(
                "You can now be reached over the internet by people who know your username and device code.",
                style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface
            )
            Row(Modifier.align(Alignment.End)) {
                TextButton({ repository.update { it.copy(internet = false, internetTold = true) } }, Modifier.tvFocus()) { Text("Turn off") }
                TextButton({ repository.update { it.copy(internetTold = true) } }, Modifier.tvFocus()) { Text("OK") }
            }
        }
    }
}

@Composable
private fun StateRow(name: String, text: String, onClick: () -> Unit) = Row(
    Modifier.fillMaxWidth().tvFocus().clickable(onClick = onClick).heightIn(min = 72.dp).padding(horizontal = 16.dp, vertical = 10.dp),
    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)
) {
    Box(Modifier.size(44.dp), contentAlignment = Alignment.Center) { Icon(Icons.Outlined.SettingsInputAntenna, contentDescription = null) }
    Column(Modifier.weight(1f)) {
        Text(name, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
        Text(text, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

/** Today the time, else the day. */
private fun shortWhen(context: android.content.Context, at: Long): String =
    if (android.text.format.DateUtils.isToday(at)) android.text.format.DateFormat.getTimeFormat(context).format(at)
    else android.text.format.DateUtils.formatDateTime(
        context, at, android.text.format.DateUtils.FORMAT_SHOW_DATE or android.text.format.DateUtils.FORMAT_ABBREV_MONTH
    )

@Composable
internal fun ChatRow(entry: ChatEntry, onOpen: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    val context = LocalContext.current
    val waits = entry.unread > 0 && !entry.blocked
    val last = entry.last
    Row(
        Modifier.fillMaxWidth().tvFocus().clickable(onClick = onOpen).heightIn(min = 72.dp).padding(horizontal = 16.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        Avatar(entry.name, entry.online, 44.dp, person = entry.person)
        Column(Modifier.weight(1f).alpha(if (entry.blocked) 0.6f else 1f)) {
            Text(entry.name, style = MaterialTheme.typography.titleMedium, color = colors.onSurface, maxLines = 1, overflow = TextOverflow.Ellipsis)
            val ink = if (waits) colors.onSurface else colors.onSurfaceVariant
            val line = when {
                entry.blocked -> "You blocked this device."
                last == null -> if (entry.online) "Online" else "Offline"
                else -> summary(last, entry.name)
            }
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                if (!entry.blocked && last != null) {
                    if (last.out && last.kind != ChatKind.ASK && last.kind != ChatKind.CALL) Text("You:", style = MaterialTheme.typography.bodyMedium, color = ink)
                    val icon = when {
                        last.kind == ChatKind.VOICE -> Icons.Outlined.Mic
                        isPicture(last) -> Icons.Outlined.Image
                        last.kind == ChatKind.FILE -> Icons.Outlined.InsertDriveFile
                        else -> null
                    }
                    if (icon != null) Icon(icon, contentDescription = null, Modifier.size(14.dp), tint = ink)
                }
                Text(line, style = MaterialTheme.typography.bodyMedium, color = ink, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
        }
        if (last != null) Column(horizontalAlignment = Alignment.End, verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(shortWhen(context, last.at), style = MaterialTheme.typography.labelSmall, color = colors.onSurfaceVariant)
            if (waits) Badge(
                Modifier.semantics { contentDescription = "${entry.unread} unread" }, containerColor = colors.primary,
                contentColor = colors.onPrimary
            ) { Text(if (entry.unread > 99) "99+" else "${entry.unread}") }
        }
    }
}
