package com.ghostdesk.android.chat

import com.ghostdesk.android.data.AppLog
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json

/* The same rules and files as gd_chat_store.c and chat.json of gd_chat.c. Not safe from several threads at once. */

internal const val CHAT_TEXT_MAX = 4000 // code points
internal const val CHAT_KEEP = 1000
internal const val CHAT_LINES_MAX = 1200
internal const val CHAT_PEERS_MAX = 256
private const val FILE_MAX = 64L shl 20

/** Own messages wait or are delivered; received ones are new or read. */
@Serializable
enum class ChatState {
    @SerialName("waiting") WAITING,
    @SerialName("delivered") DELIVERED,
    @SerialName("new") NEW,
    @SerialName("read") READ
}

@Serializable
data class ChatMessage(
    /** Made by whoever wrote it. */
    val id: String,
    val out: Boolean,
    val text: String,
    /** Milliseconds since 1970, by the writer's clock. */
    val at: Long,
    val state: ChatState
)

/** 32 lower case hex digits: the only thing that may become a file name. */
fun chatIdOk(id: String): Boolean = id.length == 32 && id.all { it in '0'..'9' || it in 'a'..'f' }

/** Control characters other than newline and tab as spaces; null when empty, broken or too long. */
fun chatClean(text: String): String? {
    val out = StringBuilder()
    var points = 0
    var i = 0
    while (i < text.length) {
        val c = text.codePointAt(i)
        if (c in 0xD800..0xDFFF || ++points > CHAT_TEXT_MAX) return null
        if (c < 0x20 && c != '\n'.code && c != '\t'.code || c in 0x7F..0x9F) out.append(' ') else out.appendCodePoint(c)
        i += Character.charCount(c)
    }
    return out.toString().ifEmpty { null }
}

/** The first [points] code points. */
fun chatCut(text: String, points: Int): String =
    if (text.codePointCount(0, text.length) <= points) text else text.substring(0, text.offsetByCodePoints(0, points))

private fun replace(file: File, text: String): Boolean = try {
    val next = File(file.parentFile, "${file.name}.new")
    FileOutputStream(next).use {
        it.write(text.toByteArray())
        it.fd.sync()
    }
    Files.move(next.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
    true
} catch (e: IOException) {
    AppLog.e("Chat", "${file.name} cannot be saved: ${e.javaClass.simpleName}")
    false
}

private fun line(m: ChatMessage) = Json.encodeToString(ChatMessage.serializer(), m) + "\n"

/** The history with one device, `<device id>.jsonl`, oldest first. Broken lines are skipped. */
class ChatLog(folder: File, val device: String) {
    private val file: File

    private val list = ArrayList<ChatMessage>()
    val messages: List<ChatMessage> get() = list

    private var lines = 0

    /** The file does not end with a line break. */
    private var ragged = false

    init {
        require(chatIdOk(device))
        file = File(folder, "$device.jsonl")
        load()
    }

    private fun load() {
        try {
            if (!file.isFile || file.length() > FILE_MAX) return
            val text = file.readText()
            ragged = text.isNotEmpty() && !text.endsWith('\n')
            for (part in text.removeSuffix("\n").split('\n')) {
                if (text.isEmpty()) break
                lines++
                parse(part)?.let(list::add)
                if (list.size > CHAT_KEEP) list.removeAt(0)
            }
            if (lines > CHAT_LINES_MAX) save()
        } catch (e: IOException) {
            AppLog.e("Chat", "A history could not be read: ${e.javaClass.simpleName}")
        }
    }

    private fun parse(part: String): ChatMessage? {
        val m = runCatching { Json.decodeFromString(ChatMessage.serializer(), part) }.getOrNull() ?: return null
        val clean = chatClean(m.text) ?: return null
        return m.copy(text = clean).takeIf { chatIdOk(m.id) && m.out == (m.state <= ChatState.DELIVERED) }
    }

    /** False when it is not on disk. */
    fun add(message: ChatMessage): Boolean {
        try {
            file.parentFile?.mkdirs()
            FileOutputStream(file, true).use { it.write(((if (ragged) "\n" else "") + line(message)).toByteArray()) }
        } catch (e: IOException) {
            AppLog.e("Chat", "A message cannot be saved: ${e.javaClass.simpleName}")
            ragged = true // part of the line may be there
            return false
        }
        ragged = false
        list.add(message)
        if (++lines > CHAT_LINES_MAX) {
            while (list.size > CHAT_KEEP) list.removeAt(0)
            save()
        }
        return true
    }

    fun set(index: Int, message: ChatMessage) {
        list[index] = message
    }

    /** Writes the whole list again, by way of a new file. */
    fun save(): Boolean = replace(file, list.joinToString("", transform = ::line)).also {
        if (it) {
            lines = list.size
            ragged = false
        }
    }

    fun delete(): Boolean {
        if (file.exists() && !file.delete()) return false
        list.clear()
        lines = 0
        ragged = false
        return true
    }
}

/** `chat.json` and the histories of [folder]. */
class ChatStore(private val folder: File) {
    @Serializable
    private class Meta(
        val v: Int = 1, val accepted: List<String> = emptyList(), val blocked: List<String> = emptyList(),
        val names: Map<String, String> = emptyMap()
    )

    private val file = File(folder, "chat.json")

    /** A file is there but could not be read or set aside: never replace it. */
    private var unread = false

    val accepted = mutableListOf<String>()
    val blocked = mutableListOf<String>()

    /** As last seen: plain text from the other device. */
    val names = mutableMapOf<String, String>()
    val logs = LinkedHashMap<String, ChatLog>()

    init {
        folder.mkdirs()
        val meta = try {
            if (!file.exists()) Meta() else Json { ignoreUnknownKeys = true }.decodeFromString(Meta.serializer(), file.readText())
        } catch (e: Exception) {
            // Without the text of the error, which may quote the file.
            AppLog.e("Chat", "chat.json could not be read (${e.javaClass.simpleName})")
            unread = !file.renameTo(File(folder, "chat.json.damaged"))
            Meta()
        }
        accepted += meta.accepted.filter(::chatIdOk).distinct().take(CHAT_PEERS_MAX)
        blocked += meta.blocked.filter(::chatIdOk).distinct().take(CHAT_PEERS_MAX)
        val kept = folder.list().orEmpty().filter { it.endsWith(".jsonl") }.map { it.removeSuffix(".jsonl") }
        for (id in (kept + blocked).filter(::chatIdOk).sorted()) {
            log(id)
            meta.names[id]?.let { names[id] = it }
        }
    }

    /** The history of this device, made when there is none. */
    fun log(id: String): ChatLog = logs.getOrPut(id) { ChatLog(folder, id) }

    fun save(): Boolean =
        !unread && replace(file, Json { encodeDefaults = true }.encodeToString(Meta.serializer(), Meta(1, accepted, blocked, names)))
}
