package com.ghostdesk.android.nearby

import android.content.ContentResolver
import android.content.ContentValues
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.DocumentsContract
import android.provider.MediaStore
import android.provider.OpenableColumns
import android.system.ErrnoException
import android.system.OsConstants
import android.webkit.MimeTypeMap
import androidx.annotation.RequiresApi
import com.ghostdesk.android.data.isOthersContent
import com.ghostdesk.android.folders.LocalFiles
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.OutputStream
import java.io.RandomAccessFile
import java.nio.channels.Channels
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

    override fun drop(location: String) {
        runCatching {
            if (location.startsWith("content://")) {
                // Only an entry of ours that is not finished: a finished one is the owner's.
                context.contentResolver.delete(Uri.parse(location), "${MediaStore.MediaColumns.IS_PENDING} = 1", null)
            } else partOf(location)?.delete()
        }
    }

    /** A part that this app wrote itself, and nothing else. */
    private fun partOf(location: String): File? = File(location).canonicalFile.takeIf {
        it.parentFile == folder().canonicalFile && it.name.startsWith(".") && it.name.endsWith(".part") && it.isFile
    }

    override fun reopen(location: String, at: Long, name: String): NearbyStore.Saver? {
        if (location.isEmpty() || at < 0L) return null
        return if (Build.VERSION.SDK_INT >= 29 && location.startsWith("content://")) {
            runCatching {
                val uri = Uri.parse(location)
                val pfd = context.contentResolver.openFileDescriptor(uri, "rw") ?: return null
                val raf = java.io.FileOutputStream(pfd.fileDescriptor).channel
                if (raf.size() < at) { pfd.close(); return null }
                raf.truncate(at); raf.position(at)
                MediaSaver(context.contentResolver, uri, pfd, Channels.newOutputStream(raf))
            }.getOrNull()
        } else {
            runCatching {
                val f = partOf(location) ?: return null
                val raf = RandomAccessFile(f, "rw")
                if (raf.length() < at) { raf.close(); return null }
                raf.setLength(at); raf.seek(at)
                FolderSaver(folder().canonicalFile, nearbySavedName(name), f, Channels.newOutputStream(raf.channel), raf)
            }.getOrNull()
        }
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

    override fun keep(): String {
        runCatching { stream.close() }
        return location
    }

    private fun spaceChecked(block: () -> Unit) = try {
        block()
    } catch (e: IOException) {
        throw if ((e.cause as? ErrnoException)?.errno == OsConstants.ENOSPC) NearbyException("space", e) else e
    }
}

/** Other apps see the entry only once it is complete. Android picks another name when this one is taken. */
@RequiresApi(29)
private class MediaSaver : StreamSaver {
    private val resolver: ContentResolver
    private val entry: Uri
    private val pfd: android.os.ParcelFileDescriptor?
    override val stream: OutputStream

    constructor(resolver: ContentResolver, name: String) {
        this.resolver = resolver
        this.pfd = null
        this.entry = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, ContentValues().apply {
            put(MediaStore.MediaColumns.DISPLAY_NAME, name)
            put(MediaStore.MediaColumns.MIME_TYPE, mimeType(name))
            put(MediaStore.MediaColumns.IS_PENDING, 1)
        }) ?: throw NearbyException("storage")
        this.stream = try {
            resolver.openOutputStream(entry, "w") ?: throw NearbyException("storage")
        } catch (e: Exception) {
            abort()
            throw e
        }
    }

    constructor(resolver: ContentResolver, entry: Uri, pfd: android.os.ParcelFileDescriptor, stream: OutputStream) {
        this.resolver = resolver
        this.entry = entry
        this.pfd = pfd
        this.stream = stream
    }

    override val location: String get() = entry.toString()

    /** From the name's own ending, or Android would add a second one. */
    private fun mimeType(name: String) =
        MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substringAfterLast('.', "").lowercase())
            ?: "application/octet-stream"

    override fun finish() {
        pfd?.let { runCatching { it.close() } }
        val done = ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }
        if (resolver.update(entry, done, null, null) != 1) throw NearbyException("storage")
    }

    override fun abort() {
        pfd?.let { runCatching { it.close() } }
        resolver.delete(entry, null, null)
    }

    override fun keep(): String {
        runCatching { stream.close() }
        pfd?.let { runCatching { it.close() } }
        return entry.toString()
    }
}

/** Writes under a temporary name, so a file cut short by a crash never looks complete. */
private class FolderSaver : StreamSaver {
    private val folder: File
    private val name: String
    private val part: File
    private val raf: RandomAccessFile?
    override val stream: OutputStream

    constructor(folder: File, name: String) {
        this.folder = folder
        this.name = name
        this.part = File(folder.apply { mkdirs() }, ".${UUID.randomUUID()}.part")
        this.raf = null
        this.stream = FileOutputStream(part)
    }

    constructor(folder: File, name: String, part: File, stream: OutputStream, raf: RandomAccessFile) {
        this.folder = folder
        this.name = name
        this.part = part
        this.stream = stream
        this.raf = raf
    }

    override var location: String = ""
        get() = field.ifEmpty { part.path }
        private set

    override fun finish() {
        raf?.let { runCatching { it.close() } }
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
        raf?.let { runCatching { it.close() } }
        part.delete()
    }

    override fun keep(): String {
        runCatching { stream.close() }
        raf?.let { runCatching { it.close() } }
        return part.path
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
internal fun nearbySources(context: Context, uris: List<Uri>, own: Boolean = false): List<Pair<NearbySource, OutboxFile>> = uris.map { uri ->
    val resolver = context.contentResolver
    if (own && uri.scheme == "file") return@map ownFile(uri)
    if (!isOthersContent(uri.scheme, uri.authority, context.packageName)) throw NearbyException("storage")
    val name = givenName(resolver, uri)
    // Providers may report a wrong size, or none, so the file itself is asked, and read through if need be.
    val size = resolver.openAssetFileDescriptor(uri, "r")?.use { it.length }?.takeIf { it >= 0 }
        ?: resolver.openInputStream(uri)?.use { input ->
            val buffer = ByteArray(NEARBY_CHUNK)
            generateSequence { input.read(buffer).takeIf { it >= 0 } }.sumOf { it.toLong() }
        } ?: throw NearbyException("storage")
    val sent = sentName(name ?: uri.lastPathSegment.orEmpty())
    NearbySource(sent, size) { resolver.openInputStream(uri) } to OutboxFile(sent, size, changedAt(resolver, uri), uri.toString())
}

/** One of the owner's files, chosen in `My files`. The path is checked each time it is used. */
private fun ownFile(uri: Uri): Pair<NearbySource, OutboxFile> {
    val file = LocalFiles.checked(uri.path.orEmpty())?.takeIf { it.isFile } ?: throw NearbyException("storage")
    val name = sentName(file.name)
    return NearbySource(name, file.length()) { LocalFiles.checked(file.path)?.inputStream() } to
        OutboxFile(name, file.length(), file.lastModified(), uri.toString())
}

/** 0 when the other app does not tell. */
private fun changedAt(resolver: ContentResolver, uri: Uri): Long = runCatching {
    resolver.query(uri, arrayOf(DocumentsContract.Document.COLUMN_LAST_MODIFIED), null, null, null)
        ?.use { if (it.moveToFirst() && !it.isNull(0)) it.getLong(0) else 0L }
}.getOrNull() ?: 0L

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
