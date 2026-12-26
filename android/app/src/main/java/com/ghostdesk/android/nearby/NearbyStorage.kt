package com.ghostdesk.android.nearby

import android.content.ContentResolver
import android.content.ContentValues
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.MediaStore
import android.provider.OpenableColumns
import android.system.ErrnoException
import android.system.OsConstants
import android.webkit.MimeTypeMap
import androidx.annotation.RequiresApi
import com.ghostdesk.android.data.isOthersContent
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.OutputStream
import java.util.UUID

/** The name a received file is saved under: a plain one that every file system takes. */
fun nearbySavedName(name: String): String {
    val plain = nearbyFileName(name).map { if (it.isISOControl() || it in "\\/:*?\"<>|") '_' else it }.joinToString("").trim()
    return if (plain.all { it == '.' }) "file" else plain
}

/** Saves received files in Downloads, or before Android 10 in this app's own Download folder. */
class NearbyStorage(private val context: Context) : NearbyStore {
    override fun freeBytes(): Long = folder().usableSpace

    override fun create(name: String): NearbyStore.Saver {
        val saved = nearbySavedName(name)
        return if (Build.VERSION.SDK_INT >= 29) MediaSaver(context.contentResolver, saved) else FolderSaver(folder(), saved)
    }

    private fun folder(): File =
        context.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS) ?: throw NearbyException("storage")
}

private abstract class StreamSaver : NearbyStore.Saver {
    protected abstract val stream: OutputStream

    protected abstract fun finish()
    protected abstract fun abort()

    override fun write(buffer: ByteArray, count: Int) = spaceChecked { stream.write(buffer, 0, count) }

    override fun commit() {
        spaceChecked { stream.close() }
        finish()
    }

    override fun discard() {
        runCatching { stream.close() }
        abort()
    }

    private fun spaceChecked(block: () -> Unit) = try {
        block()
    } catch (e: IOException) {
        throw if ((e.cause as? ErrnoException)?.errno == OsConstants.ENOSPC) NearbyException("space", e) else e
    }
}

/** Other apps see the entry only once it is complete. Android picks another name when this one is taken. */
@RequiresApi(29)
private class MediaSaver(private val resolver: ContentResolver, name: String) : StreamSaver() {
    private val entry: Uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, ContentValues().apply {
        put(MediaStore.MediaColumns.DISPLAY_NAME, name)
        put(MediaStore.MediaColumns.MIME_TYPE, mimeType(name))
        put(MediaStore.MediaColumns.IS_PENDING, 1)
    }) ?: throw NearbyException("storage")

    override val location: String get() = entry.toString()

    override val stream: OutputStream = try {
        resolver.openOutputStream(entry, "w") ?: throw NearbyException("storage")
    } catch (e: Exception) {
        abort()
        throw e
    }

    /** From the name's own ending, or Android would add a second one. */
    private fun mimeType(name: String) =
        MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substringAfterLast('.', "").lowercase())
            ?: "application/octet-stream"

    override fun finish() {
        val done = ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }
        if (resolver.update(entry, done, null, null) != 1) throw NearbyException("storage")
    }

    override fun abort() {
        resolver.delete(entry, null, null)
    }
}

/** Writes under a temporary name, so a file cut short by a crash never looks complete. */
private class FolderSaver(private val folder: File, private val name: String) : StreamSaver() {
    private val part = File(folder.apply { mkdirs() }, ".${UUID.randomUUID()}.part")
    override val stream: OutputStream = FileOutputStream(part)

    override var location = ""
        private set

    override fun finish() {
        val base = name.substringBeforeLast('.').ifEmpty { name }
        val end = name.removePrefix(base)
        val target = generateSequence(1) { it + 1 }.map { File(folder, if (it == 1) name else "$base ($it)$end") }
            .first { it.createNewFile() }
        if (!part.renameTo(target)) {
            target.delete()
            throw NearbyException("storage")
        }
        location = target.path
    }

    override fun abort() {
        part.delete()
    }
}

private fun givenName(resolver: ContentResolver, uri: Uri): String? =
    resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null }

/** What the file is called, for showing it before it is sent. Asks another app, which may take its time. */
internal fun sharedName(context: Context, uri: Uri): String =
    runCatching { givenName(context.contentResolver, uri) }.getOrNull() ?: nearbyFileName(uri.lastPathSegment.orEmpty())

/**
 * The files behind [uris], with their exact sizes. Throws when one cannot be read. Only other apps' content
 * is taken: a `file:` link or one of our own could make this app send its private files.
 */
internal fun nearbySources(context: Context, uris: List<Uri>): List<NearbySource> = uris.map { uri ->
    val resolver = context.contentResolver
    if (!isOthersContent(uri.scheme, uri.authority, context.packageName)) throw NearbyException("storage")
    val name = givenName(resolver, uri)
    // Providers may report a wrong size, or none, so the file itself is asked, and read through if need be.
    val size = resolver.openAssetFileDescriptor(uri, "r")?.use { it.length }?.takeIf { it >= 0 }
        ?: resolver.openInputStream(uri)?.use { input ->
            val buffer = ByteArray(NEARBY_CHUNK)
            generateSequence { input.read(buffer).takeIf { it >= 0 } }.sumOf { it.toLong() }
        } ?: throw NearbyException("storage")
    NearbySource(sentName(name ?: uri.lastPathSegment.orEmpty()), size) { resolver.openInputStream(uri) }
}

/** [name] as other devices take it: at most 255 bytes, keeping its ending. */
internal fun sentName(name: String): String {
    val plain = nearbyFileName(name)
    val end = plain.substringAfterLast('.', "").let { if (it.isEmpty() || it.length > 16) "" else ".$it" }
    var base = plain.removeSuffix(end)
    while ((base + end).toByteArray().size > NEARBY_FILE_NAME_MAX) {
        base = base.substring(0, base.offsetByCodePoints(base.length, -1))
    }
    return base + end
}
