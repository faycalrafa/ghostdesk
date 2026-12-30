package com.ghostdesk.android.chat

import java.io.File
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

internal const val FETCH_KEEP_MS = 7L * 24 * 60 * 60 * 1000L

internal data class SavedFetch(
    val message: String,
    val contact: String,
    val holder: String,
    val name: String,
    val size: Long,
    val done: Long,
    val location: String,
    val by: String,
    val at: Long
)

/** Persists unfinished chat downloads in `fetches.json` (R27). */
internal class ChatFetchStore(private val file: File) {
    /** [drop] gets the parts of those that are too old. */
    fun load(nowMs: Long = System.currentTimeMillis(), drop: (String) -> Unit = {}): List<SavedFetch> {
        if (!file.isFile) return emptyList()
        return runCatching {
            val root = Json.parseToJsonElement(file.readText()) as? JsonObject ?: return emptyList()
            val arr = root["list"] as? JsonArray ?: return emptyList()
            arr.mapNotNull { el ->
                val o = el as? JsonObject ?: return@mapNotNull null
                val at = o["at"]?.jsonPrimitive?.longOrNull ?: return@mapNotNull null
                val msg = o["message"]?.jsonPrimitive?.contentOrNull.orEmpty()
                val contact = o["contact"]?.jsonPrimitive?.contentOrNull.orEmpty()
                val holder = o["holder"]?.jsonPrimitive?.contentOrNull.orEmpty()
                val name = o["name"]?.jsonPrimitive?.contentOrNull.orEmpty()
                val size = o["size"]?.jsonPrimitive?.longOrNull ?: return@mapNotNull null
                val done = o["done"]?.jsonPrimitive?.longOrNull ?: 0L
                val location = o["location"]?.jsonPrimitive?.contentOrNull.orEmpty()
                if (nowMs - at > FETCH_KEEP_MS) {
                    if (location.isNotEmpty()) drop(location)
                    return@mapNotNull null
                }
                val by = o["by"]?.jsonPrimitive?.contentOrNull.orEmpty()
                if (msg.isEmpty() || contact.isEmpty() || holder.isEmpty() || size <= 0L) null
                else SavedFetch(msg, contact, holder, name, size, done.coerceIn(0L, size), location, by, at)
            }
        }.getOrDefault(emptyList())
    }

    fun save(items: List<SavedFetch>) {
        runCatching {
            val json = buildJsonObject {
                put("v", 1)
                put("list", buildJsonArray {
                    for (f in items) add(buildJsonObject {
                        put("message", f.message)
                        put("contact", f.contact)
                        put("holder", f.holder)
                        put("name", f.name)
                        put("size", f.size)
                        put("done", f.done)
                        put("location", f.location)
                        put("by", f.by)
                        put("at", f.at)
                    })
                })
            }.toString()
            file.parentFile?.mkdirs()
            val tmp = File(file.parentFile, "${file.name}.tmp")
            tmp.writeText(json)
            if (!tmp.renameTo(file)) { tmp.copyTo(file, overwrite = true); tmp.delete() }
        }
    }
}
