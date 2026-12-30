package com.ghostdesk.android.nearby

import java.io.File
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json

internal const val PARTS_KEEP_MS = 7L * 24 * 60 * 60 * 1000L
private const val PARTS_MAX = 64

/** Paused here, and cancelled here: values of [NearbyPart.by]. */
internal const val BY_ME = "me"
internal const val BY_GONE = "gone"

/** What this phone has of one transfer with a `tid`: files before [file] are complete, and [location] is the part of it. */
@Serializable
data class NearbyPart(
    val tid: String, val peer: String, val peerName: String = "", val files: List<NearbyFile> = emptyList(), val file: Int = 0,
    val at: Long = 0, val location: String = "", val where: String = "", val by: String = "", val atMs: Long = 0
) {
    val total: Long get() = files.sumOf { it.size }
    val before: Long get() = files.take(file).sumOf { it.size }
    internal val over: Boolean get() = file >= files.size || by == BY_GONE
}

internal val partsJson = Json { ignoreUnknownKeys = true }

/** Replaces [file] as a whole, or leaves it as it was. */
internal fun replaceFile(file: File, text: String) {
    runCatching {
        file.parentFile?.mkdirs()
        val next = File(file.parentFile, "${file.name}.tmp")
        next.writeText(text)
        if (!next.renameTo(file)) next.delete()
    }
}

/** The receiver's side of transfers that go on after a cut or a restart (R27), as tr_nearby_parts.c. Safe from any thread. */
class NearbyParts(
    private val file: File?, private val clock: () -> Long = System::currentTimeMillis,
    /** Removes a part that nobody goes on with. */
    private val drop: (location: String) -> Unit = {}
) {
    private val list = LinkedHashMap<String, NearbyPart>()
    private val taken = HashSet<String>()

    init {
        val saved = runCatching { partsJson.decodeFromString<List<NearbyPart>>(file!!.readText()) }.getOrDefault(emptyList())
        saved.filter { TID.matches(it.tid) && it.files.isNotEmpty() && it.file in 0..it.files.size }.take(PARTS_MAX).forEach { list[it.tid] = it }
        prune()
    }

    private fun prune() {
        val now = clock()
        list.values.filter { it.tid !in taken && now - it.atMs > PARTS_KEEP_MS }.forEach {
            if (it.location.isNotEmpty()) drop(it.location)
            list.remove(it.tid)
        }
    }

    private fun save() = file?.let { replaceFile(it, partsJson.encodeToString(list.values.toList())) }

    private fun put(part: NearbyPart) {
        list[part.tid] = part.copy(atMs = clock())
        save()
    }

    /** Null: new. Throws the reason why it cannot go on: another peer or list, paused, cancelled, or under way. It is taken until [end]. */
    @Synchronized
    fun offered(peer: String, offer: NearbyOffer): NearbyPart? {
        prune()
        val part = list[offer.tid] ?: return null
        if (part.peer != peer || part.files != offer.files) throw NearbyException("invalid")
        if (part.by == BY_GONE) throw NearbyException("declined")
        if (part.by.isNotEmpty()) throw NearbyException("paused")
        if (!taken.add(offer.tid)) throw NearbyException("busy")
        return part
    }

    /** A new one was accepted; it is taken until [end]. False without room. */
    @Synchronized
    fun begin(peer: String, name: String, offer: NearbyOffer): Boolean {
        prune()
        if (offer.tid in list) return false
        if (list.size >= PARTS_MAX) list.remove(list.values.filter { it.over && it.tid !in taken }.minByOrNull { it.atMs }?.tid ?: return false)
        taken.add(offer.tid)
        put(NearbyPart(offer.tid, peer, name, offer.files))
        return true
    }

    /** [file] is being written to [location] and has [at] bytes; [where]: the file before it. */
    @Synchronized
    fun at(tid: String, file: Int, at: Long, location: String, where: String = "") {
        val part = list[tid] ?: return
        put(part.copy(file = file, at = at, location = location, where = part.where.ifEmpty { where }))
    }

    /** The connection ended. Without [keep], the part and the owner's yes are forgotten. */
    @Synchronized
    fun end(tid: String, keep: Boolean) {
        taken.remove(tid)
        val part = list[tid] ?: return
        if (keep && part.by != BY_GONE) return
        if (part.location.isNotEmpty()) drop(part.location)
        if (part.by == BY_GONE) put(part.copy(location = "", at = 0)) else {
            list.remove(tid)
            save()
        }
    }

    /** [BY_ME], [BY_GONE] or "". False when it is unknown or over. */
    @Synchronized
    fun mark(tid: String, by: String): Boolean {
        val part = list[tid]?.takeIf { !it.over } ?: return false
        if (by == BY_GONE && tid !in taken && part.location.isNotEmpty()) drop(part.location)
        put(if (by == BY_GONE && tid !in taken) part.copy(by = by, location = "", at = 0) else part.copy(by = by))
        return true
    }

    @Synchronized
    fun by(tid: String): String = list[tid]?.by.orEmpty()

    /** Those that may go on. */
    @Synchronized
    fun waiting(): List<NearbyPart> = list.values.filter { !it.over }

    private companion object {
        val TID = Regex("[0-9a-f]{16}")
    }
}
