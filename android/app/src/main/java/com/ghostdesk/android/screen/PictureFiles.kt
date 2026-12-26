package com.ghostdesk.android.screen

import android.content.ClipData
import android.content.ContentValues
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Environment
import android.provider.MediaStore
import androidx.annotation.RequiresApi
import androidx.core.content.FileProvider
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.nearbyPlain
import java.io.File
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter
import java.util.Locale

/* A picture leaves the memory only here, when the owner saves or shares it. All of this writes files. */

internal const val PICTURE_FOLDER = "Pictures/GhostDesk"
private const val NAME_MAX = 60

/** `GhostDesk Pixel 8 2026-12-26 09.41.07.png`. The name comes from the other device. */
internal fun pictureName(device: String, at: LocalDateTime): String {
    val plain = nearbyPlain(device).replace(Regex("""[/\\:*?"<>|\p{Cntrl}]"""), " ").trim().ifEmpty { "device" }
    val short = plain.substring(0, plain.offsetByCodePoints(0, minOf(NAME_MAX, plain.codePointCount(0, plain.length)))).trim()
    return "GhostDesk $short ${DateTimeFormatter.ofPattern("yyyy-MM-dd HH.mm.ss", Locale.ROOT).format(at)}.png"
}

/** Into the gallery. False when Android does not let it. */
@RequiresApi(29)
internal fun savePicture(context: Context, png: ByteArray, name: String): Boolean {
    val resolver = context.contentResolver
    val values = ContentValues().apply {
        put(MediaStore.MediaColumns.DISPLAY_NAME, name)
        put(MediaStore.MediaColumns.MIME_TYPE, "image/png")
        put(MediaStore.MediaColumns.RELATIVE_PATH, "${Environment.DIRECTORY_PICTURES}/GhostDesk")
        put(MediaStore.MediaColumns.IS_PENDING, 1)
    }
    return attempt("saved") {
        val uri = checkNotNull(resolver.insert(MediaStore.Images.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY), values))
        try {
            check(writePicture(context, png, uri))
            resolver.update(uri, ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }, null, null)
        } catch (e: Exception) {
            resolver.delete(uri, null, null)
            throw e
        }
    }
}

/** Into the file [to], which the owner chose. */
internal fun writePicture(context: Context, png: ByteArray, to: Uri): Boolean = attempt("written") {
    checkNotNull(context.contentResolver.openOutputStream(to, "w")).use { it.write(png) }
}

/** The file for another app, the only one there: older ones are deleted. */
internal fun sharedPicture(context: Context, png: ByteArray, name: String): Uri? {
    var uri: Uri? = null
    attempt("shared") {
        val folder = File(context.cacheDir, "pictures")
        folder.listFiles()?.forEach { it.delete() }
        folder.mkdirs()
        val file = File(folder, name).apply { writeBytes(png) }
        uri = FileProvider.getUriForFile(context, "${context.packageName}.fileprovider", file)
    }
    return uri
}

/** Android's own choice of an app, which may read this one file. False when there is none. */
internal fun sharePicture(context: Context, uri: Uri): Boolean = attempt("shared") {
    val send = Intent(Intent.ACTION_SEND).setType("image/png").putExtra(Intent.EXTRA_STREAM, uri)
        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
    send.clipData = ClipData.newRawUri(null, uri) // carries the permission through the choice
    context.startActivity(Intent.createChooser(send, null))
}

private fun attempt(what: String, block: () -> Unit): Boolean = try {
    block()
    true
} catch (e: Exception) {
    AppLog.w("Screen", "The picture could not be $what: ${e.javaClass.simpleName}")
    false
}
