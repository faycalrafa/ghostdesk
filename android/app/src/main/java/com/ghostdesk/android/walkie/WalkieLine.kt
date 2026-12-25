package com.ghostdesk.android.walkie

import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyServices
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

data class WalkieMember(val n: Int, val callsign: String, val you: Boolean)

/** The channel this phone is in. [floor] is the number of who speaks, 0 for nobody. */
data class WalkieChannel(
    val id: String, val name: String, val owner: Boolean, val joining: Boolean, val members: List<WalkieMember>,
    val floor: Int, val talking: Boolean, val level: Int
)

/** A channel of another device. [owner] is a callsign. */
data class WalkieFound(val device: String, val channel: String, val name: String, val owner: String, val count: Int)

/**
 * [note] says why the last thing did not work: `busy`, `wait`, `unpaired`, `kicked`, `call`, `permission`, `nomic`,
 * or a word of the protocol. [refusals] goes up with every refused talk.
 */
data class WalkieState(
    val on: Boolean = false, val callsign: String = "", val channel: WalkieChannel? = null,
    val found: List<WalkieFound> = emptyList(), val note: String = "", val refusals: Int = 0
)

/**
 * One walkie-talkie channel at a time: its members, the floor, the button, coming and going. [WalkieService] adds
 * the protocol and what the owner of this phone does. Everything here is called with the lock held, unless it takes it.
 */
abstract class WalkieLine(
    protected val services: NearbyServices, protected val audio: WalkieAudio,
    protected val settings: () -> AppSettings, private val deviceName: () -> String,
    protected val devices: () -> List<NearbyDevice>, protected val clock: () -> Long
) {
    protected enum class Role { IDLE, OWNER, JOINING, MEMBER }

    protected class Peer(var channel: NearbyChannel?, var callsign: String)

    /** A question ([room] empty) or an invitation that waits; also the tag of its connection. */
    protected class Pending(val device: String, val room: String)

    /** The tag of the connection that joins. */
    protected class Join

    protected var role = Role.IDLE
    protected var id = ""
    protected var channelName = ""
    protected var room = WalkieRoom() // the owner's
    protected val peers = arrayOfNulls<Peer>(WALKIE_MEMBERS_MAX) // by number: at [n - 1]
    protected var link: NearbyChannel? = null // a member's channel to the owner
    protected var joining: Join? = null
    protected var me = 0
    protected var floor = 0
    protected var button = false
    protected var heldSince = 0L
    protected var seq = 0
    protected var onScreen = false
    protected var note = ""
    protected var refusals = 0

    protected val pending = mutableListOf<Pending>()
    protected var found = emptyList<WalkieFound>()
    protected val queue = ArrayDeque<String>() // still to be asked in this round
    protected val now = MutableStateFlow(snapshot())
    val state: StateFlow<WalkieState> = now.asStateFlow()

    protected fun callsign(): String =
        walkieText(settings().callsign.ifEmpty { deviceName() }, WALKIE_CALLSIGN_MAX).second.ifEmpty { "GhostDesk" }

    protected fun members() = peers.mapIndexedNotNull { i, p ->
        p?.takeIf { it.callsign.isNotEmpty() }?.let { WalkieMember(i + 1, it.callsign, i + 1 == me) }
    }

    protected fun snapshot() = WalkieState(
        settings().walkieOn, callsign(),
        if (role == Role.IDLE) null else WalkieChannel(
            id, channelName, role == Role.OWNER, role == Role.JOINING, members(), floor, button && floor == me,
            if (floor != 0) audio.level() else 0
        ),
        found, note, refusals
    )

    protected fun publish() {
        now.value = snapshot()
    }

    protected fun tone(tone: WalkieTone) {
        if (!audio.inCall()) audio.tone(tone)
    }

    /** Starts the clock. */
    protected abstract fun wake()

    /* ---- the floor and the button ---- */

    protected fun closeMic() {
        button = false
        audio.record(false)
    }

    protected fun moveFloor(n: Int) {
        val old = floor
        if (n == old) return
        floor = n
        audio.focus(n != 0 && !audio.inCall())
        if (old != 0 && old == me) closeMic() // ended by the owner, or by us
        if (old != 0 && n == 0) tone(WalkieTone.OVER)
        if (n != 0 && n != me) audio.fresh()
        if (n != 0 && n == me && button) tone(WalkieTone.GO)
    }

    /** The owner: tells everybody when the floor changed. */
    protected fun syncFloor(): Boolean {
        if (role != Role.OWNER || room.floor == floor) return false
        peers.forEach { it?.channel?.send(message("floor") { put("n", room.floor) }) }
        moveFloor(room.floor)
        return true
    }

    protected fun refused(why: String) {
        closeMic()
        note = why
        refusals++
        tone(WalkieTone.REFUSED)
    }

    protected fun talkOff() {
        if (!button) return
        closeMic()
        if (role == Role.OWNER) {
            room.release(1, clock())
            syncFloor()
        } else {
            link?.send(message("talk") { put("on", false) })
        }
    }

    protected fun talkOn(): String? {
        if (role != Role.OWNER && !(role == Role.MEMBER && me != 0)) return "Not in a channel."
        if (button) return null
        note = ""
        if (!onScreen) return "Open GhostDesk to talk."
        if (audio.inCall()) return "Not during a call.".also { refused("call") }
        when (audio.mic()) {
            WalkieMic.ASK -> return "The microphone is not allowed. You can only listen.".also { refused("permission") }
            WalkieMic.NONE -> return "No microphone is available.".also { refused("nomic") }
            WalkieMic.READY -> Unit
        }
        if (role == Role.OWNER) {
            when (room.askFloor(1, clock())) {
                WalkieFloor.GRANTED -> Unit
                WalkieFloor.BUSY -> return "Somebody else is speaking.".also { refused("busy") }
                else -> return "Wait a moment.".also { refused("wait") }
            }
        }
        if (!audio.record(true)) {
            room.release(1, clock())
            return "No microphone is available.".also { refused("nomic") }
        }
        button = true
        heldSince = clock()
        if (role == Role.OWNER) {
            if (floor == me) tone(WalkieTone.GO)
            syncFloor()
        } else {
            link?.send(message("talk") { put("on", true) })
        }
        return null
    }

    /* ---- coming and going ---- */

    protected fun end(why: String) {
        closeMic()
        peers.forEach { it?.channel?.close("ended") }
        peers.fill(null)
        link?.close("ended")
        link = null
        joining = null
        id = ""
        channelName = ""
        role = Role.IDLE
        me = 0
        floor = 0
        note = why
        audio.listen(false)
    }

    protected fun enter(next: Role) {
        role = next
        audio.listen(true)
        wake()
    }

    protected fun tellMembers() {
        for (i in 1 until peers.size) {
            val channel = peers[i]?.channel ?: continue
            val list: JsonArray = buildJsonArray {
                peers.forEachIndexed { at, p ->
                    if (p != null) add(buildJsonObject { put("n", at + 1); put("callsign", p.callsign); put("you", at == i) })
                }
            }
            channel.send(message("members") { put("list", list) })
        }
    }

    /** The owner takes a member in. Returns false when the channel is full. */
    protected fun take(channel: NearbyChannel, callsign: String, fallback: String): Boolean {
        val n = room.join()
        if (n == 0) return false
        val shown = callsign.ifEmpty { walkieText(fallback, WALKIE_CALLSIGN_MAX).second.ifEmpty { "?" } }
        peers[n - 1] = Peer(channel, shown)
        tellMembers()
        if (floor != 0) channel.send(message("floor") { put("n", floor) })
        return true
    }

    protected fun drop(n: Int) {
        peers[n - 1] = null
        room.leave(n)
        tellMembers()
        syncFloor()
    }

    protected fun numberOf(channel: NearbyChannel) = peers.indexOfFirst { it?.channel === channel } + 1

    /** The owner calls a device. Returns what is wrong, or null. */
    protected fun call(device: String): String? {
        val waiting = pending.filter { it.room == id }
        if (waiting.any { it.device == device } || peers.any { it?.channel?.peer == device }) return null
        if (room.count >= WALKIE_MEMBERS_MAX) return "The channel is full."
        if (waiting.size >= INVITES_MAX || pending.size >= PENDING_MAX) return "Wait for the other invitations."
        val target = devices().find { it.id == device } ?: return "That device cannot be reached."
        val args = buildJsonObject {
            put("op", "invite"); put("channel", id); put("name", channelName); put("callsign", callsign())
        }
        return ask(target, args, Pending(device, id))
    }

    protected fun ask(target: NearbyDevice, args: JsonObject, entry: Pending): String? {
        pending.add(entry)
        val problem = services.open(target, WALKIE_SERVICE, args, entry) { channel, why ->
            if (channel == null) failed(entry, why)
        }
        if (problem != null) pending.remove(entry)
        return problem
    }

    @Synchronized
    protected fun failed(entry: Pending, why: String) {
        if (!pending.remove(entry)) return
        if (entry.room.isEmpty()) found = found.filterNot { it.device == entry.device }
        else note = why
        publish()
    }

    @Synchronized
    protected fun joinFailed(entry: Join, why: String) {
        if (joining !== entry) return
        end(why)
        publish()
    }
}
