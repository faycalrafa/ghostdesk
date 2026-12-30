package com.ghostdesk.android.chat

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.nearbyFileName
import com.ghostdesk.android.nearby.sentName
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.security.MessageDigest
import java.util.UUID
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* The folder chat/media and the two local lists of files, offers.json and saved.json, as gd_chat_media.c; and the new
 * messages with a file, as gd_chat_compose.c. Nothing that a message says becomes part of a path but a checked hash. */

internal const val CHAT_MEDIA_LIMIT = 512L shl 20
internal const val CHAT_VOICE_MIME = "audio/x-lightsout-voice"
private const val MAP_KEEP = 500
private const val MAP_FILE_MAX = 1L shl 20

/** A file of another app. [modified] is 0 when that app does not say. */
class ChatSource(
    val name: String, val mime: String, val size: Long, val modified: Long, val open: () -> InputStream?
)

interface ChatSources {
    /** The file behind [uri]; null when it cannot be read. */
    fun source(uri: String): ChatSource?

    /** Keeps the right to read [uri] beyond this run, when its app allows that. */
    fun persist(uri: String) {}
}

/** A photo ready to be sent: at most [CHAT_SMALL] bytes of JPEG, and a small one as base64. */
class PreparedPhoto(val name: String, val bytes: ByteArray, val w: Int, val h: Int, val thumb: String)

/** What travels with a picture that is sent as the file it is: its size and a small JPEG as base64. */
class PictureLook(val w: Int, val h: Int, val thumb: String)

private fun sha(data: ByteArray) =
    MessageDigest.getInstance("SHA-256").digest(data).joinToString("") { "%02x".format(it.toInt() and 0xFF) }

private fun shaOk(sha: String) = sha.length == 64 && sha.all { it in '0'..'9' || it in 'a'..'f' }

/** Small media, one file per content, named by its SHA-256. */
class ChatMedia(private val folder: File) {
    /** A new file of exactly [size] bytes under a temporary name that nobody else holds. */
    class Writer(private val part: File, private val target: File, private val sha: String, private val size: Long) {
        private val digest = MessageDigest.getInstance("SHA-256")
        private val out = FileOutputStream(part)
        private var done = 0L
        private var failed = false

        /** Nothing is written for more bytes than were announced. */
        fun write(data: ByteArray) {
            if (failed || data.size > size - done) {
                failed = true
                return
            }
            try {
                out.write(data)
                digest.update(data)
                done += data.size
            } catch (e: IOException) {
                failed = true
            }
        }

        /** It takes its name only when length and hash are right. */
        fun finish(): Boolean = try {
            val right = !failed && done == size &&
                digest.digest().joinToString("") { "%02x".format(it.toInt() and 0xFF) } == sha
            if (right) out.fd.sync()
            out.close()
            (right && part.renameTo(target)).also { if (!it) part.delete() }
        } catch (e: IOException) {
            drop()
            false
        }

        fun drop() {
            runCatching { out.close() }
            part.delete()
        }
    }

    fun begin(sha: String, size: Long): Writer? {
        if (!shaOk(sha) || size !in 1..CHAT_SMALL) return null
        return try {
            folder.mkdirs()
            var part = File(folder, "$sha.part")
            if (!part.createNewFile()) part = File(folder, "$sha.${UUID.randomUUID()}.part") // two bring the same at once
            Writer(part, File(folder, sha), sha, size)
        } catch (e: IOException) {
            AppLog.e("Chat", "A file cannot be saved: ${e.javaClass.simpleName}")
            null
        }
    }

    fun has(sha: String): Boolean = shaOk(sha) && File(folder, sha).isFile

    /** Noted as used; null when it is not here. */
    fun file(sha: String): File? = if (has(sha)) File(folder, sha).also { it.setLastModified(System.currentTimeMillis()) } else null

    /** Its hash, or null when it cannot be kept. */
    fun add(data: ByteArray): String? {
        if (data.isEmpty() || data.size > CHAT_SMALL) return null
        val sha = sha(data)
        if (file(sha) != null) return sha
        val writer = begin(sha, data.size.toLong()) ?: return null
        writer.write(data)
        return sha.takeIf { writer.finish() }
    }

    /** Removes the least recently used until [limit] bytes are left, never one that [keep] wants. */
    fun trim(limit: Long, keep: (String) -> Boolean) {
        val all = folder.listFiles()?.filter { shaOk(it.name) && it.isFile } ?: return
        var total = all.sumOf { it.length() }
        for (file in all.sortedBy { it.lastModified() }) {
            if (total <= limit) return
            val size = file.length()
            if (!keep(file.name) && file.delete()) total -= size
        }
    }

    /** Removes what an interrupted run left behind; only while nothing writes. */
    fun sweep() {
        folder.listFiles()?.filter { it.name.endsWith(".part") }?.forEach { it.delete() }
    }
}

/** What an offer of a large file was made with; it is served only while that still holds. */
internal class ChatOffer(val uri: String, val size: Long, val mtime: Long, /** Its owner paused it. */ val paused: Boolean = false)

/** The media folder, offers.json and saved.json in the chat's [folder], and the ways to the files of other apps. */
class ChatFiles(private val folder: File, val sources: ChatSources, val store: NearbyStore) {
    val media = ChatMedia(File(folder, "media"))

    private fun read(name: String): JsonObject {
        val file = File(folder, name)
        if (!file.isFile || file.length() > MAP_FILE_MAX) return JsonObject(emptyMap())
        return runCatching { Json.parseToJsonElement(file.readText()) as JsonObject }.getOrDefault(JsonObject(emptyMap()))
    }

    private fun offers() = read("offers.json")["files"] as? JsonObject ?: JsonObject(emptyMap())

    internal fun offer(id: String): ChatOffer? {
        val o = offers()[id] as? JsonObject ?: return null
        val uri = (o["uri"] as? JsonPrimitive)?.takeIf { it.isString }?.content ?: return null
        fun number(key: String) = (o[key] as? JsonPrimitive)?.longOrNull
        return ChatOffer(uri, number("size") ?: return null, number("mtime") ?: return null, (o["paused"] as? JsonPrimitive)?.booleanOrNull == true)
    }

    /** False when it is not offered any more. */
    internal fun pauseOffer(id: String, paused: Boolean): Boolean =
        offer(id)?.let { putOffer(id, ChatOffer(it.uri, it.size, it.mtime, paused)) } == true

    internal fun putOffer(id: String, offer: ChatOffer): Boolean {
        val files = offers().entries.filter { it.key != id }.takeLast(MAP_KEEP)
        val next = buildJsonObject {
            put("v", 1)
            put("files", buildJsonObject {
                files.forEach { put(it.key, it.value) }
                put(id, buildJsonObject { put("uri", offer.uri); put("size", offer.size); put("mtime", offer.mtime); if (offer.paused) put("paused", true) })
            })
        }
        folder.mkdirs()
        return chatReplace(File(folder, "offers.json"), next.toString())
    }

    /** Where the file of this message was saved; empty for nowhere. */
    fun savedAt(id: String): String = (read("saved.json")[id] as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()

    internal fun putSaved(id: String, where: String) {
        val old = read("saved.json").entries.filter { it.key != id }.takeLast(MAP_KEEP)
        folder.mkdirs()
        chatReplace(File(folder, "saved.json"), buildJsonObject {
            old.forEach { put(it.key, it.value) }
            put(id, where)
        }.toString())
    }
}

/** The bytes are on this device: small media in the folder, a large file that it holds or saved. */
fun ChatService.here(m: ChatMessage): Boolean = when {
    m.file == null -> false
    m.file.sha.isNotEmpty() -> files.media.has(m.file.sha)
    else -> files.savedAt(m.id).isNotEmpty() || m.file.holder == people.ownId()
}

private fun mime(given: String): String = given.lowercase()
    .takeIf { it.length in 3..100 && it.all { c -> c in 'a'..'z' || c in '0'..'9' || c in ".+/-" } }
    ?: "application/octet-stream"

private const val UNREADABLE = "This file cannot be read."

// @Synchronized on a function outside of the class would take another lock than the chat's.

/** Sends the file behind [uri]: small with the message, a larger one offered from this phone. */
fun ChatService.sendFile(id: String, uri: String, caption: String = "", look: PictureLook? = null): String? = synchronized(this) {
    val source = files.sources.source(uri) ?: return UNREADABLE
    if (source.size <= 0) return UNREADABLE
    write(id, ChatKind.FILE, caption) { message ->
        var file = ChatFile(
            sentName(source.name), mime(source.mime), source.size, w = look?.w ?: 0, h = look?.h ?: 0, thumb = look?.thumb.orEmpty()
        )
        if (source.size <= CHAT_SMALL) {
            val data = runCatching { source.open()?.use { input -> input.readNBytesCompat(CHAT_SMALL + 1) } }.getOrNull()
            val kept = data?.let(files.media::add) ?: return@write null to UNREADABLE
            file = file.copy(size = data.size.toLong(), sha = kept)
        } else {
            files.sources.persist(uri)
            if (!files.putOffer(message.id, ChatOffer(uri, source.size, source.modified))) return@write null to NOT_SAVED
            file = file.copy(holder = people.ownId())
        }
        message.copy(file = file) to null
    }
}

/** Sends a picture that [ChatPhotos] prepared. */
fun ChatService.sendPhoto(id: String, photo: PreparedPhoto, caption: String = ""): String? = synchronized(this) {
    write(id, ChatKind.FILE, caption) { message ->
        val kept = files.media.add(photo.bytes) ?: return@write null to NOT_SAVED
        val file = ChatFile(
            sentName(photo.name), "image/jpeg", photo.bytes.size.toLong(), kept, photo.w, photo.h, thumb = photo.thumb
        )
        message.copy(file = file) to null
    }
}

/** A recording of [ms] milliseconds, as a small medium of its own. */
fun ChatService.sendVoice(id: String, data: ByteArray, ms: Long): String? = synchronized(this) {
    write(id, ChatKind.VOICE, "") { message ->
        val kept = files.media.add(data) ?: return@write null to NOT_SAVED
        message.copy(file = ChatFile("Voice message", CHAT_VOICE_MIME, data.size.toLong(), kept, ms = ms)) to null
    }
}

/** Small media to Downloads. */
fun ChatService.save(id: String, message: String): String? = synchronized(this) {
    val m = find(id, message)
    val source = m?.file?.sha?.let(files.media::file) ?: return "This file is not here."
    var saver: NearbyStore.Saver? = null
    try {
        saver = files.store.create(nearbyFileName(m.file.name))
        val data = source.readBytes()
        saver.write(data, data.size)
        saver.commit()
        files.putSaved(m.id, saver.location)
        publish()
        null
    } catch (e: Exception) {
        runCatching { saver?.discard() }
        "This file could not be saved."
    }
}

/** At most [max] bytes; `InputStream.readNBytes` needs Android 13. */
private fun InputStream.readNBytesCompat(max: Long): ByteArray? {
    val out = java.io.ByteArrayOutputStream()
    val buffer = ByteArray(16384)
    while (true) {
        val n = read(buffer)
        if (n < 0) return out.toByteArray()
        out.write(buffer, 0, n)
        if (out.size() >= max) return null
    }
}
