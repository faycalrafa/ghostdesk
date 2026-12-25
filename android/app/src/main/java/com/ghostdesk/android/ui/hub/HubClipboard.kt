package com.ghostdesk.android.ui.hub

import android.content.ClipboardManager
import android.content.Context
import com.ghostdesk.android.data.AuthResult
import com.ghostdesk.android.data.HostApiClient
import com.ghostdesk.android.data.SavedMachine
import java.io.ByteArrayOutputStream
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
