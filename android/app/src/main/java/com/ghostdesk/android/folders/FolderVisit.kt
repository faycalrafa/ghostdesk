package com.ghostdesk.android.folders

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NEARBY_SIZE_MAX
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbySource
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.NearbyTicket
import java.io.InputStream
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive

/* As gd_share_visit.c: nothing the other device says is taken unless it answers what was asked here. */

private const val ENTRIES_MAX = 2000 // of one folder, as the screen holds them
private const val PUTS_MAX = 64
private const val PLAY_WAIT_MS = 10_000L
private const val R_LAST = 1L shl 31

/** The one device whose folders this phone looks into. Every function is safe from any thread. */
class FolderVisit(
    private val services: NearbyServices, private val saves: NearbyStore, private val clock: () -> Long,
    private val idleMs: Long,
    /** Brings up a fast route and returns the device with it; blocks. */
    private val upgrade: ((String) -> NearbyDevice?)? = null,
    private val expect: (String) -> Unit = {}
) {
    private val now = MutableStateFlow(FolderView())
    val state: StateFlow<FolderView> = now.asStateFlow()

    private var view: FolderView
        get() = now.value
        set(value) { now.value = value }

    private var channel: NearbyChannel? = null
    private var ticket: NearbyTicket? = null
    private var tries = 0
    private var next = 0L
    private var listing = 0L
    private var changing = 0L
    private var playing = 0L
    private var append = false

    private class Move(val r: Long, val share: String, val path: String) {
        var moved = 0L
        var saver: NearbyStore.Saver? = null // of a download, once the file was announced
        var from: InputStream? = null // of an upload
        var ready = false
        var ended = false
    }

    private var move: Move? = null
    private val queue = ArrayDeque<NearbySource>()

    private fun number(): Long {
        next = if (next >= R_LAST) 1 else next + 1
        return next
    }

    /** Returns what is wrong when nothing can be started. */
    @Synchronized
    fun browse(device: NearbyDevice): String? {
        close()
        val mine = ++tries
        val stop = NearbyTicket()
        ticket = stop
        view = FolderView(FolderVisitState.OPENING, device.id)
        val problem = services.open(device, FOLDER_SERVICE, tag = mine, ticket = stop) { opened, why ->
            if (opened == null) synchronized(this) {
                if (mine == tries) view = view.copy(state = FolderVisitState.CLOSED, why = why)
            }
        }
        if (problem != null) view = FolderView()
        return problem
    }

    @Synchronized
    fun close() {
        tries++
        abandon(FolderMove.CANCELLED)
        ticket?.cancel()
        channel?.close("ended")
        channel = null
        ticket = null
        listing = 0
        changing = 0
        playing = 0
        view = FolderView()
    }

    @Synchronized
    fun list(share: String, path: String, more: Boolean = false) {
        val open = channel ?: return
        append = more && view.more && view.share == share && view.path == path
        val after = if (append) view.entries.lastOrNull()?.name else null
        view = view.copy(
            share = share, path = path, entries = if (append) view.entries else emptyList(),
            more = append && view.more, note = "", loading = true
        )
        listing = number()
        val message = request("list", listing, share, path)
        open.send(if (after == null) message else JsonObject(message + ("after" to JsonPrimitive(after))))
    }

    private fun request(t: String, r: Long, share: String, path: String) =
        JsonObject(folderMessage(t, r) + mapOf("share" to JsonPrimitive(share), "path" to JsonPrimitive(path)))

    /** Downloads a file to Downloads. False while a transfer runs or nothing is open. */
    @Synchronized
    fun get(share: String, path: String): Boolean {
        if (overFast(share) { get(share, path) }) return true
        val open = channel ?: return false
        if (move != null) return false
        val m = Move(number(), share, path)
        view = view.copy(transfer = FolderTransfer(false, path.substringAfterLast('/'), ref = "$share\n$path"))
        begin(m)
        open.send(request("get", m.r, share, path))
        return true
    }

    /** Downloads what [ref] of an earlier [FolderTransfer] names from [device], and opens its folders for that. Returns what is wrong. */
    fun again(device: NearbyDevice, ref: String): String? {
        val share = ref.substringBefore('\n')
        val path = ref.substringAfter('\n', "")
        if (path.isEmpty() || !sharePathOk(path)) return "Open the folder to send this again."
        val mine = synchronized(this) {
            if (move != null) return "A transfer is running."
            if (view.state != FolderVisitState.OPEN || view.device != device.id) browse(device)?.let { return it }
            tries
        }
        thread(name = "folder-again", isDaemon = true) {
            var waited = 0
            while (waited++ < 150 && synchronized(this) { tries == mine && view.state == FolderVisitState.OPENING }) Thread.sleep(100)
            synchronized(this) { if (tries == mine && view.state == FolderVisitState.OPEN) get(share, path) }
        }
        return null
    }

    /** Uploads [files] into the folder [path], one after the other. */
    @Synchronized
    fun put(share: String, path: String, files: List<NearbySource>): Boolean {
        if (files.isNotEmpty() && overFast(share) { put(share, path, files) }) return true
        if (channel == null || move != null || files.isEmpty() || files.size > PUTS_MAX) return false
        queue.clear()
        queue.addAll(files)
        sendNext(share, path)
        return true
    }

    /** Asks the other device to cast a file to this one. Its note is `old` when it does not know how. */
    @Synchronized
    fun play(share: String, path: String): Boolean {
        if (overFast(share) { play(share, path) }) return true
        val open = channel ?: return false
        if (playing != 0L) return false
        val r = number()
        playing = r
        expect(view.device)
        view = view.copy(note = "", busy = true)
        thread(name = "folder-play", isDaemon = true) {
            Thread.sleep(PLAY_WAIT_MS)
            synchronized(this) {
                if (playing != r) return@thread
                playing = 0
                view = view.copy(note = "old", busy = false)
            }
        }
        return open.send(request("play", r, share, path))
    }

    fun mkdir(share: String, path: String) = change("mkdir", share, path)

    fun rename(share: String, path: String, to: String) = change("rename", share, path, mapOf("to" to JsonPrimitive(to)))

    fun delete(share: String, path: String, recursive: Boolean = false) =
        change("delete", share, path, if (recursive) mapOf("recursive" to JsonPrimitive(true)) else emptyMap())

    @Synchronized
    private fun change(t: String, share: String, path: String, more: Map<String, JsonPrimitive> = emptyMap()): Boolean {
        if (overFast(share) { change(t, share, path, more) }) return true
        val open = channel ?: return false
        if (changing != 0L) return false
        changing = number()
        view = view.copy(note = "", busy = true)
        return open.send(JsonObject(request(t, changing, share, path) + more))
    }

    @Synchronized
    fun cancel() = abandon(FolderMove.CANCELLED)

    /**
     * Only listing works over Bluetooth. A direct network is asked for, the folders are opened again over it and [again]
     * runs there; without one, [again] runs here and the other device answers "slow". False when nothing is to do.
     */
    private fun overFast(share: String, again: () -> Unit): Boolean {
        val bring = upgrade ?: return false
        val open = channel?.takeIf { it.overBluetooth && it !== refused } ?: return false
        val device = view.device
        val folder = if (view.share == share) view.path else ""
        view = view.copy(busy = true, note = "")
        thread(name = "folder-fast", isDaemon = true) {
            val target = bring(device)
            val opened = synchronized(this) {
                if (channel !== open) return@thread // the owner went elsewhere
                if (target == null) {
                    refused = open
                    view = view.copy(busy = false)
                    again()
                    return@thread
                }
                browse(target)
                tries
            }
            var waited = 0
            while (waited++ < 150 && synchronized(this) { tries == opened && view.state == FolderVisitState.OPENING }) Thread.sleep(100)
            synchronized(this) {
                if (tries != opened || view.state != FolderVisitState.OPEN) return@thread
                list(share, folder)
                again()
            }
        }
        return true
    }

    /** The channel for which no fast route could be made. */
    private var refused: NearbyChannel? = null

    /* ---- the channel ---- */

    @Synchronized
    internal fun opened(next: NearbyChannel, args: JsonObject) {
        if (next.tag != tries || view.state != FolderVisitState.OPENING) return next.close("ended")
        channel = next
        view = view.copy(state = FolderVisitState.OPEN, shares = folderOffers(args))
    }

    @Synchronized
    internal fun closed(ended: NearbyChannel, reason: String) {
        if (ended !== channel) return
        channel = null
        finish(FolderMove.FAILED, "storage")
        listing = 0
        changing = 0
        playing = 0
        view = FolderView(FolderVisitState.CLOSED, view.device, why = reason, transfer = view.transfer)
    }

    @Synchronized
    internal fun packet(from: NearbyChannel, kind: Int, data: ByteArray) {
        if (from !== channel) return
        if (kind == FOLDER_DATA) return save(data)
        if (kind != NearbyPacket.JSON) return
        val root = folderJson(data) ?: return
        val t = root.str("t") ?: return
        if (t == "shares") {
            view = view.copy(shares = folderOffers(root))
            if (view.share.isNotEmpty() && view.shares.none { it.id == view.share }) {
                listing = 0
                view = view.copy(share = "", path = "", entries = emptyList(), more = false, loading = false)
            }
            return
        }
        val r = root.num("r")?.takeIf { it >= 1 } ?: return
        val m = move?.takeIf { it.r == r }
        val put = view.transfer?.put == true
        when {
            t == "entries" && r == listing -> entries(root)
            t == "file" && m != null && !put && m.saver == null -> download(m, root.num("size"))
            t == "end" && m != null && !put -> downloaded(m)
            t == "ready" && m != null && put && !m.ready -> send(m)
            t == "ok" && m != null && put && m.ended -> {
                release()
                sendNext(m.share, m.path)
                if (move == null) relist()
            }
            t == "ok" && r == playing -> {
                playing = 0
                view = view.copy(busy = false)
            }
            t == "ok" && r == changing -> {
                changing = 0
                view = view.copy(busy = false)
                relist()
            }
            t == "no" -> {
                val why = root.str("why")?.takeIf { w -> w.length in 1..15 && w.all { it in 'a'..'z' } } ?: "storage"
                if (m != null) finish(FolderMove.FAILED, why)
                else if (r == listing) {
                    listing = 0
                    view = view.copy(note = why, loading = false)
                } else if (r == playing) {
                    playing = 0
                    view = view.copy(note = why, busy = false)
                } else if (r == changing) {
                    changing = 0
                    view = view.copy(note = why, busy = false)
                }
            }
        }
    }

    private fun relist() {
        if (view.share.isNotEmpty()) list(view.share, view.path)
    }

    private fun entries(root: JsonObject) {
        listing = 0
        val list = (root["list"] as? JsonArray).orEmpty().mapNotNull {
            val e = it as? JsonObject ?: return@mapNotNull null
            val name = e.str("name")?.takeIf { n -> '/' !in n && n.isNotEmpty() && sharePathOk(n) } ?: return@mapNotNull null
            FolderEntry(name, e.flag("dir"), maxOf(0, e.num("size") ?: 0), e.num("mtime") ?: 0)
        }
        val all = ((if (append) view.entries else emptyList()) + list).take(ENTRIES_MAX)
        view = view.copy(entries = all, more = root.flag("more") && all.size < ENTRIES_MAX, loading = false)
    }

    /* ---- the transfer ---- */

    private var told = 0L
    private var toldMs = 0L
    private var speed = 0.0

    private fun progress(done: Long) {
        val at = clock()
        if (done < told || toldMs == 0L) {
            told = done; toldMs = at; speed = 0.0
        } else if (at - toldMs >= 500) {
            val step = (done - told) * 1000.0 / (at - toldMs)
            speed = if (speed > 0) 0.5 * speed + 0.5 * step else step
            told = done; toldMs = at
        }
        view = view.copy(transfer = view.transfer?.copy(done = done, speed = speed.toLong()))
    }

    /** Closes the files of a transfer; what was half downloaded goes. */
    private fun release() {
        val m = move ?: return
        move = null
        runCatching { m.saver?.discard() }
        runCatching { m.from?.close() }
    }

    private fun finish(state: FolderMove, why: String = "") {
        if (move == null) return
        release()
        queue.clear()
        toldMs = 0
        view = view.copy(transfer = view.transfer?.copy(state = state, why = why, speed = 0))
    }

    /** Tells the other device to stop, and ends the transfer here. */
    private fun abandon(state: FolderMove, why: String = "") {
        val m = move ?: return
        channel?.send(folderMessage("cancel", m.r))
        finish(state, why)
    }

    private fun begin(m: Move) {
        m.moved = clock()
        move = m
        thread(name = "folder-visit", isDaemon = true) {
            while (true) {
                synchronized(this) {
                    if (move !== m) return@thread
                    if (m.ready && !m.ended) pump(m)
                    if (move === m && clock() - m.moved >= idleMs) abandon(FolderMove.FAILED, "storage")
                }
                Thread.sleep(if (m.ready) 4 else 50)
            }
        }
    }

    private fun download(m: Move, size: Long?) {
        if (size == null || size !in 0..NEARBY_SIZE_MAX) return abandon(FolderMove.FAILED, "storage")
        try {
            if (saves.freeBytes() - SHARE_SPARE <= size) return abandon(FolderMove.FAILED, "space")
            m.saver = saves.create(view.transfer!!.name)
            m.moved = clock()
            view = view.copy(transfer = view.transfer?.copy(size = size))
        } catch (e: Exception) {
            failed(e)
        }
    }

    private fun failed(e: Exception) {
        AppLog.w("Folders", "A transfer failed: ${e.javaClass.simpleName}")
        abandon(FolderMove.FAILED, if ((e as? NearbyException)?.reason == "space") "space" else "storage")
    }

    private fun save(data: ByteArray) {
        val m = move ?: return
        val saver = m.saver ?: return
        val t = view.transfer ?: return
        if (data.size > t.size - t.done) return abandon(FolderMove.FAILED, "storage") // more than was announced
        try {
            saver.write(data, data.size)
            m.moved = clock()
            progress(t.done + data.size)
        } catch (e: Exception) {
            failed(e)
        }
    }

    private fun downloaded(m: Move) {
        val t = view.transfer ?: return
        val saver = m.saver
        if (saver == null || t.done != t.size) return finish(FolderMove.FAILED, "storage")
        try {
            saver.commit()
            m.saver = null
            view = view.copy(transfer = t.copy(where = saver.location))
            finish(FolderMove.DONE)
        } catch (e: Exception) {
            AppLog.w("Folders", "A file could not be saved: ${e.javaClass.simpleName}")
            finish(FolderMove.FAILED, "storage")
        }
    }

    private fun sendNext(share: String, folder: String) {
        val source = queue.removeFirstOrNull()
        if (source == null) {
            view = view.copy(transfer = view.transfer?.copy(state = FolderMove.DONE))
            return
        }
        val path = if (folder.isEmpty()) source.name else "$folder/${source.name}"
        view = view.copy(transfer = FolderTransfer(true, source.name, size = source.size, left = queue.size))
        val from = if ('/' !in source.name && sharePathOk(path)) runCatching(source.open).getOrNull() else null
        if (from == null || source.size !in 0..NEARBY_SIZE_MAX) {
            runCatching { from?.close() }
            queue.clear()
            val why = if (sharePathOk(path)) "missing" else "name"
            view = view.copy(transfer = view.transfer?.copy(state = FolderMove.FAILED, why = why))
            return
        }
        val m = Move(number(), share, folder).apply { this.from = from }
        begin(m)
        val more = mapOf("size" to JsonPrimitive(source.size), "replace" to JsonPrimitive(false))
        channel?.send(JsonObject(request("put", m.r, share, path) + more))
    }

    /** The other device is ready for the bytes. */
    private fun send(m: Move) {
        m.ready = true
        pump(m)
    }

    private fun pump(m: Move) {
        val open = channel ?: return
        val t = view.transfer ?: return
        var done = t.done
        val buffer = ByteArray(FOLDER_CHUNK)
        try {
            while (done < t.size && open.backlog < FOLDER_BACKLOG) {
                val n = m.from!!.read(buffer, 0, minOf(t.size - done, buffer.size.toLong()).toInt())
                if (n <= 0 || !open.send(FOLDER_DATA, buffer.copyOf(n))) return abandon(FolderMove.FAILED, "storage")
                done += n
                m.moved = clock()
            }
        } catch (e: Exception) {
            return failed(e)
        }
        progress(done)
        if (done == t.size && !m.ended) {
            open.send(folderMessage("end", m.r))
            m.ended = true
        }
    }
}

/** The shares that a device offers; anything odd is left out. */
internal fun folderOffers(from: JsonObject): List<FolderOffer> = (from["shares"] as? JsonArray).orEmpty().mapNotNull {
    val share = it as? JsonObject ?: return@mapNotNull null
    val id = share.str("id")?.takeIf { id -> shareHex(id, 16) } ?: return@mapNotNull null
    val name = share.str("name")?.takeIf(::shareLabelOk) ?: return@mapNotNull null
    FolderOffer(id, name, ShareLevel.of(share.str("level")) ?: return@mapNotNull null)
}.take(SHARES_MAX)
