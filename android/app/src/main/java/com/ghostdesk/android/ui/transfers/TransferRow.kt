package com.ghostdesk.android.ui.transfers

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Download
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material.icons.outlined.Pause
import androidx.compose.material.icons.outlined.PlayArrow
import androidx.compose.material.icons.outlined.Refresh
import androidx.compose.material.icons.outlined.UploadFile
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.nearbySize
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.transfers.TransferEntry
import com.ghostdesk.android.ui.shell.IconTile
import com.ghostdesk.android.ui.shell.RowLine
import java.text.DateFormat
import java.util.Date

private const val LEFT_AFTER_MS = 3_000L

/** "40 s", "2 min": rounded up, so that it never says that nothing is left. */
internal fun timeLeft(seconds: Long): String = when {
    seconds >= 3600 -> "${(seconds + 3599) / 3600} h"
    seconds >= 60 -> "${(seconds + 59) / 60} min"
    else -> "${maxOf(1, seconds)} s"
}

/** The line under the name. The time left comes only once a speed was measured for 3 s. */
internal fun transferLine(entry: TransferEntry, peer: String, now: Long = System.currentTimeMillis()): String {
    val way = if (entry.out) "Sending to $peer" else "From $peer"
    return when (entry.state) {
        "running" -> listOfNotNull(
            way, "${nearbySize(entry.done)} of ${nearbySize(entry.size)}", if (entry.speed > 0) "${nearbySize(entry.speed)}/s" else null,
            if (entry.speed > 0 && now - entry.at >= LEFT_AFTER_MS && entry.size > entry.done) "${timeLeft((entry.size - entry.done) / entry.speed)} left" else null
        ).joinToString(" · ")
        "waiting" -> "Waiting for $peer"
        "paused" -> if (entry.by == "them") "$peer paused this" else "Paused at ${nearbySize(entry.done)}"
        "done" -> "$way · Done · ${DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT).format(Date(entry.end))}"
        "cancelled" -> "$way · Cancelled"
        else -> when (entry.why) {
            "changed" -> "The file changed. Send it again."
            "again" -> "Choose the file again."
            "space" -> "Not enough free space."
            "missing" -> "No longer available."
            "declined" -> "$peer refused."
            "connection", "unreachable" -> "$way · The connection was lost."
            else -> "$way · Failed"
        }
    }
}

@Composable
internal fun TransferRow(entry: TransferEntry, peer: String, acts: Set<TransferAct>, onAct: (TransferAct) -> Unit, onOpen: () -> Unit) {
    var menu by remember { mutableStateOf(false) }
    val name = nearbyPlain(entry.name) + if (entry.count > 1) " and ${entry.count - 1} more" else ""
    Column(Modifier.fillMaxWidth().padding(start = 16.dp, end = 4.dp, top = 10.dp, bottom = 10.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            IconTile(if (entry.out) Icons.Outlined.UploadFile else Icons.Outlined.Download)
            Column(Modifier.weight(1f)) {
                Text(name, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                RowLine(transferLine(entry, peer), lines = 3)
            }
            val button = when {
                TransferAct.PAUSE in acts -> Triple(TransferAct.PAUSE, Icons.Outlined.Pause, "Pause")
                TransferAct.RESUME in acts -> Triple(TransferAct.RESUME, Icons.Outlined.PlayArrow, "Continue")
                TransferAct.AGAIN in acts -> Triple(TransferAct.AGAIN, Icons.Outlined.Refresh, "Try again")
                else -> null
            }
            button?.let { (what, icon, words) -> IconButton({ onAct(what) }, Modifier.tvFocus()) { Icon(icon, contentDescription = words) } }
            val rest = listOf(TransferAct.CANCEL to "Cancel", TransferAct.REMOVE to "Remove from list").filter { it.first in acts }
            val opens = entry.state == "done" && !entry.out && entry.where.isNotEmpty()
            if (rest.isNotEmpty() || opens) {
                IconButton({ menu = true }, Modifier.tvFocus()) { Icon(Icons.Outlined.MoreVert, contentDescription = "Options for $name") }
                DropdownMenu(menu, onDismissRequest = { menu = false }, containerColor = MaterialTheme.colorScheme.surfaceContainerHigh) {
                    if (opens) DropdownMenuItem({ Text("Open") }, { menu = false; onOpen() }, Modifier.tvFocus())
                    for ((what, words) in rest) DropdownMenuItem({ Text(words) }, { menu = false; onAct(what) }, Modifier.tvFocus())
                }
            }
        }
        if (entry.active && entry.size > 0) LinearProgressIndicator(
            progress = { (entry.done.toDouble() / entry.size).toFloat().coerceIn(0f, 1f) }, modifier = Modifier.fillMaxWidth().padding(end = 12.dp).clearAndSetSemantics {} // the line says it; and it would take room from the buttons
        )
    }
}
