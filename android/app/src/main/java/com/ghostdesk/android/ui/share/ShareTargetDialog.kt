package com.ghostdesk.android.ui.share

import android.net.Uri
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.cast.CastWhat
import com.ghostdesk.android.cast.castUrlOk
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.nearbyCodeLine
import com.ghostdesk.android.nearby.nearbyNameLines
import com.ghostdesk.android.nearby.sharedName
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.hub.HubGroup
import com.ghostdesk.android.ui.hub.HubItem
import com.ghostdesk.android.ui.hub.hubIcon
import com.ghostdesk.android.ui.nearby.DialogCover
import com.ghostdesk.android.ui.nearby.FileLines
import com.ghostdesk.android.ui.nearby.TargetRow
import com.ghostdesk.android.ui.nearby.rememberSettled
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private const val NAMES_SHOWN = 3

/** What another app shared: files, or else text. [castOnly]: a link that was opened, which is only cast. */
data class PendingShare(val uris: List<Uri> = emptyList(), val text: String? = null, val castOnly: Boolean = false)

private val CASTABLE = listOf("video/", "audio/", "image/")

/** A link that can be cast, or null. */
private fun castLink(share: PendingShare): String? = share.text?.trim()?.takeIf { share.uris.isEmpty() && castUrlOk(it) }

sealed interface ShareTarget {
    data class Computer(val machine: SavedMachine) : ShareTarget
    data class Nearby(val device: NearbyDevice) : ShareTarget
}

/**
 * Where [item] takes files or else text, or null when it cannot. Files go through nearby sharing when the device is
 * reachable, else by upload. Text goes to a paired computer or to a saved one.
 */
internal fun shareTarget(item: HubItem, files: Boolean): ShareTarget? {
    val device = item.device
    val machine = item.machine
    return when {
        device != null && (files || item.own && item.computer) -> ShareTarget.Nearby(device)
        machine != null -> ShareTarget.Computer(machine)
        else -> null
    }
}

/** Asks where to send [share]. Any app can start this, so nothing is ever sent without a tap here. */
@Composable
fun ShareFlow(
    share: PendingShare,
    groups: List<HubGroup>,
    onSelect: (ShareTarget) -> Unit,
    onDismiss: () -> Unit,
    onMessage: (String) -> Unit
) {
    if (share.uris.isNotEmpty() || castLink(share) != null || groups.any { group -> group.items.any { shareTarget(it, false) != null } }) {
        ShareTargetDialog(share, groups, onSelect, onDismiss, onMessage)
    } else {
        LaunchedEffect(share) {
            onDismiss()
            onMessage("Add a computer first to send shared text")
        }
    }
}

@Composable
fun ShareTargetDialog(
    share: PendingShare,
    groups: List<HubGroup>,
    onSelect: (ShareTarget) -> Unit,
    onDismiss: () -> Unit,
    onMessage: (String) -> Unit
) {
    val files = share.uris.size
    val context = LocalContext.current.applicationContext
    val names by produceState(emptyList<String>(), share) {
        value = withContext(Dispatchers.IO) { share.uris.take(NAMES_SHOWN).map { sharedName(context, it) } }
    }
    // One video, sound or picture, or a link, can also be cast.
    val fileName = names.firstOrNull().orEmpty()
    val isMedia by produceState(false, share) {
        value = withContext(Dispatchers.IO) {
            val type = share.uris.singleOrNull()?.let { context.contentResolver.getType(it) }
            CASTABLE.any { type?.startsWith(it) == true }
        }
    }
    val link = castLink(share)
    val castable = share.castOnly || isMedia || link != null
    var cast by rememberSaveable(share) { mutableStateOf(share.castOnly) }
    val casting = castable && cast
    val shown = groups.map { group ->
        group.title to group.items.mapNotNull { item ->
            val target = if (!casting) shareTarget(item, files > 0)
            else item.device?.takeIf { (item.own || item.friend) && !item.removed }?.let(ShareTarget::Nearby)
            target?.let { item to it }
        }
    }.filter { it.second.isNotEmpty() }
    // Rows move when a device or the names appear, and a tap must not reach the one that took another's place.
    var ready by rememberSettled(share, casting, names, shown.map { (title, rows) -> title to rows.map { it.first.key to it.second.javaClass } })
    fun select(target: ShareTarget) {
        ready = false
        if (!casting) return onSelect(target)
        val device = (target as? ShareTarget.Nearby)?.device ?: return
        val what = link?.let(CastWhat::Address) ?: share.uris.singleOrNull()?.let { CastWhat.Content(it, fileName) }
        val problem = if (what == null) "This cannot be cast." else NearbyHub.cast.start(listOf(device), what)
        onMessage(problem ?: "Casting to ${nearbyPlain(device.name)}")
        onDismiss()
    }
    val cover = remember { DialogCover() }
    AlertDialog(
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        onDismissRequest = onDismiss,
        title = {
            val title = if (casting) "Cast to device" else if (files > 0) "Send to device" else "Send to computer"
            Text(title, style = MaterialTheme.typography.titleLarge)
        },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                if (castable && !share.castOnly) {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        FilterChip(selected = !casting, onClick = { cast = false }, label = { Text("Send") })
                        FilterChip(selected = casting, onClick = { cast = true }, label = { Text("Cast") })
                    }
                }
                Text(
                    text = if (casting) "Choose a device to play this on." else when (files) {
                        0 -> "Choose a computer to receive this text in its clipboard."
                        1 -> "Choose a device to receive this file."
                        else -> "Choose a device to receive $files files."
                    },
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(bottom = 4.dp)
                )
                if (names.isNotEmpty()) FileLines(nearbyNameLines(names, files))
                // Any app or web page can open this with a link: the user sees what would be fetched.
                if (casting && link != null) Text(
                    nearbyPlain(link),
                    style = MaterialTheme.typography.bodySmall,
                    maxLines = 3,
                    overflow = TextOverflow.Ellipsis
                )
                cover.Notice()
                for ((title, rows) in shown) {
                    Text(
                        text = title,
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(start = 4.dp, top = 8.dp)
                    )
                    for ((item, target) in rows) {
                        val code = item.device?.let(::nearbyCodeLine) ?: item.machine?.displayHost.orEmpty()
                        val detail = if (item.lookalike) "Not one of your devices\n$code" else code
                        TargetRow(hubIcon(item), item.name, detail, if (casting) "Cast" else "Send", cover.uncovered(), ready, item.own) { select(target) }
                    }
                }
                if (shown.isEmpty()) {
                    GhostState(
                        GhostMood.SEARCHING,
                        "No devices found nearby",
                        "Devices need the same Wi-Fi or Tailscale network, or Bluetooth."
                    )
                }
            }
        },
        confirmButton = {},
        dismissButton = {
            TextButton(onClick = onDismiss, modifier = Modifier.heightIn(min = 48.dp), shape = MaterialTheme.shapes.small) {
                Text("Cancel")
            }
        }
    )
}
