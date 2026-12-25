package com.ghostdesk.android.ui.nearby

import android.os.Build
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.Computer
import androidx.compose.material.icons.outlined.Smartphone
import androidx.compose.material.icons.outlined.UploadFile
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.tooling.preview.Preview
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFile
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyCodeLine
import com.ghostdesk.android.nearby.nearbyFileLines
import com.ghostdesk.android.nearby.nearbyOutcome
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.nearbyQuoted
import com.ghostdesk.android.nearby.nearbyRequestTitle
import com.ghostdesk.android.nearby.nearbySize
import com.ghostdesk.android.nearby.nearbyVia
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.hairlineBorder
import java.net.InetAddress

private fun fileCount(count: Int) = if (count == 1) "1 file" else "$count files"

/** The devices found on this network and on Tailscale. [ownCode] is what the owner of the other device compares. */
@Composable
fun NearbySection(devices: List<NearbyDevice>, ownCode: String, onSend: (NearbyDevice) -> Unit) {
    Column(modifier = Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Column(modifier = Modifier.padding(start = 4.dp, end = 4.dp, top = 12.dp)) {
            Text("NEARBY", style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (ownCode.isNotEmpty()) {
                Text(
                    text = "This phone's code: $ownCode",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
        if (devices.isEmpty()) NearbyEmpty(Modifier.padding(horizontal = 4.dp))
        for (device in devices) {
            TargetRow(nearbyIcon(device), nearbyPlain(device.name), nearbyCodeLine(device), "Send files") { onSend(device) }
        }
    }
}

@Composable
fun NearbyEmpty(modifier: Modifier = Modifier) {
    Column(modifier = modifier, verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Text(
            text = "No devices found nearby",
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurface
        )
        Text(
            text = "Devices must be on the same Wi-Fi or Tailscale network.",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
    }
}

fun nearbyIcon(device: NearbyDevice): ImageVector =
    if (device.type == "phone") Icons.Outlined.Smartphone else Icons.Outlined.Computer

/** One device files can be sent to, here and in the share dialog. */
@Composable
fun TargetRow(
    icon: ImageVector, name: String, detail: String, action: String,
    modifier: Modifier = Modifier, enabled: Boolean = true, onClick: () -> Unit
) {
    Surface(
        modifier = modifier
            .fillMaxWidth()
            .clip(MaterialTheme.shapes.medium)
            .clickable(enabled = enabled, onClickLabel = action, role = Role.Button, onClick = onClick),
        shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainerHigh,
        border = hairlineBorder()
    ) {
        Row(
            modifier = Modifier
                .heightIn(min = 56.dp)
                .padding(horizontal = 14.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(icon, contentDescription = null, tint = MaterialTheme.colorScheme.onSurface, modifier = Modifier.size(20.dp))
            Spacer(Modifier.width(14.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = name,
                    style = MaterialTheme.typography.titleSmall,
                    color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    text = detail,
                    style = CodeTextStyle,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
            Spacer(Modifier.width(12.dp))
            Icon(
                imageVector = Icons.Outlined.UploadFile,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.size(20.dp)
            )
        }
    }
}

/** Names prepared for display. The ending says what kind of file it is, so a long one is cut in the middle. */
@Composable
internal fun FileLines(lines: List<String>) {
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        for (line in lines) {
            Text(
                text = line,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.MiddleEllipsis
            )
        }
    }
}

/** A stranger's request. It leaves only through its buttons, or when it ends by itself. */
@Composable
fun NearbyRequestDialog(request: NearbyTransfer, onAnswer: (accept: Boolean) -> Unit) {
    // Also after an answer, so that the second tap of two never reaches the next request.
    var ready by rememberSettled(request.id)
    val cover = remember { DialogCover() }
    fun answer(accept: Boolean) {
        ready = false
        onAnswer(accept)
    }
    AlertDialog(
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        properties = DialogProperties(dismissOnBackPress = false, dismissOnClickOutside = false),
        onDismissRequest = {},
        title = {
            Text(
                text = nearbyRequestTitle(request.files.size),
                style = MaterialTheme.typography.titleLarge
            )
        },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                Column {
                    Text(
                        text = "Code ${nearbyCode(request.peerId).orEmpty()}${nearbyVia(request.overTailnet)}",
                        style = CodeTextStyle,
                        color = MaterialTheme.colorScheme.onSurface
                    )
                    Text(
                        text = "The code must match the one on the sending device. Anyone can use any name.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                cover.Notice()
                // Above the names, which a small screen may cut off.
                Text(
                    text = "Total ${nearbySize(request.total)}",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurface
                )
                FileLines(listOf(nearbyQuoted(request.peerName)) + nearbyFileLines(request.files))
            }
        },
        dismissButton = {
            OutlinedButton(
                onClick = { answer(false) },
                enabled = ready,
                modifier = Modifier.heightIn(min = 48.dp),
                shape = MaterialTheme.shapes.small,
                border = hairlineBorder()
            ) { Text("Refuse") }
        },
        confirmButton = {
            Button(
                onClick = { answer(true) },
                enabled = ready,
                modifier = cover.uncovered().heightIn(min = 48.dp),
                shape = MaterialTheme.shapes.small
            ) { Text("Accept") }
        }
    )
}

/** One running or finished transfer. */
@Composable
fun NearbyTransferCard(
    transfer: NearbyTransfer,
    onCancel: () -> Unit,
    onDismiss: () -> Unit,
    onOpenDownloads: () -> Unit
) {
    val saved = transfer.incoming && transfer.state == NearbyState.DONE
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainerHigh,
        border = hairlineBorder()
    ) {
        Column(modifier = Modifier.padding(start = 14.dp, end = 4.dp, top = 8.dp, bottom = if (saved) 2.dp else 12.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = transferTitle(transfer),
                        style = MaterialTheme.typography.titleSmall,
                        color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis
                    )
                    Text(
                        text = transferDetail(transfer),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        // Progress would be read aloud without end.
                        modifier = if (transfer.finished) Modifier.semantics { liveRegion = LiveRegionMode.Polite } else Modifier
                    )
                }
                IconButton(onClick = if (transfer.finished) onDismiss else onCancel) {
                    Icon(
                        imageVector = Icons.Outlined.Close,
                        contentDescription = if (transfer.finished) "Dismiss" else "Cancel transfer",
                        tint = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            }
            if (!transfer.finished) {
                val bar = Modifier.fillMaxWidth().padding(top = 8.dp, end = 10.dp)
                if (transfer.state == null) LinearProgressIndicator(modifier = bar)
                else LinearProgressIndicator(progress = { fraction(transfer) }, modifier = bar)
            }
            // Before Android 10 the files are in this app's own folder, which that screen does not show.
            if (saved && Build.VERSION.SDK_INT >= 29) {
                TextButton(
                    onClick = onOpenDownloads,
                    modifier = Modifier.heightIn(min = 48.dp).offset(x = (-12).dp), // its text in line with the rest
                    shape = MaterialTheme.shapes.small,
                    contentPadding = PaddingValues(horizontal = 12.dp)
                ) { Text("Open Downloads") }
            }
        }
    }
}

private fun fraction(transfer: NearbyTransfer): Float =
    if (transfer.total > 0) (transfer.done.toDouble() / transfer.total).toFloat().coerceIn(0f, 1f) else 1f

internal fun transferTitle(transfer: NearbyTransfer): String {
    val name = nearbyPlain(transfer.peerName)
    // Not known until the files to send have been read.
    val files = if (transfer.files.isEmpty()) "files" else fileCount(transfer.files.size)
    return when {
        !transfer.finished -> if (transfer.incoming) "Receiving $files from $name" else "Sending $files to $name"
        transfer.state == NearbyState.DONE -> if (transfer.incoming) "Received $files from $name" else "Sent $files to $name"
        transfer.incoming -> "Files from $name were not received"
        else -> "Files were not sent to $name"
    }
}

private fun transferDetail(transfer: NearbyTransfer): String {
    val state = transfer.state
    return when {
        state == null -> if (transfer.files.isEmpty()) "Reading the files…" else "Waiting for the other device to accept…"
        state == NearbyState.ACTIVE ->
            "${(fraction(transfer) * 100).toInt()}% · ${nearbySize(transfer.done)} of ${nearbySize(transfer.total)}"
        state == NearbyState.DONE && transfer.incoming && Build.VERSION.SDK_INT < 29 -> "Saved in this app's Download folder."
        else -> nearbyOutcome(transfer.incoming, state, transfer.reason)
    }
}

@Preview
@Composable
private fun NearbyPreview() = GhostDeskTheme(ThemeMode.DARK) {
    val file = NearbyFile("holiday.zip", 24_100_000)
    val transfer = NearbyTransfer("1", true, "3f2a91bc44d0e857".repeat(2), "Living room PC", listOf(file), 9_000_000, NearbyState.ACTIVE)
    Surface(color = MaterialTheme.colorScheme.background) {
        Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            NearbyTransferCard(transfer, {}, {}, {})
            NearbyTransferCard(transfer.copy(state = NearbyState.DONE), {}, {}, {})
            NearbySection(
                listOf(NearbyDevice("b41d77e09a52c3f8".repeat(2), "Lina's phone", "phone", InetAddress.getLoopbackAddress(), 1)),
                "5C08-E2F1-6B7A-90D4"
            ) {}
        }
    }
}
