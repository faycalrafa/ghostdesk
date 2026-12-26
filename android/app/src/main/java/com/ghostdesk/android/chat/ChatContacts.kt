package com.ghostdesk.android.chat

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.personName
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.nio.file.Files
import java.nio.file.LinkOption
import java.nio.file.StandardCopyOption
import java.security.SecureRandom
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* The people the chat knows: contacts.json, beside the histories, and the move to it from version 1. The same rules and
 * files as gd_chat_contacts.c. Not safe from several threads at once. */

internal const val CHAT_CONTACTS_MAX = 256
private const val JSON_MAX = 8L shl 20
private const val COPY_DEPTH = 3

enum class ChatTalk { ASK, ON, OFF }

/** A contact id is a person id, or the device id of a peer without a card. */
data class ChatContact(
    val id: String,
    var name: String = "",
    var accepted: Boolean = false,
    var blocked: Boolean = false,
    /** Messages with sort <= this are removed. */
    var cleared: Long = 0,
    var talk: ChatTalk = ChatTalk.ASK,
    var card: PersonCard? = null,
    /** Joined into this one; empty for none. */
    var to: String = "",
    /** Of the changes; with [dev], the larger wins. */
    var ver: Long = 0,
    /** Who made the last one. */
    var dev: String = "",
    /** The store's number of the last change. */
    var c: Long = 0
) {
    /** The entry as contacts.json holds it, without c when it is a record. */
    fun json(record: Boolean): JsonObject = buildJsonObject {
        if (record) put("r", "c")
        put("id", id)
        put("name", name)
        put("accepted", accepted)
        put("blocked", blocked)
        put("cleared", cleared)
        put("talk", talk.name.lowercase())
        card?.let { put("card", Json.encodeToJsonElement(PersonCard.serializer(), it)) }
        if (to.isNotEmpty()) put("to", to)
        put("ver", ver)
        put("dev", dev)
        if (!record) put("c", c)
    }

    companion object {
        /** An entry or a record; the card only when it verifies. */
        fun parse(v: JsonObject): ChatContact? {
            val id = v["id"].string()?.takeIf(::chatIdOk) ?: return null
            val dev = v["dev"].string()?.takeIf(::chatIdOk) ?: return null
            val ver = v["ver"].number()?.takeIf { it >= 1 } ?: return null
            val name = v["name"].string() ?: return null
            val to = v["to"]?.let { it.string()?.takeIf(::chatIdOk) ?: return null }.orEmpty()
            return ChatContact(
                id, if (name.isEmpty()) "" else personName(name), v["accepted"].bool(), v["blocked"].bool(),
                v["cleared"].number() ?: 0, ChatTalk.entries.find { it.name.lowercase() == v["talk"].string() } ?: ChatTalk.ASK,
                (v["card"] as? JsonObject)?.let(PersonCard::parse), to, ver, dev, v["c"].number() ?: 0
            )
        }
    }
}

private fun JsonElement?.string(): String? = (this as? JsonPrimitive)?.takeIf { it.isString }?.content

private fun JsonElement?.number(): Long? = (this as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull

private fun JsonElement?.bool(): Boolean = (this as? JsonPrimitive)?.takeIf { !it.isString }?.booleanOrNull == true

class ChatContacts private constructor(private val folder: File, private val ownId: String) {
    var epoch: String = ByteArray(8).also(SecureRandom()::nextBytes).joinToString("") { "%02x".format(it.toInt() and 0xFF) }
        private set

    /** The last number of the store, for contacts and messages. */
    val clock = ChatClock()

    private val entries = LinkedHashMap<String, ChatContact>()
    val all: List<ChatContact> get() = entries.values.toList()

    private val file = File(folder, "contacts.json")

    fun find(id: String): ChatContact? = entries[id]

    /** The history of a contact, read now. */
    fun log(id: String): ChatLog = ChatLog(folder, id, clock)

    /** The contact, made when there is none; null for a bad id or when no other may go. */
    fun get(id: String): ChatContact? = get(id, null)

    private fun get(id: String, keep: ChatContact?): ChatContact? {
        entries[id]?.let { return it }
        if (!chatIdOk(id) || entries.size >= CHAT_CONTACTS_MAX && !makeRoom(keep)) return null
        return ChatContact(id, dev = ownId, c = ++clock.last).also { entries[id] = it }
    }

    /** The one unchanged longest of those that may go, but never [keep]. */
    private fun makeRoom(keep: ChatContact?): Boolean {
        val oldest = entries.values
            .filter { it !== keep && !it.blocked && !it.accepted && File(folder, "${it.id}.jsonl").length() == 0L }
            .minByOrNull { it.c } ?: return false
        entries.remove(oldest.id)
        return true
    }

    /** The owner changed it here. */
    fun changed(contact: ChatContact) {
        contact.ver++
        contact.dev = ownId
        contact.c = ++clock.last
    }

    /** A contact record of another own device. Whether it changed something; null when it is none or there is no room. */
    fun merge(record: JsonObject): Boolean? {
        if (record["r"].string() != "c") return null
        val theirs = ChatContact.parse(record) ?: return null
        val ours = get(theirs.id) ?: return null
        val wins = theirs.ver > ours.ver || theirs.ver == ours.ver && theirs.dev > ours.dev
        val newer = theirs.card?.takeIf { new -> ours.card.let { it == null || new.replaces(it) } }
        if (!wins && newer == null) return false
        val next = (if (wins) theirs else ours).copy(card = newer ?: ours.card, c = ++clock.last)
        entries[next.id] = next
        return true
    }

    /**
     * The messages of [from] go to [to]; both are saved. A contact or log of either that was held must be looked up
     * again.
     */
    fun join(from: String, to: String): Boolean {
        val a = entries[from] ?: return false
        if (from == to) return false
        val b = get(to, a) ?: return false
        val old = log(a.id)
        val now = log(b.id)
        if (!old.readable || !now.take(old, b.cleared)) return false
        val accepted = a.accepted || b.accepted
        val blocked = a.blocked || b.blocked
        if (a.to != b.id || a.accepted != accepted || a.blocked != blocked) {
            a.to = b.id
            a.accepted = accepted
            a.blocked = blocked
            changed(a)
        }
        val named = b.name.isEmpty() && a.name.isNotEmpty()
        if (named || b.accepted != accepted || b.blocked != blocked || b.ver == 0L) {
            if (named) b.name = a.name
            b.accepted = accepted
            b.blocked = blocked
            changed(b)
        }
        // The old history goes last: until then, joining again changes nothing.
        return save() && old.delete()
    }

    fun save(): Boolean {
        val text = buildJsonObject {
            put("v", 2)
            put("epoch", epoch)
            put("c", clock.last)
            put("contacts", buildJsonArray { entries.values.forEach { add(it.json(record = false)) } })
        }.toString()
        return text.length <= JSON_MAX && chatReplace(file, text)
    }

    private fun read(root: JsonObject) {
        root["epoch"].string()?.takeIf { it.length == 16 && it.all { c -> c in '0'..'9' || c in 'a'..'f' } }?.let { epoch = it }
        clock.last = root["c"].number() ?: 0
        for (entry in root["contacts"] as JsonArray) {
            if (entries.size >= CHAT_CONTACTS_MAX) break
            val k = (entry as? JsonObject)?.let(ChatContact::parse) ?: continue
            if (k.id in entries) continue
            clock.last = maxOf(clock.last, k.c)
            entries[k.id] = k
        }
    }

    /** A contact of version 1; past the limit its history stays where it is, without an entry. */
    private fun addVersion1(id: String, names: JsonObject?, paired: Set<String>, accepted: Boolean, blocked: Boolean) {
        if (id in paired) return
        val k = get(id) ?: return
        k.accepted = k.accepted || accepted
        k.blocked = k.blocked || blocked
        names?.get(id).string()?.takeIf { it.isNotEmpty() }?.let { k.name = personName(it) }
        k.ver = 1
    }

    private fun moveVersion1(paired: Set<String>): Boolean {
        if (!backUp(folder)) return false
        val old = File(folder, "chat.json")
        // Who is blocked must not be forgotten: a file that cannot be read stops the move.
        val text = if (!old.exists()) null else {
            if (!old.isFile || old.length() > JSON_MAX) return false
            old.readText()
        }
        val chat = text?.let { runCatching { Json.parseToJsonElement(it) as JsonObject }.getOrNull() }
        if (text != null && chat == null) AppLog.e("Chat", "chat.json could not be read; it is left as it is")
        val own = File(folder, "own")
        if (!paired.filter(::chatIdOk).sorted().all { ChatLog.move(folder, own, it, clock) }) return false
        if (!ChatLog.number(folder, clock) || !ChatLog.number(own, clock)) return false
        val histories = ChatLog.list(folder) ?: return false
        val names = chat?.get("names") as? JsonObject
        fun listed(key: String) = (chat?.get(key) as? JsonArray).orEmpty().mapNotNull { it.string() }
        // Blocked first: they are the ones that must be kept when there are too many.
        listed("blocked").forEach { addVersion1(it, names, paired, accepted = false, blocked = true) }
        listed("accepted").forEach { addVersion1(it, names, paired, accepted = true, blocked = false) }
        histories.forEach { addVersion1(it, names, paired, accepted = false, blocked = false) }
        // Last: until it is there, all of this runs again.
        return save().also { if (it) chatStoreStep() }
    }

    companion object {
        /**
         * Reads the contacts of [folder] and numbers every message that has no number. The first time it moves the history
         * of version 1: the folder is copied to `<folder>.before-3`, the files of the [paired] devices go to `own`, and
         * contacts.json is written last, so that an interrupted move runs again. Null when that failed; nothing is lost.
         */
        fun open(folder: File, ownId: String, paired: Collection<String>): ChatContacts? {
            if (!chatIdOk(ownId) || !folder.isDirectory && !folder.mkdirs()) return null
            val cs = ChatContacts(folder, ownId)
            return try {
                var root: JsonObject? = null
                if (cs.file.exists()) {
                    if (!cs.file.isFile || cs.file.length() > JSON_MAX) return null
                    val text = cs.file.readText()
                    root = runCatching { Json.parseToJsonElement(text) as JsonObject }.getOrNull()
                        ?.takeIf { it["v"].number() == 2L && it["contacts"] is JsonArray }
                    if (root == null) {
                        // Kept for a look; the histories are all there, so the list is made again.
                        if (!cs.file.renameTo(File(folder, "contacts.json.damaged"))) return null
                        AppLog.e("Chat", "contacts.json could not be read")
                    }
                }
                val ok = if (root != null) {
                    cs.read(root)
                    ChatLog.number(folder, cs.clock) && ChatLog.number(File(folder, "own"), cs.clock)
                } else cs.moveVersion1(paired.toSet())
                cs.takeIf { ok }
            } catch (e: IOException) {
                AppLog.e("Chat", "The history could not be opened: ${e.javaClass.simpleName}")
                null
            }
        }

        /** `<folder>.before-3` is there only when it is complete, and is never written again. */
        private fun backUp(folder: File): Boolean {
            val copy = File(folder.parentFile, "${folder.name}.before-3")
            if (copy.exists()) return copy.isDirectory
            val half = File(folder.parentFile, "${copy.name}.partial")
            half.deleteRecursively() // only ever a half-made copy of ours
            val inside = folder.list() ?: return false
            if (inside.isEmpty()) return true // a new installation
            copyTree(folder, half, COPY_DEPTH)
            Files.move(half.toPath(), copy.toPath(), StandardCopyOption.ATOMIC_MOVE)
            chatStoreStep()
            folder.parentFile?.let(::chatSyncDir)
            return true
        }

        /** Every plain file and folder of [from] into the new folder [to]. */
        private fun copyTree(from: File, to: File, depth: Int) {
            if (!to.mkdir()) throw IOException("no folder for the copy")
            for (source in from.listFiles() ?: throw IOException("cannot list")) {
                val target = File(to, source.name)
                if (Files.isRegularFile(source.toPath(), LinkOption.NOFOLLOW_LINKS)) {
                    source.inputStream().use { input ->
                        FileOutputStream(target).use {
                            input.copyTo(it)
                            it.fd.sync()
                        }
                    }
                } else if (Files.isDirectory(source.toPath(), LinkOption.NOFOLLOW_LINKS)) {
                    if (depth == 0) throw IOException("too deep")
                    copyTree(source, target, depth - 1)
                }
                chatStoreStep()
            }
            chatSyncDir(to)
        }
    }
}
