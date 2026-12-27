package com.ghostdesk.android.ui.tv

import android.content.Intent
import android.content.pm.PackageManager
import android.text.format.DateFormat
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Cast
import androidx.compose.material.icons.outlined.ChatBubbleOutline
import androidx.compose.material.icons.outlined.FolderShared
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.SettingsInputAntenna
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.ghostdesk.android.cast.CastShown
import com.ghostdesk.android.nearby.phoneName
import com.ghostdesk.android.ui.cast.PlayerActivity
import com.ghostdesk.android.ui.ghost.GhostCanvas
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.hub.HubActions
import com.ghostdesk.android.ui.hub.HubGroup
import com.ghostdesk.android.ui.hub.HubItem
import com.ghostdesk.android.ui.hub.hubDevices
import com.ghostdesk.android.ui.hub.hubIcon
import kotlinx.coroutines.delay
import java.util.Date

private const val SLEEP_MS = 60_000L
private const val CLOCK_MS = 5_000L
private const val MESSAGE_MS = 4_000L

/** The start screen on a TV, for the remote alone. [focus] is the card the focus returns to. */
@Composable
internal fun TvHome(
    groups: List<HubGroup>,
    actionsFor: (HubItem) -> HubActions,
    shown: List<CastShown>,
    onOpenWalkie: () -> Unit,
    onOpenShares: () -> Unit,
    onOpenChats: () -> Unit,
    onOpenSettings: () -> Unit,
    focus: String?,
    onFocus: (String) -> Unit,
    message: String?,
    onClearMessage: () -> Unit
) {
    val context = LocalContext.current
    var chosen by remember { mutableStateOf<String?>(null) }
    var ending by remember { mutableStateOf(false) }
    var keys by remember { mutableIntStateOf(0) }
    var asleep by remember { mutableStateOf(false) }
    var time by remember { mutableStateOf("") }
    val name = remember { phoneName(context) }
    // A TV without a camera and a microphone has nothing to give as such.
    val senses = remember {
        context.packageManager.run {
            hasSystemFeature(PackageManager.FEATURE_CAMERA_ANY) || hasSystemFeature(PackageManager.FEATURE_MICROPHONE)
        }
    }
    LaunchedEffect(keys) {
        asleep = false
        delay(SLEEP_MS)
        asleep = true
    }
    LaunchedEffect(Unit) {
        while (true) {
            time = DateFormat.getTimeFormat(context).format(Date())
            delay(CLOCK_MS)
        }
    }
    LaunchedEffect(message) {
        if (message != null) {
            delay(MESSAGE_MS)
            onClearMessage()
        }
    }

    fun entry(item: HubItem) = TvEntry(
        item.key, item.name,
        when {
            item.removed -> "Removed"
            item.device != null -> "Nearby"
            item.machine != null -> item.machine.displayHost
            else -> "Offline"
        },
        hubIcon(item)
    ) {
        ending = false
        chosen = item.key
    }
    val items = hubDevices(groups).flatMap { it.second }
    val mine = items.filter { it.own || !it.friend && it.machine != null }.map(::entry)
    val friends = items.filter { it.friend && !it.own }.map(::entry)
    val here = shown.map { cast ->
        TvEntry("cast:${cast.channel}", cast.title, "${cast.name} casts", Icons.Outlined.Cast) {
            context.startActivity(Intent(context, PlayerActivity::class.java).putExtra(PlayerActivity.CHANNEL, cast.channel))
        }
    } + listOf(
        TvEntry("walkie", "Channels", "Talk or listen", Icons.Outlined.SettingsInputAntenna, onOpenWalkie),
        TvEntry("folders", "Folders", "What this TV shares", Icons.Outlined.FolderShared, onOpenShares),
        TvEntry("chat", "Chats", "Messages", Icons.Outlined.ChatBubbleOutline, onOpenChats),
        TvEntry("settings", "Settings", "This TV", Icons.Outlined.Settings, onOpenSettings)
    )
    val all = mine + friends + here
    val restore = all.firstOrNull { it.key == focus }?.key ?: all.first().key
    val requester = remember { FocusRequester() }
    var placed by remember { mutableStateOf(false) }
    // Once, and again while the focus was never on a card, as when devices appear later.
    LaunchedEffect(restore) {
        if (!placed || focus == null) runCatching { requester.requestFocus() }.onSuccess { placed = true }
    }

    val screen = LocalConfiguration.current
    Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
        Row(
            Modifier
                .onPreviewKeyEvent {
                    keys++
                    false
                }
                .padding(horizontal = (screen.screenWidthDp * 0.05f).dp, vertical = (screen.screenHeightDp * 0.05f).dp)
        ) {
            Column(
                Modifier.width(220.dp).padding(end = 16.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(16.dp)
            ) {
                GhostCanvas(if (asleep) GhostMood.SLEEP else GhostMood.CALM, Modifier.padding(top = 24.dp).size(140.dp))
                Text(time, fontSize = 32.sp, color = MaterialTheme.colorScheme.onBackground)
                Text("Ready for casting as $name", fontSize = 18.sp, color = MaterialTheme.colorScheme.onSurfaceVariant)
                if (message != null) {
                    Text(
                        message, fontSize = 18.sp, color = MaterialTheme.colorScheme.onBackground,
                        modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite }
                    )
                }
            }
            Column(Modifier.weight(1f).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Text("Lightsout", fontSize = 32.sp, color = MaterialTheme.colorScheme.onBackground, modifier = Modifier.padding(horizontal = 8.dp))
                TvRow("My devices", mine, "Set up the same username and passkey as on your phone.", restore, requester, onFocus)
                TvRow("Friends", friends, "No friends yet.", restore, requester, onFocus)
                TvRow("On this TV", here, "", restore, requester, onFocus)
            }
        }
    }

    val item = items.firstOrNull { it.key == chosen } ?: return
    val close = { chosen = null }
    val actions = actionsFor(item)
    fun then(action: () -> Unit) = {
        close()
        action()
    }
    val end = actions.onEndFriend
    val list = if (ending && end != null) {
        listOf("Keep as friend" to { ending = false }, "End friendship" to then(end))
    } else {
        listOfNotNull(
            actions.onOpen.takeIf { item.computer }?.let { "Control" to then(it) },
            actions.onScreen?.let { "View screen" to then(it) },
            actions.onRemote?.let { "Remote control" to then(it) },
            actions.onCast?.let { "Cast" to then(it) },
            actions.onChat?.let { "Chat" to then(it) },
            actions.onFolders?.let { "Shared folders" to then(it) },
            actions.onSound?.takeIf { senses }?.let { "Sound & camera" to then(it) },
            actions.onPairAgain?.let { "Pair again" to then(it) },
            actions.onAddFriend?.let { "Add friend" to then(it) },
            end?.let { "End friendship" to { ending = true } },
            actions.onEdit?.let { "Edit" to then(it) },
            actions.onRemove?.let { "Remove" to then(it) }
        ).ifEmpty { listOf("Close" to close) }
    }
    TvActionList(if (ending) "End friendship with ${item.name}?" else item.name, list, close)
}
