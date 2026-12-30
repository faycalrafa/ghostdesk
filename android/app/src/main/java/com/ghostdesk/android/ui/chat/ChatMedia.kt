package com.ghostdesk.android.ui.chat

import android.app.DownloadManager
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.Base64
import android.util.LruCache
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Check
import androidx.compose.material.icons.outlined.Download
import androidx.compose.material.icons.outlined.Image as ImageIcon
import androidx.compose.material.icons.outlined.InsertDriveFile
import androidx.compose.material.icons.outlined.Mic
import androidx.compose.material.icons.outlined.Pause
import androidx.compose.material.icons.outlined.PlayArrow
import androidx.compose.material.icons.outlined.Refresh
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatSendState
import com.ghostdesk.android.chat.here
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.shell.IconTile
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private const val SHOWN_SIDE = 280

private val pictures = object : LruCache<String, Bitmap>((Runtime.getRuntime().maxMemory() / 8).coerceAtMost(Int.MAX_VALUE.toLong()).toInt()) {
    override fun sizeOf(key: String, value: Bitmap) = value.byteCount
}

/** The picture in [file] with its longest side at least [side] pixels and less than twice that. Not on the main thread. */
internal fun loadPicture(file: File, side: Int): Bitmap? = try {
    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeFile(file.path, bounds)
    var sample = 1
    while (maxOf(bounds.outWidth, bounds.outHeight) / (sample * 2) >= side) sample *= 2
    BitmapFactory.decodeFile(file.path, BitmapFactory.Options().apply { inSampleSize = sample })
} catch (_: OutOfMemoryError) {
    null
}

private fun thumbnail(base64: String): Bitmap? = if (base64.isEmpty()) null else runCatching {
    val data = Base64.decode(base64, Base64.DEFAULT)
    BitmapFactory.decodeByteArray(data, 0, data.size)
}.getOrNull()

/** Its thumbnail at the full place until the picture is loaded. */
@Composable
internal fun Photo(message: ChatMessage, modifier: Modifier = Modifier) {
    val file = message.file ?: return
    if (message.lost) return Lost(Icons.Outlined.ImageIcon, modifier)
    val side = with(LocalDensity.current) { SHOWN_SIDE.dp.roundToPx() }
    val shown by produceState(pictures.get(file.sha), file.sha) {
        if (value != null) return@produceState
        value = withContext(Dispatchers.IO) { thumbnail(file.thumb) }
        val loaded = withContext(Dispatchers.IO) { NearbyHub.chat.files.media.file(file.sha)?.let { loadPicture(it, side) } }
        if (loaded != null) {
            pictures.put(file.sha, loaded)
            value = loaded
        }
    }
    val w = if (file.w > 0) file.w else SHOWN_SIDE
    val h = if (file.h > 0) file.h else SHOWN_SIDE
    val longest = maxOf(w, h).toFloat()
    val width = (SHOWN_SIDE * w / longest).coerceAtLeast(96f).dp
    val height = (SHOWN_SIDE * h / longest).coerceAtLeast(96f).dp
    val name = "Photo ${nearbyPlain(file.name)}"
    Box(
        modifier.size(width, height).clip(MaterialTheme.shapes.small).background(MaterialTheme.colorScheme.surfaceVariant)
            .semantics { contentDescription = name },
        contentAlignment = Alignment.Center
    ) {
        val picture = shown
        if (picture != null) Image(picture.asImageBitmap(), null, Modifier.size(width, height), contentScale = ContentScale.Crop)
        else Icon(Icons.Outlined.ImageIcon, contentDescription = null, tint = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

@Composable
private fun Lost(icon: androidx.compose.ui.graphics.vector.ImageVector, modifier: Modifier = Modifier) = Row(
    modifier.padding(horizontal = 12.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically,
    horizontalArrangement = Arrangement.spacedBy(8.dp)
) {
    Icon(icon, contentDescription = null, Modifier.size(18.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
    Text("No longer available", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

private fun sizeText(context: android.content.Context, bytes: Long) = android.text.format.Formatter.formatShortFileSize(context, bytes)

internal fun fetchLine(context: android.content.Context, fetch: com.ghostdesk.android.chat.ChatFetchState?, name: String, size: Long, lost: Boolean): String = when {
    lost -> "No longer available"
    fetch?.state == "failed" && fetch.why == "space" -> "Not enough free space."
    fetch?.state == "failed" && fetch.why == "storage" -> "The file could not be saved."
    fetch?.again == true && fetch.done == 0L -> "Started again"
    fetch?.state == "paused" && fetch.by == "them" -> "$name paused this"
    fetch?.state == "paused" -> "Paused at ${sizeText(context, fetch.done)}"
    fetch?.state == "waiting" && fetch.done > 0L -> "Paused at ${sizeText(context, fetch.done)}. Waiting for ${name}'s device"
    fetch?.state == "waiting" -> "Waiting for ${name}'s device"
    fetch?.state == "running" && fetch.speed > 0L -> "${sizeText(context, fetch.done)} of ${sizeText(context, fetch.total)} · ${sizeText(context, fetch.speed)}/s"
    fetch?.state == "running" -> "${sizeText(context, fetch.done)} of ${sizeText(context, fetch.total)}"
    else -> sizeText(context, size)
}

/** The same for a file that the other side fetches from here. */
internal fun sendLine(context: android.content.Context, send: ChatSendState, name: String): String {
    val done = sizeText(context, send.done)
    return when {
        send.state == "paused" && send.by == "them" -> "$name paused this"
        send.state == "paused" -> "Paused at $done"
        send.state == "running" && send.speed > 0 -> "$done of ${sizeText(context, send.total)} · ${sizeText(context, send.speed)}/s"
        else -> "$done of ${sizeText(context, send.total)}"
    }
}

/** How far it is, around the button that pauses it or lets it go on. */
@Composable
private fun PauseRing(done: Long, total: Long, paused: Boolean, modifier: Modifier, onClick: () -> Unit) = Box(contentAlignment = Alignment.Center) {
    CircularProgressIndicator({ if (total > 0) done.toFloat() / total else 0f }, Modifier.size(36.dp), strokeWidth = 2.dp)
    IconButton(onClick, modifier) {
        Icon(if (paused) Icons.Outlined.PlayArrow else Icons.Outlined.Pause, contentDescription = if (paused) "Continue" else "Pause", Modifier.size(18.dp))
    }
}

@Composable
internal fun FileRow(message: ChatMessage, around: BubbleContext) {
    val file = message.file ?: return
    val context = LocalContext.current
    val fetch = around.fetches.find { it.message == message.id }
    val lost = message.lost || fetch?.state == "failed" && fetch.why == "missing"
    // Both read files.
    val where by produceState(false to false, message.id, fetch?.state, around.saves) {
        value = withContext(Dispatchers.IO) { NearbyHub.chat.here(message) to NearbyHub.chat.files.savedAt(message.id).isNotEmpty() }
    }
    val (here, saved) = where
    val send = if (message.out) around.sends.find { it.message == message.id } else null
    val line = if (send != null && !lost) sendLine(context, send, around.name) else fetchLine(context, fetch, around.name, file.size, lost)
    Row(
        Modifier.width(276.dp).padding(start = 10.dp, end = 4.dp, top = 8.dp), verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        val small = remember(file.thumb, lost) { if (lost) null else thumbnail(file.thumb) }
        if (small == null) IconTile(Icons.Outlined.InsertDriveFile)
        else Image(small.asImageBitmap(), null, Modifier.size(40.dp).clip(MaterialTheme.shapes.small), contentScale = ContentScale.Crop)
        Column(Modifier.weight(1f)) {
            Text(nearbyPlain(file.name), style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(line, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        val button = Modifier.size(48.dp).tvFocus()
        if (fetch != null && fetch.state != "failed") {
            val mine = fetch.by.isNotEmpty() // also what the other side paused: it is asked again at once
            PauseRing(fetch.done, fetch.total, mine, button) { around.actions.pause(message, !mine) }
        } else if (send != null && !lost) {
            PauseRing(send.done, send.total, send.by == "me", button) { around.actions.pause(message, send.by != "me") }
        } else if (fetch != null && !lost) IconButton({ around.actions.fetch(message) }, button) {
            Icon(Icons.Outlined.Refresh, contentDescription = "Try again")
        } else if (saved && !message.out) IconButton({
            runCatching { context.startActivity(Intent(DownloadManager.ACTION_VIEW_DOWNLOADS)) }
        }, button) {
            Icon(Icons.Outlined.Check, contentDescription = "Show")
        } else if (!lost && !message.out && (here || file.holder.isNotEmpty())) IconButton({
            if (file.holder.isNotEmpty()) around.actions.fetch(message) else around.actions.save(message)
        }, button) {
            Icon(Icons.Outlined.Download, contentDescription = "Download")
        }
    }
}

@Composable
internal fun VoiceRow(message: ChatMessage, around: BubbleContext) {
    val file = message.file ?: return
    if (message.lost) return Lost(Icons.Outlined.Mic)
    val playing = around.voice.message == message.id
    val here by produceState(false, message.id) { value = withContext(Dispatchers.IO) { NearbyHub.chat.here(message) } }
    Row(
        Modifier.width(260.dp).padding(start = 4.dp, end = 12.dp, top = 4.dp), verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        IconButton(
            { if (playing) around.actions.stop(message) else around.actions.play(message) }, Modifier.tvFocus(),
            enabled = playing || here && around.canPlay
        ) {
            Icon(
                if (playing) Icons.Outlined.Pause else Icons.Outlined.PlayArrow,
                contentDescription = if (playing) "Pause · Voice message" else "Play · Voice message"
            )
        }
        val part = if (playing && file.ms > 0) (around.voice.playedMs.toFloat() / file.ms).coerceAtMost(1f) else 0f
        LinearProgressIndicator(
            { part }, Modifier.weight(1f), color = MaterialTheme.colorScheme.onSurface,
            trackColor = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.4f), gapSize = 0.dp, drawStopIndicator = {}
        )
        Text(
            lengthText(if (playing) around.voice.playedMs else file.ms), style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
    }
}
