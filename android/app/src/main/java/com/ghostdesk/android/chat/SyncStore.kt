package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.PERSON_DEVICES_MAX
import com.ghostdesk.android.nearby.PERSON_DROPPED_MAX
import com.ghostdesk.android.nearby.PERSON_WAS_MAX
import com.ghostdesk.android.nearby.PersonDrop
import com.ghostdesk.android.nearby.PersonMove
import com.ghostdesk.android.nearby.PersonShare
import java.io.File
import kotlinx.serialization.builtins.ListSerializer
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* What `sync` reads and writes: sync.json and the person's messages, as gd_sync_store.c, and the chat's changes as records
 * for the owner's other devices with the merge of theirs, as gd_chat_sync.c. The chat's part takes the chat's lock. */

private const val STORE_MAX = 32_768L
private const val DEVICES_MAX = 64
private const val BATCH = 256
private const val FRESH_MS = 60 * 60 * 1000L // an older message brings no notice
private const val NOTICE_GAP_MS = 3_000L

internal fun JsonObject.textOf(key: String): String? = (get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content

internal fun JsonObject.longOf(key: String): Long? = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull

internal fun syncEpochOk(epoch: String) = epoch.length == 16 && epoch.all { it in '0'..'9' || it in 'a'..'f' }

/** sync.json, beside the histories: up to which number of another device's store all is here. [own]: this store's epoch. */
internal class SyncStore(private val folder: File, private val own: String) {
    private class Have(val epoch: String, val since: Long)

    private val file = File(folder, "sync.json")
    private val list = LinkedHashMap<String, Have>()

    init { // a file that is missing or damaged, or of another store, counts as nothing noted
        val root = if (!file.isFile || file.length() > STORE_MAX) null
        else runCatching { Json.parseToJsonElement(file.readText()) as JsonObject }.getOrNull()
        if (root?.longOf("v") == 1L && root.textOf("own") == own) {
            for ((id, v) in (root["devices"] as? JsonObject).orEmpty()) {
                val epoch = (v as? JsonObject)?.textOf("epoch") ?: continue
                val since = v.longOf("since") ?: continue
                if (chatIdOk(id) && syncEpochOk(epoch) && since >= 0 && list.size < DEVICES_MAX) list[id] = Have(epoch, since)
            }
        }
    }

    /** 0 when nothing is known of this epoch. */
    fun since(id: String, epoch: String): Long = list[id]?.takeIf { it.epoch == epoch }?.since ?: 0

    /** Never back within an epoch. False when it is not on disk. */
    fun note(id: String, epoch: String, since: Long): Boolean {
        if (list[id]?.let { it.epoch == epoch && it.since >= since } == true) return true
        // Full: the one noted first goes, and is asked for all again.
        if (id !in list && list.size >= DEVICES_MAX) list.remove(list.keys.first())
        list[id] = Have(epoch, since)
        folder.mkdirs()
        return chatReplace(file, buildJsonObject {
            put("v", 1)
            put("own", own)
            put("devices", buildJsonObject {
                list.forEach { (id, h) -> put(id, buildJsonObject { put("epoch", h.epoch); put("since", h.since) }) }
            })
        }.toString())
    }
}

/* ---- the person ---- */

/** The message "person" or "moved". It may hold the secret: never log it. */
internal fun syncPersonJson(type: String, p: PersonShare, secret: Boolean): JsonObject = buildJsonObject {
    put("t", type)
    if (secret) {
        put("secret", p.secret)
        put("since", p.since)
        put("gen", p.gen)
    }
    put("was", Json.encodeToJsonElement(ListSerializer(PersonMove.serializer()), p.was))
    put("dropped", Json.encodeToJsonElement(ListSerializer(PersonDrop.serializer()), p.dropped))
    put("devices", buildJsonArray { p.devices.forEach { add(JsonPrimitive(it)) } })
}

/** Its lists and, when there is one, its secret. Only the form is checked: `Person` checks what they say. */
internal fun syncPerson(root: JsonObject): PersonShare? {
    fun list(key: String, max: Int): JsonArray? = (root[key] as? JsonArray)?.takeIf { it.size <= max }
    val was = (list("was", PERSON_WAS_MAX) ?: return null).map {
        val v = it as? JsonObject ?: return null
        PersonMove(v.textOf("key") ?: return null, v.textOf("to") ?: return null, v.textOf("sig") ?: return null)
    }
    val dropped = (list("dropped", PERSON_DROPPED_MAX) ?: return null).map {
        val v = it as? JsonObject ?: return null
        PersonDrop(v.textOf("id") ?: return null, v.longOf("n") ?: return null)
    }
    val devices = (list("devices", PERSON_DEVICES_MAX) ?: return null).map {
        (it as? JsonPrimitive)?.takeIf { p -> p.isString }?.content ?: return null
    }
    if ("secret" !in root) return PersonShare("", "", 0, 0, was, dropped, devices)
    return PersonShare(
        "", root.textOf("secret")?.ifEmpty { null } ?: return null, root.longOf("since") ?: return null,
        root.longOf("gen") ?: return null, was, dropped, devices
    )
}

/* ---- the chat's changes, going out ---- */

/** The epoch of the store; null while it cannot be opened. */
internal fun ChatService.syncEpoch(): String? = synchronized(this) { if (load()) book.epoch else null }

/** The number of its last change. */
internal fun ChatService.syncClock(): Long = synchronized(this) { book.clock.last }

private fun record(m: ChatMessage, contact: String): JsonObject {
    // held and lost are true of this device alone.
    val line = Json.encodeToJsonElement(ChatMessage.serializer(), m.copy(held = false, lost = false, c = 0)).jsonObject
    return JsonObject(line + mapOf("r" to JsonPrimitive("m"), "p" to JsonPrimitive(contact)))
}

/** The changes after [since] in rising order, at most [room] bytes of them, and the number of the last one. Null: none. */
internal fun ChatService.syncRecords(since: Long, room: Int): Pair<JsonArray?, Long> = synchronized(this) {
    val due = mutableListOf<Pair<Long, () -> JsonObject>>()
    for (k in book.all) {
        if (k.c > since && k.ver > 0) due.add(k.c to { k.json(record = true) })
        for (m in log(k.id).messages) if (m.c > since) due.add(m.c to { record(m, k.id) })
    }
    if (due.isEmpty()) return null to book.clock.last
    due.sortBy { it.first }
    val list = mutableListOf<JsonObject>()
    var last = since
    var used = 0
    for ((c, make) in due.take(BATCH)) {
        val next = make()
        used += next.toString().toByteArray().size + 1
        if (list.isNotEmpty() && used > room) break
        list.add(next)
        last = c
    }
    JsonArray(list) to last
}

/** Another own device, a computer, has all up to this number. */
internal fun ChatService.syncHeld(upto: Long) = synchronized(this) {
    var any = false
    for (k in book.all) {
        val log = log(k.id)
        var here = false
        log.messages.forEachIndexed { i, m ->
            if (m.out && m.state == ChatState.WAITING && !m.held && !m.gone && m.c <= upto) {
                log.mark(i, m.copy(held = true))
                here = true
            }
        }
        if (here) log.save()
        any = any || here
    }
    if (any) publish()
}

/* ---- small files ---- */

/** The newest small file that is not here and not in [asked]; null as well when the folder [media] has no room for it. */
internal fun ChatService.syncMissing(asked: Set<String>, media: File): ChatFile? = synchronized(this) {
    val file = book.all.firstNotNullOfOrNull { k ->
        log(k.id).messages.lastOrNull {
            !it.gone && it.file != null && it.file.sha.isNotEmpty() && it.file.sha !in asked && !files.media.has(it.file.sha)
        }?.file
    } ?: return null
    // A full folder drops its oldest files: they would be fetched again and again.
    file.takeIf { media.listFiles().orEmpty().sumOf { it.length() } + file.size <= CHAT_MEDIA_LIMIT }
}

/** The file [sha] came: what waited for it goes on. */
internal fun ChatService.syncGot(sha: String) = synchronized(this) {
    for (k in book.all) {
        val log = log(k.id)
        val with = log.messages.withIndex().filter { it.value.file?.sha == sha }
        if (with.isEmpty()) continue
        val lost = with.filter { it.value.lost }
        lost.forEach { (i, m) -> log.mark(i, m.copy(lost = false)) }
        if (lost.isNotEmpty()) log.save()
        if (waits(k.id, true)) deliver(k.id)
    }
    mediaLimit()
    publish()
}

/* ---- the chat's changes, coming in ---- */

/** [saved] is false when something could not be written: it must come again. */
internal class SyncMerged(val saved: Boolean, val skipped: Int)

private class Merging {
    var changed = false
    var failed = false
    var skipped = 0
}

private fun ChatService.mergeContact(record: JsonObject, r: Merging) {
    val id = record.textOf("id").orEmpty()
    val blocked = book.find(id)?.blocked == true
    when (book.merge(record)) {
        null -> r.skipped++
        false -> Unit
        true -> {
            r.changed = true
            val k = checkNotNull(book.find(id))
            if (k.blocked && !blocked) cutOff(k.id)
            if (!log(k.id).cut(k.cleared)) r.failed = true
        }
    }
}

/**
 * Contacts that another device joined: their messages here go the same way. After all contacts of the packet, so that the
 * one they go to is known.
 */
private fun ChatService.followJoins(list: List<JsonObject>) {
    for (v in list) {
        val k = (if (v.textOf("r") == "c") book.find(v.textOf("id").orEmpty()) else null) ?: continue
        if (k.to.isEmpty()) continue
        val to = follow(k.id)
        if (to != k.id && log(k.id).messages.isNotEmpty()) join(k.id, to)
    }
}

/** The messages of one contact, written once. */
private fun ChatService.mergeMessages(contact: String, messages: List<ChatMessage>, r: Merging) {
    // Its own record may come later. No room for another contact is lasting: skipped, not asked for again.
    val k = book.get(contact)
    if (k == null) {
        r.skipped += messages.size
        return
    }
    val log = log(contact)
    val known = log.messages.map { it.id }.toSet()
    val first = log.messages.firstOrNull()?.takeIf { log.messages.size >= CHAT_KEEP }
    val shown = viewed(contact)
    val fresh = System.currentTimeMillis() - FRESH_MS
    var notice = false
    val kept = messages.mapNotNull { m ->
        val new = m.id !in known
        val old = first != null && new && (m.sort < first.sort || m.sort == first.sort && m.id < first.id)
        when {
            m.sort <= k.cleared || old -> null // or older than all of a full contact
            !new || m.state != ChatState.NEW || m.gone -> m
            shown -> m.copy(state = ChatState.READ)
            else -> m.also { if (it.kind != ChatKind.REACT && it.sort > fresh) notice = true }
        }
    }
    val before = book.clock.last
    if (!log.take(kept, k.cleared)) r.failed = true
    if (book.clock.last == before) return
    r.changed = true
    if (log.messages.none { it.state == ChatState.NEW }) unnotify(contact) // read on another device
    val last = noticed[contact]
    if (!notice || r.failed || k.blocked || last != null && clock() - last < NOTICE_GAP_MS) return
    noticed[contact] = clock()
    notices.add(contact)
}

/** Records of another own device. One that breaks the rules is skipped and counted. */
internal fun ChatService.syncMerge(list: JsonArray): SyncMerged {
    val r = Merging()
    synchronized(this) {
        val records = list.mapNotNull { it as? JsonObject }
        r.skipped = list.size - records.size
        val messages = LinkedHashMap<String, MutableList<ChatMessage>>()
        for (v in records) if (v.textOf("r") == "c") mergeContact(v, r)
        followJoins(records)
        for (v in records) when (v.textOf("r")) {
            "c" -> Unit
            "m" -> {
                val contact = v.textOf("p")?.takeIf(::chatIdOk)
                val m = contact?.let { ChatMessage.parse(v) }
                if (m == null) r.skipped++
                else messages.getOrPut(follow(contact)) { mutableListOf() }.add(m.copy(held = false, lost = false, c = 0))
            }
            else -> r.skipped++
        }
        messages.forEach { (contact, all) -> mergeMessages(contact, all, r) }
        if (r.changed) {
            if (!book.save()) r.failed = true
            for (k in book.all) if (waits(k.id, true)) deliver(k.id)
            publish()
        }
    }
    tell()
    return SyncMerged(!r.failed, r.skipped)
}
