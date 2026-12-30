package com.ghostdesk.android.nearby

import android.content.Context
import android.content.Intent
import android.net.Uri
import com.ghostdesk.android.data.AppLog
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread

private const val TICK_MS = 1_000L

/** What sending needs of the hub. */
internal class SendDesk(
    val current: (String) -> NearbyDevice?,
    /** Can this device go on with a transfer? Blocks for up to a few seconds. */
    val resumes: (NearbyDevice) -> Boolean,
    val tracker: (String) -> NearbyEvents,
    /** More, or fewer, transfers run. */
    val changed: () -> Unit,
    /** False while the app may not use the network. */
    val active: () -> Boolean,
    /** One attempt with [sendFiles], which reports to the events. */
    val run: (NearbyDevice, List<NearbySource>, NearbyTicket, NearbyEvents, String, (NearbyResult, Long) -> NearbyResult) -> Unit
)

/** How an attempt counts: over, or paused until the next one. As settle() in tr_nearby_send.c. */
internal fun settleSend(outbox: NearbyOutbox, tid: String, sent: Boolean, result: NearbyResult, done: Long): NearbyResult {
    val mine = outbox.get(tid)?.by == BY_ME
    val lost = result.reason in setOf("connection", "unreachable", "identity") || result.state == NearbyState.REFUSED && result.reason == "busy"
    val theirs = result.reason == "paused"
    if (result.state == NearbyState.DONE) {
        outbox.remove(tid)
        return result
    }
    if (mine || sent && (lost || theirs)) {
        val by = if (mine) BY_ME else if (theirs) "them" else ""
        val now = outbox.ended(tid, done, by, null)
        return if (now?.over == true) NearbyResult(NearbyState.FAILED, now.why) else NearbyResult(NearbyState.PAUSED, by)
    }
    outbox.ended(tid, done, "", result.reason.ifEmpty { "cancelled" })
    return result
}

/** `Send files`: starts them, and lets them go on after a cut, a pause or a restart (R27). */
internal class NearbySends(
    private val context: Context, private val outbox: NearbyOutbox, private val parts: NearbyParts,
    private val kept: NearbyTransfers, private val desk: SendDesk
) {
    private val armed = AtomicBoolean()
    private val timer = ScheduledThreadPoolExecutor(1) { Thread(it, "nearby-outbox").apply { isDaemon = true } }.apply {
        setKeepAliveTime(10, TimeUnit.SECONDS)
        allowCoreThreadTimeOut(true)
    }

    /** What was left from the last run stands in the list again. */
    fun restore() {
        for (p in parts.waiting()) kept.restore(NearbyTransfer(p.tid, true, p.peer, p.peerName, p.files, p.before + p.at, NearbyState.PAUSED, p.by, direct = true, tid = p.tid, where = p.where))
        for (e in outbox.waiting()) kept.restore(NearbyTransfer(e.tid, false, e.peer, e.peerName, e.files.map { NearbyFile(it.name, it.size) }, e.done, NearbyState.PAUSED, e.by, tid = e.tid))
        wake()
    }

    /** Looks once a second while something waits. */
    fun wake() {
        if (outbox.waiting().none { it.by != BY_ME } || !armed.compareAndSet(false, true)) return
        timer.schedule({
            armed.set(false)
            while (desk.active()) {
                val next = outbox.next { id -> desk.current(id)?.routes?.any { !it.bluetooth } == true } ?: break
                goOn(next)
            }
            wake()
        }, TICK_MS, TimeUnit.MILLISECONDS)
    }

    /** Starts sending. [own]: links that this app made of its owner's own files. Returns what is wrong when nothing can be started. */
    fun send(device: NearbyDevice, uris: List<Uri>, own: Boolean): String? {
        if (uris.isEmpty()) return "There is nothing to send."
        if (uris.size > NEARBY_FILES_MAX) return "At most $NEARBY_FILES_MAX files can be sent at once."
        val tid = outbox.newTid()
        val ticket = NearbyTicket()
        val id = kept.add(NearbyTransfer(tid, false, device.id, device.name, peerUser = device.user), ticket)
        NearbyService.lend(context, uris)
        desk.changed()
        thread(name = "nearby-send", isDaemon = true) {
            val events = desk.tracker(id)
            try {
                val (sources, files) = nearbySources(context, uris, own).let { it.map { s -> s.first } to it.map { s -> s.second } }
                kept.edit(id) { it.copy(files = sources.map { file -> NearbyFile(file.name, file.size) }) }
                if (!outbox.add(OutboxEntry(tid, device.id, device.name, files, kept = own || uris.all(::keepLink)))) throw NearbyException("full")
                val slow = device.routes.isNotEmpty() && device.routes.all { it.bluetooth }
                val goesOn = !slow && desk.resumes(device)
                if (goesOn) kept.edit(id) { it.copy(tid = tid) } else outbox.plain(tid)
                attempt(tid, device, sources, ticket, events, if (goesOn) tid else "")
            } catch (e: Exception) {
                failed(id, events, e)
            }
        }
        return null
    }

    private fun attempt(tid: String, device: NearbyDevice, sources: List<NearbySource>, ticket: NearbyTicket, events: NearbyEvents, sent: String) {
        desk.run(device, sources, ticket, events, sent) { result, done -> settleSend(outbox, tid, sent.isNotEmpty(), result, done) }
        wake()
    }

    private fun failed(id: String, events: NearbyEvents, e: Exception) {
        AppLog.w("Nearby", "Sending failed: ${e.javaClass.simpleName}")
        // "identity" would blame the other device for this phone's own key.
        val reason = if (e is NearbyException) if (e.reason == "identity") "" else e.reason else "storage"
        outbox.ended(id, outbox.get(id)?.done ?: 0, "", reason.ifEmpty { "storage" })
        if (kept.ticket(id) != null) events.onEnd(NearbyResult(NearbyState.FAILED, reason))
    }

    private fun goOn(entry: OutboxEntry) {
        val device = desk.current(entry.peer) ?: return Unit.also { outbox.ended(entry.tid, entry.done, "", null) }
        val ticket = NearbyTicket()
        val id = kept.add(
            NearbyTransfer(entry.tid, false, entry.peer, device.name, entry.files.map { NearbyFile(it.name, it.size) }, entry.done, peerUser = device.user, tid = entry.tid),
            ticket
        )
        desk.changed()
        thread(name = "nearby-send", isDaemon = true) {
            val events = desk.tracker(id)
            try {
                val now = nearbySources(context, entry.files.map { Uri.parse(it.uri) }, own = true)
                if (now.map { it.second.size to it.second.mtime } != entry.files.map { it.size to it.mtime }) throw NearbyException("changed")
                attempt(entry.tid, device, now.map { it.first }, ticket, events, entry.tid)
            } catch (e: Exception) {
                failed(id, events, e)
            }
        }
    }

    /** So that the link can be opened after a restart. Not every app allows it. */
    private fun keepLink(uri: Uri): Boolean =
        runCatching { context.contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION) }.isSuccess

    /** In either direction. False when it cannot be paused, or is over. */
    fun pause(tid: String): Boolean {
        if (!outbox.pause(tid, BY_ME) && !parts.mark(tid, BY_ME)) return false
        val ticket = kept.ticket(tid)
        if (ticket != null) ticket.cancel() else kept.edit(tid) { it.copy(state = NearbyState.PAUSED, reason = BY_ME) }
        return true
    }

    fun resume(tid: String): Boolean {
        if (!outbox.pause(tid, "") && !parts.mark(tid, "")) return false
        kept.edit(tid) { if (it.finished) it.copy(state = NearbyState.PAUSED, reason = "") else it }
        wake()
        return true
    }

    /** False when there is nothing left to cancel. */
    fun cancel(id: String): Boolean {
        val entry = outbox.get(id)?.takeIf { !it.over }
        if (entry != null) {
            if (outbox.running(id)) outbox.pause(id, "") else outbox.ended(id, entry.done, "", "cancelled")
        } else parts.mark(id, BY_GONE)
        val ticket = kept.ticket(id)
        if (ticket != null) ticket.cancel() else kept.edit(id) { if (it.state == NearbyState.PAUSED) it.copy(state = NearbyState.CANCELLED, reason = "") else it }
        return ticket != null || entry != null
    }

    /** The files of one that failed or was cancelled, anew. Returns what is wrong. */
    fun again(id: String): String? {
        val entry = outbox.get(id)?.takeIf { it.over && it.why != "again" } ?: return "Choose the files again."
        val device = desk.current(entry.peer) ?: return "${entry.peerName} is not nearby."
        return send(device, entry.files.map { Uri.parse(it.uri) }, own = true).also { if (it == null) outbox.remove(id) }
    }
}
