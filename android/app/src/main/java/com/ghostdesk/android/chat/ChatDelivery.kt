package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.NearbyChannel
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* What goes over the chat's channels, as gd_chat_deliver.c: the messages that wait, their acknowledgements, and what was
 * seen. The bytes of files are in ChatBlobs.kt. All of it with the service locked. */

private const val SEEN_MAX = 200 // ids in one `seen`
private const val NOTICE_GAP_MS = 3_000L
private val KNOWN = ChatKind.entries.map { it.name.lowercase() }

/** An open channel and what the other side showed when it was opened. */
internal class ChatLink(val channel: NearbyChannel, var contact: String, val v2: Boolean)

/**
 * A version 1 peer gets only plain text. A message of another own device whose small file is not here yet waits for it,
 * or its reader would be told that the file is lost.
 */
internal fun ChatService.mayGo(m: ChatMessage, v2: Boolean): Boolean {
    if (!m.out || m.state != ChatState.WAITING || m.gone) return false
    if (m.file != null && m.file.sha.isNotEmpty() && !files.media.has(m.file.sha)) return false
    return v2 || m.kind == ChatKind.TEXT && m.reply.isEmpty()
}

internal fun ChatService.waits(contact: String, v2: Boolean): Boolean = log(contact).messages.any { mayGo(it, v2) }

private fun untold(m: ChatMessage) = !m.out && m.state == ChatState.READ && !m.told && !m.gone

private fun sendIds(channel: NearbyChannel, type: String, ids: List<String>) {
    channel.send(buildJsonObject {
        put("t", type)
        put("ids", buildJsonArray { ids.forEach { add(JsonPrimitive(it)) } })
    })
}

/** The `msg` of contract C4, over a channel or sealed. */
internal fun chatWire(m: ChatMessage, v2: Boolean): JsonObject = buildJsonObject {
    put("t", "msg")
    put("id", m.id)
    put("text", m.text)
    put("at", m.at)
    if (v2) {
        put("kind", m.kind.name.lowercase())
        if (m.reply.isNotEmpty()) put("reply", m.reply)
        m.file?.let { put("file", Json.encodeToJsonElement(ChatFile.serializer(), it)) }
    }
}

/**
 * A received `msg` as a line of the store holds it, from the fields the other side may set; a version 1 channel carries
 * text and nothing else. Null when it is none.
 */
internal fun readMessage(root: JsonObject, v2: Boolean): ChatMessage? {
    val fields = listOf("id", "at", "text", "kind", "reply", "file").take(if (v2) 6 else 3)
    val line = buildJsonObject {
        // A line of a call is only ever one's own: from the other side it is text.
        fields.forEach { key -> root[key]?.takeUnless { key == "kind" && it == JsonPrimitive("call") }?.let { put(key, it) } }
        put("out", false)
        put("state", "new")
    }
    return ChatMessage.parse(line.jsonObject)
}

/** A kind of a later version, without text: nothing to keep, and nothing to send again. */
internal fun laterKind(root: JsonObject, v2: Boolean): Boolean =
    v2 && "text" !in root && ((root["kind"] as? JsonPrimitive)?.content ?: "text") !in KNOWN

/** One message at a time: its acknowledgement brings the next one. Else what was read here and not yet told. */
internal fun ChatService.flush(link: ChatLink) {
    if (book.find(link.contact)?.blocked != false) return
    val log = log(link.contact)
    val m = log.messages.firstOrNull { mayGo(it, link.v2) }
    if (m != null) {
        link.channel.send(chatWire(m, link.v2))
        return
    }
    if (!link.v2) return
    val ids = log.messages.asReversed().filter(::untold).take(SEEN_MAX).map { it.id }
    if (ids.isNotEmpty()) sendIds(link.channel, "seen", ids)
}

internal fun ChatService.acknowledged(link: ChatLink, id: String) {
    val log = log(link.contact)
    val at = log.messages.indexOfFirst { it.out && it.id == id }
    if (at < 0) return
    if (log.messages[at].state == ChatState.WAITING) {
        log.set(at, log.messages[at].copy(state = ChatState.DELIVERED))
        log.save()
        publish()
    }
    // Also when another device of theirs was first: this one gets the next one too.
    flush(link)
}

/** `seen` is about what we wrote, `seenok` about what they did. */
internal fun ChatService.seen(link: ChatLink, root: JsonObject, answer: Boolean) {
    val list = root["ids"] as? JsonArray
    if (!link.v2 || list == null || list.size !in 1..SEEN_MAX) return
    val ids = list.mapNotNull { (it as? JsonPrimitive)?.takeIf { p -> p.isString }?.content?.takeIf(::chatIdOk) }
    val log = log(link.contact)
    var changed = false
    for (id in ids) {
        val at = log.messages.indexOfFirst { it.id == id }
        val m = log.messages.getOrNull(at) ?: continue
        val next = when {
            answer && m.out && m.state < ChatState.SEEN -> m.copy(state = ChatState.SEEN)
            !answer && !m.out && !m.told -> m.copy(told = true)
            else -> continue
        }
        log.set(at, next)
        changed = true
    }
    if (changed) {
        log.save()
        publish()
    }
    if (answer) sendIds(link.channel, "seenok", ids) else if (changed) flush(link) // the next ones
}

/** Sends what waits to every device of the contact in reach: over its open channel, or else by asking for one, once. */
internal fun ChatService.deliver(contact: String) {
    val k = book.find(contact) ?: return
    if (k.blocked || k.to.isNotEmpty()) return
    // A contact without a card may be of version 1, which never takes `seen`.
    if (!waits(k.id, true) && !(k.card != null && log(k.id).messages.any(::untold))) return
    links.filter { it.contact == k.id && it.channel.open.value }.forEach(::flush)
    for (device in devices.values) {
        if (own(device.id) || !belongs(k, device.id)) continue
        if (links.any { it.channel.peer == device.id && it.channel.open.value } || !pending.add(device.id)) continue
        val problem = services.open(device, CHAT_SERVICE, chatArgs()) { opened, _ ->
            if (opened == null) synchronized(this) { pending.remove(device.id) }
        }
        if (problem != null) pending.remove(device.id)
    }
}

internal fun ChatService.belongs(k: ChatContact, device: String): Boolean =
    k.id == device || k.card?.names(device) == true || contactOf(device) == k.id

/** Stores a received message and notes what to show of it. True when it is to be acknowledged. */
internal fun ChatService.keep(contact: String, m: ChatMessage): Boolean {
    val k = book.find(contact) ?: return false
    if (k.blocked) return false
    val log = log(contact)
    if (log.messages.any { it.id == m.id }) return true // another device brought it meanwhile
    val sort = minOf(m.at, System.currentTimeMillis())
    if (sort <= k.cleared) return true // cleared here: taken and gone
    val seen = viewed(contact)
    if (!log.add(m.copy(state = if (seen) ChatState.READ else ChatState.NEW, sort = sort))) return false
    val last = noticed[contact]
    if (!seen && m.kind != ChatKind.REACT && (last == null || clock() - last >= NOTICE_GAP_MS)) {
        noticed[contact] = clock()
        notices.add(contact)
    }
    publish()
    return true
}

/** A message received. */
internal fun ChatService.receive(link: ChatLink, root: JsonObject) {
    val id = (root["id"] as? JsonPrimitive)?.takeIf { it.isString }?.content?.takeIf(::chatIdOk) ?: return
    if ((root["at"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull == null) return
    if (book.find(link.contact)?.blocked != false) return
    var stored = log(link.contact).messages.any { it.id == id }
    if (!stored) {
        val m = readMessage(root, link.v2)
        if (m != null) {
            // A small file is stored and acknowledged only with its bytes.
            if (m.file != null && m.file.size <= CHAT_SMALL) return blobs.want(link, m)
            stored = keep(link.contact, m)
        } else {
            stored = laterKind(root, link.v2)
        }
    }
    if (!stored) return
    link.channel.send(buildJsonObject { put("t", "ack"); put("id", id) })
    // Read as it arrived: say so now, unless an acknowledgement is still due to us.
    if (viewed(link.contact) && !waits(link.contact, link.v2)) flush(link)
}
