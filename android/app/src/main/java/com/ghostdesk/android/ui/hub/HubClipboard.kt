package com.ghostdesk.android.ui.hub

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.os.Handler
import android.os.Looper
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.ContentPaste
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import com.ghostdesk.android.clip.CLIP_PICTURE_MAX
import com.ghostdesk.android.data.AuthResult
import com.ghostdesk.android.data.HostApiClient
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.tv.LocalTv
import java.io.ByteArrayOutputStream
import kotlin.concurrent.thread
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private const val IMAGE_MAX = 12 * 1024 * 1024
private const val EMPTY = "Phone clipboard is empty"

/** Puts the phone's clipboard, text or an image, into that of [machine]. Returns what to tell. */
internal suspend fun pastePhoneClipboard(app: Context, api: HostApiClient, machine: SavedMachine): String {
    val cm = app.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
    val clip = if (cm?.hasPrimaryClip() == true) cm.primaryClip else null
    if (clip == null || clip.itemCount <= 0) return EMPTY
    val item = clip.getItemAt(0)
    val uri = item.uri
    if (uri != null) {
        val mime = app.contentResolver.getType(uri)
        if (mime != null && mime.startsWith("image/")) {
            val bytes = withContext(Dispatchers.IO) {
                runCatching {
                    app.contentResolver.openInputStream(uri)?.use { input ->
                        val out = ByteArrayOutputStream()
                        val buf = ByteArray(16 * 1024)
                        var total = 0
                        while (true) {
                            val n = input.read(buf)
                            if (n <= 0) break
                            total += n
                            if (total > IMAGE_MAX) return@use null
                            out.write(buf, 0, n)
                        }
                        out.toByteArray()
                    }
                }.getOrNull()
            }
            if (bytes != null && bytes.isNotEmpty()) {
                return when (val res = api.postClipboardImage(machine.baseUrl, machine.token, mime, bytes)) {
                    AuthResult.Success -> "Pasted image to ${machine.name}"
                    is AuthResult.Failure -> "Image paste failed: ${res.message}"
                }
            }
        }
    }
    val text = item.coerceToText(app)?.toString().orEmpty()
    if (text.isEmpty()) return EMPTY
    return when (val res = api.postClipboardText(machine.baseUrl, machine.token, text)) {
        AuthResult.Success -> "Pasted clipboard to ${machine.name}"
        is AuthResult.Failure -> "Clipboard paste failed: ${res.message}"
    }
}

/** Own devices in reach get the icon; a TV has no clipboard to paste from. */
internal fun showsPaste(item: HubItem, tv: Boolean): Boolean = item.own && item.device != null && !tv

/** The phone's clipboard into that of the device, from its card. */
@Composable
internal fun PasteButton(item: HubItem, actions: HubActions) {
    val paste = actions.onPaste?.takeIf { showsPaste(item, LocalTv.current) } ?: return
    IconButton(onClick = paste, modifier = Modifier.tvFocus()) {
        Icon(
            Icons.Outlined.ContentPaste, contentDescription = "Paste to ${item.name}'s clipboard",
            tint = MaterialTheme.colorScheme.onSurfaceVariant
        )
    }
}

/** What is said of a paste that ended; [why] "" when it arrived. */
internal fun pasteWords(why: String, name: String): String = when (why) {
    "" -> "Pasted to $name"
    "empty" -> "The clipboard is empty."
    "large", "limit" -> "This is too large for the clipboard."
    "unpaired", "invalid", "unsupported" -> "Update the app on $name's device."
    "busy" -> "That device is busy. Try again shortly"
    "hidden" -> "That device does not take requests from this phone"
    "connection", "quiet", "timeout" -> "The connection was lost"
    else -> "It could not be pasted on $name."
}

/**
 * Sends the phone's clipboard to an own [device] by the service `clip`. To be called from a tap: Android lets only the
 * app with the focus read it. [older] is the way through a grant, for a computer that cannot take it so.
 */
internal fun pasteToOwn(app: Context, device: NearbyDevice, name: String, say: (String) -> Unit, older: (() -> Unit)?) {
    val cm = app.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
    val clip = if (cm?.hasPrimaryClip() == true) cm.primaryClip else null
    if (clip == null || clip.itemCount <= 0) return say(pasteWords("empty", name))
    val main = Handler(Looper.getMainLooper())
    thread(name = "clip-read", isDaemon = true) {
        val (type, data) = runCatching { contentOf(app, clip) }.getOrNull() ?: ("text/plain" to ByteArray(0))
        NearbyHub.extras.clip.send(device, type, data) { why ->
            main.post {
                if (older != null && why in listOf("invalid", "unavailable", "unsupported")) older() else say(pasteWords(why, name))
            }
        }
    }
}

/** The type and the bytes of [clip]; a picture of another kind becomes a PNG. One byte more than fits says too large. */
private fun contentOf(app: Context, clip: ClipData): Pair<String, ByteArray> {
    val item = clip.getItemAt(0)
    val uri = item.uri
    val mime = uri?.let { app.contentResolver.getType(it) }
    if (uri == null || mime?.startsWith("image/") != true) {
        return "text/plain" to item.coerceToText(app)?.toString().orEmpty().toByteArray()
    }
    val out = ByteArrayOutputStream()
    app.contentResolver.openInputStream(uri)?.use { input ->
        val buf = ByteArray(16 * 1024)
        while (out.size() <= CLIP_PICTURE_MAX) {
            val n = input.read(buf)
            if (n <= 0) break
            out.write(buf, 0, n)
        }
    }
    val bytes = out.toByteArray()
    if (mime == "image/png" || mime == "image/jpeg" || bytes.size > CLIP_PICTURE_MAX) {
        return (if (mime == "image/jpeg") mime else "image/png") to bytes
    }
    val png = ByteArrayOutputStream()
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.compress(Bitmap.CompressFormat.PNG, 100, png)
    return "image/png" to png.toByteArray()
}
