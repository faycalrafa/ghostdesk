package com.ghostdesk.android.folders

import com.ghostdesk.android.data.AppLog
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.SecureRandom
import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json

/* The same rules and file as gd_share_store.c; "path" is here the address of a folder Android granted. */

internal const val SHARES_MAX = 32
internal const val SHARE_DEVICES_MAX = 128
internal const val SHARE_LABEL_MAX = 48 // code points
private const val FILE_MAX = 512L shl 10

@Serializable
enum class ShareLevel(val word: String) {
    @SerialName("read") READ("read"),
    @SerialName("add") ADD("add"),
    @SerialName("full") FULL("full");

    /** Whether a request of type [t] is allowed. */
    fun allows(t: String, replace: Boolean): Boolean = when {
        t == "list" || t == "get" -> true
        t == "mkdir" || t == "put" && !replace -> this >= ADD
        t == "put" || t == "rename" || t == "delete" -> this == FULL
        else -> false
    }

    companion object {
        fun of(word: String?): ShareLevel? = entries.find { it.word == word }
    }
}

@Serializable
data class Share(val id: String, val name: String, val path: String, val level: ShareLevel, val devices: List<String>)

/** The code points of [text], or -1 for control characters and halves of a pair. */
internal fun shareText(text: String): Int {
    var points = 0
    var i = 0
    while (i < text.length) {
        val c = text.codePointAt(i)
        if (c < 0x20 || c in 0x7F..0x9F || c in 0xD800..0xDFFF) return -1
        i += Character.charCount(c)
        points++
    }
    return points
}

internal fun shareLabelOk(name: String): Boolean = shareText(name) in 1..SHARE_LABEL_MAX

internal fun shareHex(id: String, length: Int): Boolean = id.length == length && id.all { it in '0'..'9' || it in 'a'..'f' }

internal fun shareDeviceOk(id: String): Boolean = shareHex(id, 32)

internal fun shareRandomHex(bytes: Int): String =
    ByteArray(bytes).also(SecureRandom()::nextBytes).joinToString("") { "%02x".format(it) }

/** `shares.json`. A damaged file is set aside and shares nothing. Reading [shares] is safe from any thread. */
class ShareStore(private val folder: File) {
    @Serializable
    private class Kept(val v: Int, val shares: List<Share>)

    private val file = File(folder, "shares.json")
    private val json = Json { ignoreUnknownKeys = true }

    /** A file is there but could not be read or set aside: never replace it. */
    private var unread = false

    @Volatile
    var shares: List<Share> = load()
        private set

    private fun valid(s: Share) = shareHex(s.id, 16) && shareLabelOk(s.name) && s.path.isNotEmpty() &&
        shareText(s.path) >= 0 && s.devices.size <= SHARE_DEVICES_MAX && s.devices.all(::shareDeviceOk)

    private fun load(): List<Share> {
        if (!file.exists()) return emptyList()
        return try {
            if (!file.isFile || file.length() >= FILE_MAX) throw IOException("size")
            val kept = json.decodeFromString(Kept.serializer(), file.readText())
            val ok = kept.v == 1 && kept.shares.size <= SHARES_MAX && kept.shares.all(::valid) &&
                kept.shares.distinctBy { it.id }.size == kept.shares.size
            if (!ok) throw IOException("content")
            kept.shares
        } catch (e: Exception) {
            // Without the text of the error, which may quote the file.
            AppLog.e("Folders", "shares.json could not be read, so nothing is shared (${e.javaClass.simpleName})")
            unread = !file.renameTo(File(folder, "shares.json.damaged"))
            emptyList()
        }
    }

    /** Replaces the list and saves it. False when it is not on disk, and then nothing changed. */
    @Synchronized
    fun save(next: List<Share>): Boolean {
        if (unread || next.size > SHARES_MAX || !next.all(::valid)) return false
        return try {
            folder.mkdirs()
            val text = json.encodeToString(Kept.serializer(), Kept(1, next))
            if (text.toByteArray().size >= FILE_MAX) return false
            val part = File(folder, "shares.json.new")
            FileOutputStream(part).use {
                it.write(text.toByteArray())
                it.fd.sync()
            }
            Files.move(part.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
            shares = next
            true
        } catch (e: IOException) {
            AppLog.e("Folders", "shares.json cannot be saved: ${e.javaClass.simpleName}")
            false
        }
    }
}
