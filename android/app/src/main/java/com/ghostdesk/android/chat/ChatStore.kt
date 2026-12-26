package com.ghostdesk.android.chat

import com.ghostdesk.android.data.AppLog
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.channels.FileChannel
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.nio.file.StandardOpenOption
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject

/* The same rules and files as gd_chat_store.c. Not safe from several threads at once. */

internal const val CHAT_KEEP = 1000
internal const val CHAT_LINES_MAX = 1200
internal const val CHAT_PEERS_MAX = 256
private const val FILE_MAX = 64L shl 20

/** The last number that the store gave to a change. */
class ChatClock(var last: Long = 0)

/** Called after every change that the move from version 1 makes on disk; for tests. */
internal var chatStoreStep: () -> Unit = {}

internal fun chatReplace(file: File, text: String): Boolean = try {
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

/** Best effort: not every system can open a folder. */
internal fun chatSyncDir(folder: File) {
    runCatching { FileChannel.open(folder.toPath(), StandardOpenOption.READ).use { it.force(true) } }
}

private fun line(m: ChatMessage) = Json.encodeToString(ChatMessage.serializer(), m) + "\n"

private val ORDER = compareBy(ChatMessage::sort).thenBy(ChatMessage::id)

/** What [m] knows beyond the message [have] of the same id. */
private fun news(have: ChatMessage, m: ChatMessage) = m.out == have.out &&
    (m.state > have.state || m.told && !have.told || m.gone && !have.gone || m.sort != 0L && m.sort < have.sort)

/**
 * The history with one contact, `<contact id>.jsonl`, in the order of (sort, id). Broken lines are skipped. A file that
 * could not be read to its end is never written over.
 */
class ChatLog(private val folder: File, val device: String, private val clock: ChatClock = ChatClock()) {
    private val file: File

    private val list = ArrayList<ChatMessage>()
    val messages: List<ChatMessage> get() = list

    private var lines = 0

    /** The file does not end with a line break. */
    private var ragged = false

    var readable = true
        private set

    /** The load gave numbers that are not on disk yet. */
    var unnumbered = false
        private set

    init {
        require(chatIdOk(device))
        file = File(folder, "$device.jsonl")
        load()
    }

    private fun load() {
        try {
            if (!file.exists()) return
            if (!file.isFile || file.length() > FILE_MAX) throw IOException("not a history")
            if (file.length() > 0) {
                RandomAccessFile(file, "r").use {
                    it.seek(it.length() - 1)
                    ragged = it.read() != '\n'.code
                }
            }
            file.bufferedReader().useLines { all ->
                for (part in all) {
                    lines++
                    val m = runCatching { ChatMessage.parse(Json.parseToJsonElement(part) as JsonObject) }.getOrNull() ?: continue
                    clock.last = maxOf(clock.last, m.c)
                    insert(m)
                    if (list.size > CHAT_LINES_MAX) list.removeAt(0)
                }
            }
        } catch (e: IOException) {
            AppLog.e("Chat", "A history could not be read: ${e.javaClass.simpleName}")
            readable = false
            list.clear()
            return
        }
        list.forEachIndexed { i, m ->
            if (m.c == 0L) {
                list[i] = m.copy(c = ++clock.last)
                unnumbered = true
            }
        }
        if (lines > CHAT_LINES_MAX) {
            trim(CHAT_KEEP)
            save()
        }
    }

    /** Where it went. */
    private fun insert(m: ChatMessage): Int {
        val found = list.binarySearch(m, ORDER)
        val at = if (found < 0) -found - 1 else found + 1
        list.add(at, m)
        return at
    }

    private fun trim(above: Int) {
        if (list.size > above) list.subList(0, list.size - CHAT_KEEP).clear()
    }

    /** A new message: placed, numbered and on disk. False when it is not on disk. */
    fun add(message: ChatMessage): Boolean {
        if (!readable) return false
        val now = System.currentTimeMillis()
        // No message of another is in the future.
        val sort = if (message.sort != 0L) message.sort else if (message.out || message.at < now) message.at else now
        val m = message.copy(sort = sort, c = ++clock.last)
        val at = insert(m)
        val saved = if (at + 1 == list.size) append(m) else save()
        if (!saved) {
            list.removeAt(at)
            return false
        }
        if (lines > CHAT_LINES_MAX) {
            trim(CHAT_KEEP)
            save()
        }
        return true
    }

    private fun append(m: ChatMessage): Boolean = try {
        folder.mkdirs()
        FileOutputStream(file, true).use { it.write(((if (ragged) "\n" else "") + line(m)).toByteArray()) }
        ragged = false
        lines++
        true
    } catch (e: IOException) {
        AppLog.e("Chat", "A message cannot be saved: ${e.javaClass.simpleName}")
        ragged = true // part of the line may be there
        false
    }

    /** In the list only; true when it changed. */
    private fun mergeOne(m: ChatMessage): Boolean {
        val i = list.indexOfFirst { it.id == m.id }
        var next = if (i < 0) m.copy(sort = if (m.sort != 0L) m.sort else m.at) else {
            val have = list[i]
            if (!news(have, m)) return false
            list.removeAt(i)
            have.copy(
                state = maxOf(have.state, m.state), sort = if (m.sort != 0L) minOf(have.sort, m.sort) else have.sort,
                told = have.told || m.told, gone = have.gone || m.gone
            )
        }
        if (next.gone) next = next.copy(text = "", file = null)
        insert(next.copy(c = ++clock.last))
        return true
    }

    /**
     * A message as another device or log has it. True: added, or a known one moved forward; false: nothing new; null: it
     * could not be saved.
     */
    fun merge(m: ChatMessage): Boolean? {
        if (!readable || !chatIdOk(m.id)) return null
        val first = list.firstOrNull()
        // Older than all of a full contact.
        if (list.size >= CHAT_KEEP && first != null && list.none { it.id == m.id } &&
            ORDER.compare(m.copy(sort = if (m.sort != 0L) m.sort else m.at), first) < 0
        ) return false
        val before = list.toList()
        if (!mergeOne(m)) return false
        if (rewrite()) return true
        list.clear()
        list.addAll(before)
        return null
    }

    /** All of [from] with a sort after [cleared], written once. */
    fun take(from: ChatLog, cleared: Long): Boolean {
        if (!readable || !from.readable) return false
        var any = false
        for (m in from.messages) if (m.sort > cleared && mergeOne(m)) any = true
        return !any || rewrite()
    }

    /** Changed: a new number. [save] puts it on disk. */
    fun set(index: Int, message: ChatMessage) {
        list[index] = message.copy(c = ++clock.last)
    }

    /** Removes the messages with sort <= [until]. */
    fun cut(until: Long): Boolean = !list.removeAll { it.sort <= until } || save()

    /** The whole file, trimmed when due. */
    private fun rewrite(): Boolean {
        trim(CHAT_LINES_MAX)
        return save()
    }

    /** Writes the whole list again, by way of a new file. */
    fun save(): Boolean {
        if (!readable) return false
        folder.mkdirs()
        if (!chatReplace(file, list.joinToString("", transform = ::line))) return false
        lines = list.size
        ragged = false
        unnumbered = false
        return true
    }

    fun delete(): Boolean {
        if (file.exists() && !file.delete()) return false
        list.clear()
        lines = 0
        ragged = false
        return true
    }

    companion object {
        /** The contacts that have a history in [folder], sorted; null when it cannot be listed. */
        fun list(folder: File): List<String>? {
            if (!folder.exists()) return emptyList()
            val names = folder.listFiles() ?: return null
            return names.filter { it.isFile && it.name.endsWith(".jsonl") }.map { it.name.removeSuffix(".jsonl") }
                .filter(::chatIdOk).sorted()
        }

        /** Gives every line its number and writes the files that had lines without one. */
        fun number(folder: File, clock: ChatClock): Boolean = list(folder)?.all { id ->
            val log = ChatLog(folder, id, clock)
            log.readable && (!log.unnumbered || log.save().also { if (it) chatStoreStep() })
        } ?: false

        /**
         * The history of [device] goes from [folder] to the folder [to]. Nothing there is written over: two histories
         * become one. True as well when there is nothing to move.
         */
        fun move(folder: File, to: File, device: String, clock: ChatClock): Boolean {
            if (!chatIdOk(device)) return false
            val from = File(folder, "$device.jsonl")
            if (!from.isFile) return true
            val there = File(to, from.name)
            if (!to.isDirectory && !to.mkdir()) return false
            if (!there.exists()) {
                try {
                    Files.move(from.toPath(), there.toPath(), StandardCopyOption.ATOMIC_MOVE)
                } catch (e: IOException) {
                    AppLog.e("Chat", "A history cannot be moved: ${e.javaClass.simpleName}")
                    return false
                }
                chatStoreStep()
                chatSyncDir(to)
                chatSyncDir(folder)
                return true
            }
            // Version 1 ran again after an interrupted move.
            val old = ChatLog(to, device, clock)
            val now = ChatLog(folder, device, clock)
            if (!old.take(now, Long.MIN_VALUE)) return false
            chatStoreStep()
            return now.delete().also { chatStoreStep() }
        }
    }
}

/** `chat.json` of version 1 and the histories of [folder]; [ChatContacts] takes its place. */
class ChatStore(private val folder: File) {
    @Serializable
    private class Meta(
        val v: Int = 1, val accepted: List<String> = emptyList(), val blocked: List<String> = emptyList(),
        val names: Map<String, String> = emptyMap()
    )

    private val file = File(folder, "chat.json")
    private val clock = ChatClock()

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
        for (id in (ChatLog.list(folder).orEmpty() + blocked).distinct().sorted()) {
            log(id)
            meta.names[id]?.let { names[id] = it }
        }
    }

    /** The history of this device, made when there is none. */
    fun log(id: String): ChatLog = logs.getOrPut(id) { ChatLog(folder, id, clock) }

    fun save(): Boolean =
        !unread && chatReplace(file, Json { encodeDefaults = true }.encodeToString(Meta.serializer(), Meta(1, accepted, blocked, names)))
}
