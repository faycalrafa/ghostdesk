package com.ghostdesk.android.screen

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.nearbyClock
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/** Bytes that may wait before the sender waits too. */
private const val AHEAD = 1 shl 20

/** The last part is small: a closing channel leaves little time for it. */
private const val TAIL = 16 shl 10
private const val WAIT_MS = 20L
private const val TAKE_MS = 5_000L

/** How long the owner has to leave GhostDesk after they allowed a friend. */
internal const val SCREEN_LEAVE_MS = 10_000L

/** A picture of the screen of [device], from the request to the last byte. */
data class ScreenShot(val device: String, val phase: ScreenPhase)

sealed interface ScreenPhase {
    data object Asking : ScreenPhase

    /** [bytes] is 0 until the other device told how many there are. */
    data class Loading(val done: Int, val bytes: Int) : ScreenPhase
    class Ready(val picture: ScreenPicture) : ScreenPhase

    /** [why] is a reason of the protocol. */
    data class Failed(val why: String) : ScreenPhase
}

/**
 * The service `screen` (C10), both ways, as gd_screen.c: one picture of this screen for a device of the owner, or for a
 * friend whom the owner allowed it this time; and one picture of another device's screen.
 */
class ScreenService(
    private val source: ScreenSource, private val paired: (String) -> Boolean, private val friend: (String) -> NearbyFriend?,
    private val find: (String) -> NearbyDevice?,
    /** As `NearbyServices.open`, with the tag for the channel. */
    private val open: (NearbyDevice, Any, NearbyTicket, (NearbyChannel?, String) -> Unit) -> String?,
    /** After each picture of which anything was sent: the device and its name. */
    private val looked: (String, String) -> Unit,
    private val clock: () -> Long = ::nearbyClock, private val totalMs: Long = SCREEN_MS, private val leaveMs: Long = SCREEN_LEAVE_MS
) : NearbyServiceHandler {
    override val name = SCREEN_SERVICE
    override val requiresFast = true

    /** A picture of this screen on its way to somebody. */
    private class Job(val channel: NearbyChannel, val relation: NearbyRelation, val name: String, val until: Long)

    /** A request of this device. Guarded by [lock], as what follows. */
    private class Want(val device: String) {
        val ticket = NearbyTicket()
        var channel: NearbyChannel? = null
        var header: ScreenHeader? = null
        var png = ByteArray(0)
        var done = 0
        val whole: Boolean get() = header != null && done == png.size
    }

    private val lock = Any()
    private var job: Job? = null
    private var want: Want? = null

    private val timer = ScheduledThreadPoolExecutor(1) { Thread(it, "nearby-screen-clock").apply { isDaemon = true } }.apply {
        removeOnCancelPolicy = true
        setKeepAliveTime(10, TimeUnit.SECONDS)
        allowCoreThreadTimeOut(true)
    }

    private val now = MutableStateFlow<ScreenShot?>(null)
    val state: StateFlow<ScreenShot?> = now.asStateFlow()

    /* ---- this screen ---- */

    private fun knows(id: String, relation: NearbyRelation) = when (relation) {
        NearbyRelation.OWN -> paired(id)
        NearbyRelation.FRIEND -> paired(id) || friend(id) != null
        NearbyRelation.STRANGER -> false
    }

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        if (!knows(ask.id, ask.relation)) return NearbyVerdict.TurnAway("unpaired")
        source.problem()?.let { return NearbyVerdict.TurnAway(it) }
        if (synchronized(lock) { job != null }) return NearbyVerdict.TurnAway("full")
        return if (ask.relation == NearbyRelation.OWN) NearbyVerdict.LetIn() else NearbyVerdict.AskOwner
    }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        if (!channel.incoming) return opened(channel)
        // Checked again: the owner may have changed their mind since [judge].
        val why = synchronized(lock) {
            when {
                !knows(ask.id, ask.relation) -> "unpaired"
                channel.overBluetooth -> "slow"
                job != null -> "full"
                else -> {
                    // A friend is shown under the name it was accepted with, not the one it says now.
                    val name = friend(ask.id)?.name?.takeIf { ask.relation == NearbyRelation.FRIEND && it.isNotEmpty() } ?: ask.name
                    val next = Job(channel, ask.relation, name, clock() + totalMs)
                    job = next
                    thread(name = "nearby-screen", isDaemon = true) { serve(next) }
                    null
                }
            }
        }
        if (why != null) channel.close(why)
    }

    private fun Job.alive() = channel.open.value && clock() < until

    private fun serve(job: Job) {
        var shown = false
        var why = "unavailable"
        try {
            val (picture, problem) = take(job)
            why = problem
            if (picture != null) try {
                why = if (send(job, picture) { shown = true }) "ended" else "timeout"
            } finally {
                picture.wipe()
            }
        } catch (e: Throwable) { // no memory, too
            AppLog.w("Nearby", "A picture of the screen failed: ${e.javaClass.simpleName}")
        } finally {
            // Before the asker hears of the end and may ask again.
            synchronized(lock) { this.job = null }
            job.channel.close(why) // without effect when it ended before
            if (shown) looked(job.channel.peer, job.name)
        }
    }

    /** The picture, or why there is none. A friend's waits a little for the owner to leave GhostDesk. */
    private fun take(job: Job): Pair<ScreenPicture?, String> {
        val own = job.relation == NearbyRelation.OWN
        val leave = minOf(job.until, clock() + leaveMs)
        while (job.alive()) {
            if (!knows(job.channel.peer, job.relation)) return null to "unpaired"
            source.problem()?.let { return null to it }
            if (!own && source.guarded()) {
                if (clock() >= leave) return null to "unavailable"
                Thread.sleep(WAIT_MS * 10)
                continue
            }
            val picture = source.take(minOf(TAKE_MS, maxOf(1, job.until - clock()))) ?: return null to "unavailable"
            if (!ScreenHeader(picture.width, picture.height, picture.png.size).ok) {
                picture.wipe()
                return null to "unavailable"
            }
            // Something else may have come up while it was taken.
            if (source.problem() == null && (own || !source.guarded())) return picture to ""
            picture.wipe()
        }
        return null to "timeout"
    }

    /** False when it did not all go out in time. [began] once something of the screen may have been seen. */
    private fun send(job: Job, picture: ScreenPicture, began: () -> Unit): Boolean {
        val png = picture.png
        if (!job.channel.send(ScreenHeader(picture.width, picture.height, png.size).message())) return false
        var at = 0
        while (at < png.size) {
            val left = png.size - at
            val part = if (left <= TAIL) left else minOf(left - TAIL, SCREEN_PART_MAX)
            // Only while there is room: a channel ends when its queue is full.
            if (!drained(job, AHEAD) || !job.channel.send(SCREEN_PART, png.copyOfRange(at, at + part))) return false
            began()
            at += part
        }
        return drained(job, 0)
    }

    private fun drained(job: Job, most: Int): Boolean {
        while (job.alive()) {
            if (job.channel.backlog <= most) return true
            Thread.sleep(WAIT_MS)
        }
        return false
    }

    /* ---- another screen ---- */

    /** Asks [id] for a picture; [state] tells how it goes. What was asked before ends. */
    fun ask(id: String) {
        clear()
        val next = Want(id)
        synchronized(lock) {
            want = next
            now.value = ScreenShot(id, ScreenPhase.Asking)
        }
        val device = find(id) ?: return failed(next, "offline")
        val problem = open(device, next, next.ticket) { channel, why -> if (channel == null) failed(next, why) }
        if (problem != null) failed(next, "limit")
    }

    /** Ends what is on its way, and forgets the picture. */
    fun clear() = synchronized(lock) {
        val old = want
        want = null
        now.value = null
        old?.ticket?.cancel()
        old?.channel?.close("ended")
        Unit
    }

    private fun failed(which: Want, why: String) = synchronized(lock) {
        if (want !== which) return
        want = null
        which.png = ByteArray(0)
        now.value = ScreenShot(which.device, ScreenPhase.Failed(why))
        which.channel?.close(why)
        Unit
    }

    private fun opened(channel: NearbyChannel): Unit = synchronized(lock) {
        val mine = want
        if (mine == null || channel.tag !== mine) return channel.close("ended") // given up meanwhile
        mine.channel = channel
        now.value = ScreenShot(mine.device, ScreenPhase.Loading(0, 0))
        timer.schedule({ late(mine) }, totalMs, TimeUnit.MILLISECONDS)
    }

    private fun late(which: Want) = synchronized(lock) {
        // All here, but the other side does not say so: the end of the channel makes it ready.
        if (which.whole) which.channel?.close("ended") else failed(which, "timeout")
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray): Unit = synchronized(lock) {
        val mine = want
        if (channel.incoming || mine == null || mine.channel !== channel) return // who asks has nothing to say
        val ok = when (kind) {
            NearbyPacket.JSON -> ScreenHeader.fields(data)?.takeIf(ScreenHeader::isOne)?.let { header(mine, it) } ?: true
            SCREEN_PART -> part(mine, data)
            else -> true
        }
        if (!ok) failed(mine, "invalid")
        else mine.header?.let { now.value = ScreenShot(mine.device, ScreenPhase.Loading(mine.done, it.bytes)) }
    }

    /** Once only. */
    private fun header(mine: Want, fields: kotlinx.serialization.json.JsonObject): Boolean {
        val header = ScreenHeader.of(fields)?.takeIf { mine.header == null } ?: return false
        mine.png = ByteArray(header.bytes)
        mine.header = header
        return true
    }

    private fun part(mine: Want, data: ByteArray): Boolean {
        val header = mine.header ?: return false
        if (data.isEmpty() || data.size > mine.png.size - mine.done) return false
        data.copyInto(mine.png, mine.done)
        mine.done += data.size
        return !mine.whole || pngSize(mine.png) == header.width to header.height
    }

    /** Only now is a whole picture ready: until the end, more data would have made it a wrong one. */
    override fun onClose(channel: NearbyChannel, reason: String): Unit = synchronized(lock) {
        val mine = want
        if (channel.incoming || mine == null || mine.channel !== channel) return
        val header = mine.header
        if (header == null || !mine.whole) return failed(mine, if (reason == "ended") "invalid" else reason)
        want = null
        now.value = ScreenShot(mine.device, ScreenPhase.Ready(ScreenPicture(mine.png, header.width, header.height)))
    }
}
