package com.ghostdesk.android.folders

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NEARBY_SIZE_MAX
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.NearbyVerdict
import java.io.InputStream
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.add
import kotlinx.serialization.json.addJsonObject
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* The sharing side of gd_share.c; the other side is FolderVisit. */

internal const val FOLDER_SERVICE = "folder"
internal const val FOLDER_DATA = 0x40
internal const val FOLDER_CHUNK = 64 shl 10
internal const val FOLDER_BACKLOG = 256 shl 10 // little, so that a share taken away stops soon
internal const val FOLDER_IDLE_MS = 60_000L
private const val PAGE_BYTES = 56_000 // of "entries", under the size of one JSON packet
private const val R_MAX = 1L shl 31
private const val LINKS_MAX = 32
private const val LOOK_MS = 500L // how often a transfer asks Android whether the folder is still there

internal fun JsonObject.str(key: String): String? = (get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content
internal fun JsonObject.num(key: String): Long? = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull
internal fun JsonObject.flag(key: String): Boolean = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.booleanOrNull == true

internal fun folderJson(data: ByteArray): JsonObject? =
    runCatching { Json.parseToJsonElement(String(data)) as JsonObject }.getOrNull()

internal fun folderMessage(t: String, r: Long) = buildJsonObject {
    put("t", t)
    put("r", r)
}

/** A share as the owner's screen shows it. */
data class FolderShare(val share: Share, val available: Boolean)

/**
 * The service `folder`. Levels are checked here, at every request. [known] says whether a device is paired or a friend.
 * Every function is safe from any thread and may read and write files.
 */
class FolderHost(
    services: NearbyServices, private val store: ShareStore, private val trees: (String) -> ShareTree,
    private val known: (String) -> Boolean, saves: NearbyStore, private val release: (String) -> Unit = {},
    private val clock: () -> Long = { System.nanoTime() / 1_000_000 }, private val idleMs: Long = FOLDER_IDLE_MS,
    /** Brings up a fast route and returns the device with it. */
    upgrade: ((String) -> NearbyDevice?)? = null,
    /** Casts an open file to the device that asked; false when a cast runs already. Null answers `missing`. */
    private val play: ((String, InputStream, Long, String) -> Boolean)? = null,
    private val endShared: () -> Unit = {},
    /** Lets the cast that "play" asks for in without a question. */
    expect: (String) -> Unit = {}
) : NearbyServiceHandler {
    override val name = FOLDER_SERVICE

    /** Looking into the folders of another device. */
    val visit = FolderVisit(services, saves, clock, idleMs, upgrade, expect)

    /** Who shares with this phone; set once, before the first channel. */
    lateinit var look: FolderLook
        internal set

    private class Transfer(
        val r: Long, val share: String, val path: String, val replace: Boolean,
        val put: ShareFiles.Put? = null, val from: InputStream? = null, var left: Long = 0
    ) {
        var moved = 0L
    }

    /** A device that looks into folders of this phone. Its monitor guards [transfer] and [told]. */
    private class Link(val channel: NearbyChannel) {
        var transfer: Transfer? = null
        var told: JsonObject? = null
    }

    private val links = mutableListOf<Link>() // guarded by itself

    private val now = MutableStateFlow(emptyList<FolderShare>())

    /** What this phone shares. */
    val shares: StateFlow<List<FolderShare>> = now.asStateFlow()

    init {
        thread(name = "folder-clean", isDaemon = true) { // not on the screen's thread: this asks Android
            now.value = snapshot()
            store.shares.forEach { runCatching { ShareFiles(trees(it.path)).clean() } }
        }
    }

    private fun available(share: Share) = runCatching { trees(share.path).root() != null }.getOrDefault(false)

    private fun snapshot() = store.shares.map { FolderShare(it, available(it)) }

    /* ---- the owner ---- */

    /** Returns what is wrong, or null. */
    fun add(name: String, path: String, level: ShareLevel, devices: List<String>): String? {
        val problem = synchronized(store) {
            val share = Share(shareRandomHex(8), name, path, level, devices.distinct())
            when {
                !shareLabelOk(name) -> "A name is 1 to $SHARE_LABEL_MAX characters."
                store.shares.size >= SHARES_MAX -> "At most $SHARES_MAX folders can be shared."
                !available(share) -> "That folder is not available."
                else -> devicesProblem(share.devices, emptyList())
                    ?: if (store.save(store.shares + share)) null else "The folder could not be saved."
            }
        }
        if (problem == null) refresh()
        return problem
    }

    /** Changes what is given. Returns what is wrong, or null. */
    fun edit(id: String, name: String? = null, level: ShareLevel? = null, devices: List<String>? = null): String? {
        var cut = false // narrowed, or a device unticked
        val problem = synchronized(store) {
            val old = store.shares.find { it.id == id } ?: return "That folder is not shared any more."
            val next = old.copy(name = name ?: old.name, level = level ?: old.level, devices = devices?.distinct() ?: old.devices)
            cut = next.level < old.level || !next.devices.containsAll(old.devices)
            when {
                !shareLabelOk(next.name) -> "A name is 1 to $SHARE_LABEL_MAX characters."
                else -> devicesProblem(next.devices, old.devices)
                    ?: if (store.save(store.shares.map { if (it.id == id) next else it })) null
                    else "The folder could not be saved."
            }
        }
        if (problem == null) {
            if (cut) endShared()
            refresh()
        }
        return problem
    }

    fun remove(id: String): String? {
        synchronized(store) {
            val old = store.shares.find { it.id == id } ?: return null
            if (!store.save(store.shares - old)) return "The folder could not be saved."
            if (store.shares.none { it.path == old.path }) release(old.path)
        }
        endShared()
        refresh()
        return null
    }

    private fun devicesProblem(devices: List<String>, before: List<String>): String? = when {
        devices.size > SHARE_DEVICES_MAX -> "Too many devices are ticked."
        devices.any { !shareDeviceOk(it) || it !in before && !known(it) } -> "Only your devices and friends can be ticked."
        else -> null
    }

    /** Looks again at what Android still allows, and tells the devices that look. */
    fun refresh() {
        now.value = snapshot()
        synchronized(links) { links.toList() }.forEach { synchronized(it) { tell(it) } }
    }

    /** The shares that name [device] and are available. */
    private fun offer(device: String): JsonObject = buildJsonObject {
        put("shares", buildJsonArray {
            store.shares.filter { device in it.devices && available(it) }.forEach {
                addJsonObject {
                    put("id", it.id)
                    put("name", it.name)
                    put("level", it.level.word)
                }
            }
        })
    }

    /** Only with the link's monitor. */
    private fun tell(link: Link) {
        val offer = offer(link.channel.peer)
        if (offer == link.told) return
        if (link.channel.send(JsonObject(offer + ("t" to JsonPrimitive("shares"))))) link.told = offer
    }

    /* ---- the service ---- */

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict =
        if (ask.relation == NearbyRelation.STRANGER) NearbyVerdict.TurnAway("unpaired")
        else NearbyVerdict.LetIn(offer(ask.id))

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        (channel.tag as? FolderLook.Ask)?.let {
            look.answered(it, folderOffers(ask.accepted).map { offer -> offer.name })
            return channel.close("ended")
        }
        if (!channel.incoming) return visit.opened(channel, ask.accepted)
        val link = Link(channel)
        synchronized(links) {
            if (links.size >= LINKS_MAX) return channel.close("full")
            links.add(link)
        }
        synchronized(link) { tell(link) } // the shares may have changed since judge()
    }

    private fun link(channel: NearbyChannel) = synchronized(links) { links.find { it.channel === channel } }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (!channel.incoming) return visit.packet(channel, kind, data)
        val link = link(channel) ?: return
        synchronized(link) {
            if (kind == FOLDER_DATA) received(link, data)
            else if (kind == NearbyPacket.JSON) folderJson(data)?.let { asked(link, it) }
        }
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        (channel.tag as? FolderLook.Ask)?.let { return look.ended(it.id, reason) }
        if (!channel.incoming) return visit.closed(channel, reason)
        val link = link(channel) ?: return
        synchronized(links) { links.remove(link) }
        synchronized(link) { drop(link) }
    }

    /* ---- requests; all with the link's monitor ---- */

    /** The share this device may use for [t], or null. Asked anew each time. */
    private fun permitted(link: Link, id: String?, t: String, replace: Boolean): Share? =
        store.shares.find { it.id == id }?.takeIf { link.channel.peer in it.devices && it.level.allows(t, replace) }

    private fun still(link: Link, t: Transfer) =
        permitted(link, t.share, if (t.put != null) "put" else "get", t.replace) != null

    private fun refuse(link: Link, r: Long, why: String) {
        link.channel.send(JsonObject(folderMessage("no", r) + ("why" to JsonPrimitive(why))))
    }

    private fun ok(link: Link, r: Long, name: String? = null) {
        val message = folderMessage("ok", r)
        link.channel.send(if (name == null) message else JsonObject(message + ("name" to JsonPrimitive(name))))
    }

    /** Forgets the transfer; what was half written goes. */
    private fun drop(link: Link) {
        val t = link.transfer ?: return
        link.transfer = null
        runCatching { t.from?.close() }
        t.put?.abort()
    }

    private fun fail(link: Link, why: String) {
        val r = link.transfer?.r ?: return
        drop(link)
        refuse(link, r, why)
    }

    private fun received(link: Link, data: ByteArray) {
        val t = link.transfer
        val put = t?.put ?: return // left over from an upload that was refused
        if (!still(link, t)) return fail(link, "permission")
        try {
            put.write(data)
            if (data.isNotEmpty()) t.moved = clock()
        } catch (e: Exception) {
            fail(link, shareWhy(e))
        }
    }

    private fun asked(link: Link, request: JsonObject) {
        val t = request.str("t") ?: return
        val r = request.num("r")?.takeIf { it in 1..R_MAX } ?: return
        val running = link.transfer
        when (t) {
            "cancel" -> if (running?.r == r) drop(link)
            "end" -> if (running?.r == r && running.put != null) finish(link, running)
            "list", "get", "put", "mkdir", "rename", "delete", "play" -> try {
                serve(link, t, r, request)
            } catch (e: Exception) {
                val why = shareWhy(e)
                if (why == "storage") AppLog.w("Folders", "A request failed: ${e.javaClass.simpleName}")
                refuse(link, r, why)
            }
        }
    }

    private fun finish(link: Link, t: Transfer) {
        if (!still(link, t) || !available(t.share)) return fail(link, "permission")
        try {
            val name = t.put!!.finish()
            ok(link, t.r, name)
            drop(link)
        } catch (e: Exception) {
            fail(link, shareWhy(e))
        }
    }

    private fun available(id: String) = store.shares.find { it.id == id }?.let(::available) == true

    /** One request on a path: checked, then done. */
    private fun serve(link: Link, t: String, r: Long, request: JsonObject) {
        if (t != "list" && link.channel.overBluetooth) throw ShareNo("slow")
        val replace = request.flag("replace")
        val share = permitted(link, request.str("share"), if (t == "play") "get" else t, replace) ?: throw ShareNo("permission")
        val path = request.str("path")?.takeIf(::sharePathOk) ?: throw ShareNo("name")
        if ((t == "get" || t == "put") && link.transfer != null) throw ShareNo("busy") // one at a time
        if (!available(share)) {
            now.value = snapshot()
            tell(link)
            throw ShareNo("missing")
        }
        val files = ShareFiles(trees(share.path))
        when (t) {
            "list" -> list(link, files, path, request, r)
            "get" -> {
                val (from, size) = files.get(path)
                start(link, Transfer(r, share.id, path, false, from = from, left = size))
                link.channel.send(JsonObject(folderMessage("file", r) + ("size" to JsonPrimitive(size))))
            }
            "put" -> {
                val size = request.num("size")?.takeIf { it >= 0 } ?: throw ShareNo("storage")
                if (size > NEARBY_SIZE_MAX) throw ShareNo("space")
                start(link, Transfer(r, share.id, path, replace, put = files.put(path, size, replace)))
                link.channel.send(folderMessage("ready", r))
            }
            "play" -> play(link, files, path, r)
            "mkdir" -> ok(link, r, files.mkdir(path))
            "rename" -> {
                val to = request.str("to")?.takeIf { it.isNotEmpty() && sharePathOk(it) } ?: throw ShareNo("name")
                files.rename(path, to)
                ok(link, r)
            }
            else -> {
                files.delete(path, request.flag("recursive"))
                ok(link, r)
            }
        }
    }

    /** The file is cast to the device that asked for it: no bytes go through this channel. */
    private fun play(link: Link, files: ShareFiles, path: String, r: Long) {
        val cast = play ?: throw ShareNo("missing")
        val (from, size) = files.get(path)
        val name = path.substringAfterLast('/')
        if (!cast(link.channel.peer, from, size, name)) {
            runCatching { from.close() }
            throw ShareNo("busy")
        }
        ok(link, r, name)
    }

    private fun list(link: Link, files: ShareFiles, path: String, request: JsonObject, r: Long) {
        val after = if ("after" in request) request.str("after") ?: throw ShareNo("name") else ""
        val (entries, further) = files.list(path, after)
        var more = further
        var bytes = 0
        val list = buildJsonArray {
            for (e in entries) {
                if (bytes > PAGE_BYTES) { // the rest after this one
                    more = true
                    break
                }
                val entry = buildJsonObject {
                    put("name", e.name)
                    put("dir", e.dir)
                    put("size", maxOf(0, e.size))
                    put("mtime", e.mtime)
                }
                bytes += entry.toString().toByteArray().size + 1
                add(entry)
            }
        }
        val rest = mapOf("list" to list, "more" to JsonPrimitive(more))
        link.channel.send(JsonObject(folderMessage("entries", r) + rest))
    }

    /** A transfer has a thread of its own: it sends, and ends what stalls or may not go on. */
    private fun start(link: Link, t: Transfer) {
        t.moved = clock()
        link.transfer = t
        thread(name = "folder-transfer", isDaemon = true) {
            var looked = clock()
            val buffer = ByteArray(if (t.from != null) FOLDER_CHUNK else 0)
            while (true) {
                synchronized(link) {
                    if (link.transfer !== t) return@thread
                    try {
                        val look = clock() - looked >= LOOK_MS
                        if (look) looked = clock()
                        if (!still(link, t) || look && !available(t.share)) fail(link, "permission")
                        else {
                            if (t.from != null) send(link, t, buffer)
                            if (link.transfer === t && clock() - t.moved >= idleMs) fail(link, "storage")
                        }
                    } catch (e: Exception) {
                        fail(link, shareWhy(e))
                    }
                }
                Thread.sleep(if (t.from != null) 4 else 50)
            }
        }
    }

    /** What the queue has room for, and "end" after the last byte. */
    private fun send(link: Link, t: Transfer, buffer: ByteArray) {
        while (t.left > 0 && link.channel.backlog < FOLDER_BACKLOG) {
            val n = t.from!!.read(buffer, 0, minOf(t.left, buffer.size.toLong()).toInt())
            // A file that got shorter cannot be what was announced.
            if (n <= 0 || !link.channel.send(FOLDER_DATA, buffer.copyOf(n))) return fail(link, "storage")
            t.left -= n
            t.moved = clock()
        }
        if (t.left == 0L) {
            link.channel.send(folderMessage("end", t.r))
            drop(link)
        }
    }
}
