package com.ghostdesk.android.transfers

import java.io.File
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

const val TRANSFER_LOG_MAX = 200
private const val WAIT_MS = 7L * 24 * 60 * 60 * 1000

data class TransferEntry(
    val id: String,
    val kind: String,
    val out: Boolean,
    val peer: String,
    val name: String,
    val count: Int = 1,
    val size: Long = 0L,
    val done: Long = 0L,
    val speed: Long = 0L,
    val state: String = "running",
    val by: String = "",
    val why: String = "",
    val at: Long = System.currentTimeMillis(),
    val end: Long = 0L,
    /** The first file here: a link or a path. */
    val where: String = "",
    /** What begins it again; never shown. */
    val ref: String = ""
) {
    val active: Boolean get() = state in STATE_RANK
}

private val STATE_RANK = mapOf("running" to 0, "waiting" to 1, "paused" to 2)

fun sortTransfers(list: List<TransferEntry>): List<TransferEntry> =
    list.sortedWith(compareBy<TransferEntry> { STATE_RANK[it.state] ?: 3 }.thenByDescending { if (it.end > 0) it.end else it.at })

/** Persisted transfer history (R27, 200 entries max, never synced or logged). */
class TransferLog(private val file: File? = null, private val clock: () -> Long = System::currentTimeMillis) {
    private val lock = Object()
    private val items = LinkedHashMap<String, TransferEntry>()
    private val _entries = MutableStateFlow<List<TransferEntry>>(emptyList())
    val entries: StateFlow<List<TransferEntry>> = _entries.asStateFlow()
    private var lastSaveMs = 0L

    init { load() }

    /** Adds or replaces the entry with this id. The time of its begin stays, and so do a place and a `ref` that are not given. */
    fun put(entry: TransferEntry, forceSave: Boolean = false) = synchronized(lock) {
        val old = items[entry.id]
        val next = entry.copy(
            at = old?.at ?: entry.at, end = if (entry.active) 0 else if (entry.end > 0) entry.end else old?.end?.takeIf { it > 0 && !old.active } ?: clock(),
            where = entry.where.ifEmpty { old?.where.orEmpty() }, ref = entry.ref.ifEmpty { old?.ref.orEmpty() }
        )
        if (next == old) return@synchronized
        items[entry.id] = next
        trimLocked()
        publishLocked()
        val now = clock()
        if (forceSave || old?.state != next.state || old.by != next.by || now - lastSaveMs >= 5_000L) {
            lastSaveMs = now
            saveLocked()
        }
    }

    /** Only one that is over. */
    fun remove(id: String) = synchronized(lock) {
        if (items[id]?.active == true) return@synchronized
        if (items.remove(id) != null) { publishLocked(); saveLocked() }
    }

    fun clearFinished() = synchronized(lock) {
        val removed = items.entries.removeAll { it.value.state !in STATE_RANK }
        if (removed) { publishLocked(); saveLocked() }
    }

    private fun trimLocked() {
        while (items.size > TRANSFER_LOG_MAX) {
            val oldest = items.entries.firstOrNull { it.value.state !in STATE_RANK } ?: items.entries.firstOrNull() ?: break
            items.remove(oldest.key)
        }
    }

    private fun publishLocked() {
        _entries.value = sortTransfers(items.values.toList())
    }

    private fun load() {
        val f = file ?: return
        if (!f.isFile) return
        runCatching {
            val arr = Json.parseToJsonElement(f.readText()) as? JsonArray ?: return
            for (el in arr) {
                val o = el as? JsonObject ?: continue
                val id = o["id"]?.jsonPrimitive?.contentOrNull.orEmpty()
                if (id.isEmpty()) continue
                val saved = TransferEntry(
                    id = id,
                    kind = o["kind"]?.jsonPrimitive?.contentOrNull ?: "send",
                    out = o["out"]?.jsonPrimitive?.booleanOrNull ?: false,
                    peer = o["peer"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    name = o["name"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    count = o["count"]?.jsonPrimitive?.intOrNull ?: 1,
                    size = o["size"]?.jsonPrimitive?.longOrNull ?: 0L,
                    done = o["done"]?.jsonPrimitive?.longOrNull ?: 0L,
                    state = o["state"]?.jsonPrimitive?.contentOrNull ?: "done",
                    by = o["by"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    why = o["why"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    at = o["at"]?.jsonPrimitive?.longOrNull ?: 0L,
                    end = o["end"]?.jsonPrimitive?.longOrNull ?: 0L,
                    where = o["where"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    ref = o["ref"]?.jsonPrimitive?.contentOrNull.orEmpty()
                )
                // A file of the chat waits for whoever fetches it. What else goes on is told right after this;
                // the rest ended with the app.
                val waits = saved.out && saved.kind == "chat" && clock() - saved.at <= WAIT_MS
                items[id] = when {
                    !saved.active -> saved
                    waits -> if (saved.state == "running") saved.copy(state = "waiting") else saved
                    else -> saved.copy(state = "failed", why = "connection", end = clock())
                }
            }
            publishLocked()
        }
    }

    private fun saveLocked() {
        val f = file ?: return
        runCatching {
            f.parentFile?.mkdirs()
            val json = buildJsonArray {
                for (e in items.values) add(buildJsonObject {
                    put("id", e.id); put("kind", e.kind); put("out", e.out); put("peer", e.peer)
                    put("name", e.name); put("count", e.count); put("size", e.size); put("done", e.done)
                    put("state", e.state); put("by", e.by); put("why", e.why)
                    put("at", e.at); put("end", e.end); put("where", e.where); put("ref", e.ref)
                })
            }.toString()
            val tmp = File(f.parentFile, "${f.name}.tmp")
            tmp.writeText(json)
            if (!tmp.renameTo(f)) { tmp.copyTo(f, overwrite = true); tmp.delete() }
        }
    }
}
