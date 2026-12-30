package com.ghostdesk.android.folders

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.replaceFile
import java.io.File
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put

data class SharedBy(
    val id: String,
    val name: String,
    val type: String,
    val folders: List<String>,
    val online: Boolean
)

private const val LOOK_AGAIN_MS = 60_000L
private const val AT_ONCE = 4

/** Who shares folders with this phone (`shared-with-me.json`): asked over a short channel of its own, and what was said last is kept. */
class FolderLook(
    private val file: File?, private val clock: () -> Long = { System.nanoTime() / 1_000_000 },
    /** Opens the service `folder` with this tag; [onResult] gets a reason when no channel came to be. */
    private val open: (device: NearbyDevice, tag: Any, failed: (why: String) -> Unit) -> String?
) {
    /** The tag of a channel that only looks. */
    internal class Ask(val id: String, val name: String, val type: String)

    private val entries = LinkedHashMap<String, SharedBy>()
    private val asked = HashMap<String, Long>()
    private val asking = HashSet<String>()
    private val now = MutableStateFlow(emptyList<SharedBy>())
    val shared: StateFlow<List<SharedBy>> = now.asStateFlow()

    /** No device has answered yet since the app was started. */
    private val first = MutableStateFlow(true)
    val looking: StateFlow<Boolean> = first.asStateFlow()

    init {
        runCatching {
            for (one in Json.parseToJsonElement(file!!.readText()) as JsonArray) {
                val o = one as? JsonObject ?: continue
                val folders = (o["folders"] as? JsonArray).orEmpty().mapNotNull { it.jsonPrimitive.contentOrNull }
                val id = o.str("id")?.takeIf(::shareDeviceOk) ?: continue
                if (folders.isNotEmpty()) entries[id] = SharedBy(id, o.str("name").orEmpty(), o.str("type") ?: "desktop", folders, false)
            }
        }
        now.value = sorted()
    }

    private fun sorted() = entries.values.sortedWith(compareBy({ !it.online }, { it.name.lowercase() }))

    /** While the page is open: [devices] are in reach, and [known] are the own devices and the friends. */
    @Synchronized
    fun look(devices: List<NearbyDevice>, known: Set<String>) {
        val here = devices.map { it.id }.toSet()
        if (entries.keys.retainAll(known)) save()
        entries.replaceAll { id, by -> by.copy(online = id in here) }
        now.value = sorted()
        val at = clock()
        val due = devices.filter { d ->
            d.id in known && d.id !in asking && d.routes.any { it.kind != NearbyRouteKind.BLUETOOTH } && asked[d.id].let { it == null || at - it >= LOOK_AGAIN_MS }
        }
        if (due.isEmpty() && asking.isEmpty()) first.value = false
        for (d in due.take(AT_ONCE - asking.size)) {
            asked[d.id] = at
            asking.add(d.id)
            if (open(d, Ask(d.id, d.name, d.type)) { why -> ended(d.id, why) } != null) ended(d.id, "")
        }
    }

    /** The device let us in and named its folders. */
    @Synchronized
    internal fun answered(ask: Ask, folders: List<String>) {
        if (folders.isEmpty()) entries.remove(ask.id)
        else entries[ask.id] = SharedBy(ask.id, ask.name, ask.type, folders, true)
        save()
        ended(ask.id, "")
    }

    /** `unpaired` and `hidden` mean that it shares nothing with us any more; after any other end the last answer stands. */
    @Synchronized
    internal fun ended(id: String, why: String) {
        asking.remove(id)
        first.value = false
        if ((why == "unpaired" || why == "hidden") && entries.remove(id) != null) save()
        now.value = sorted()
    }

    private fun save() {
        val json = buildJsonArray {
            for (e in entries.values) add(buildJsonObject {
                put("id", e.id); put("name", e.name); put("type", e.type)
                put("folders", buildJsonArray { e.folders.forEach { add(JsonPrimitive(it)) } })
            })
        }
        file?.let { replaceFile(it, json.toString()) }
    }
}
