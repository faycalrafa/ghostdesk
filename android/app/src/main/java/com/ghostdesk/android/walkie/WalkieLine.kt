package com.ghostdesk.android.walkie

import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyServices
import java.security.SecureRandom
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

internal const val WALKIE_VOICE = 0x31 // [number][Opus]
private const val VOICE_MAX = 400
private const val VOICE_WAITING = 50 // packets that wait for the clock

/** [code] is the device code of a stranger; only the owner of the channel has it. */
data class WalkieMember(val n: Int, val callsign: String, val you: Boolean, val code: String = "")

/** The channel this phone is in. [floor] is the number of who speaks, 0 for nobody. */
data class WalkieChannel(
    val id: String, val name: String, val owner: Boolean, val joining: Boolean, val members: List<WalkieMember>,
    val floor: Int, val talking: Boolean, val level: Int,
    /** The contact of a live talk from a chat; empty for another channel. */
    val direct: String = "",
    /** The owner is asked before someone joins. */
    val locked: Boolean = false
)

/** The contact behind an id and its devices in reach, or what is wrong. */
class WalkieReach(val contact: String, val devices: List<String>, val problem: String?)

/** What the chat knows for a live talk (K7). Never called with the walkie-talkie's lock held: it takes the chat's. */
interface WalkiePeople {
    /** The contact of a device and its rule; null for an own device. */
    fun talkOf(device: String): Pair<String, ChatTalk>?

    /** The device is on the card of somebody accepted here, or of a friend. */
    fun knows(device: String): Boolean
    fun reach(id: String): WalkieReach
}

/** A channel of another device. [owner] is a callsign. */
data class WalkieFound(
    val device: String, val channel: String, val name: String, val owner: String, val count: Int, val locked: Boolean = false
)

/**
 * [note] says why the last thing did not work: `busy`, `wait`, `unpaired`, `kicked`, `call`, `permission`, `nomic`,
 * or a word of the protocol. [refusals] goes up with every refused talk. [by] is the callsign of who opened the
 * channel last asked to join.
 */
data class WalkieState(
    val on: Boolean = false, val callsign: String = "", val channel: WalkieChannel? = null,
    val found: List<WalkieFound> = emptyList(), val note: String = "", val refusals: Int = 0, val by: String = ""
)

/**
 * One walkie-talkie channel at a time: its members, the floor, the button, coming and going. [WalkieService] adds
 * the protocol and what the owner of this phone does. Everything here is called with the lock held, unless it takes it.
 */
abstract class WalkieLine(
    protected val services: NearbyServices, protected val audio: WalkieAudio, protected val codec: WalkieCodec,
    protected val settings: () -> AppSettings, private val deviceName: () -> String,
    protected val devices: () -> List<NearbyDevice>, protected val clock: () -> Long
) {
    protected enum class Role { IDLE, OWNER, JOINING, MEMBER }

    /** [opus] is the owner's: this member can. */
    protected class Peer(var channel: NearbyChannel?, var callsign: String, var opus: Boolean = false, val code: String = "")

    /** A question ([room] empty) or an invitation that waits; also the tag of its connection. */
    protected class Pending(val device: String, val room: String)

    /** The tag of the connection that joins. */
    protected class Join

    protected var role = Role.IDLE
    protected var id = ""
    protected var channelName = ""
    protected var direct = "" // the contact of a live talk
    protected var locked = false
    protected var by = ""
    protected val kicked = mutableSetOf<String>() // removed by the owner: asked about until the channel ends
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
    protected var replyFromNotification = false
    protected var note = ""
    protected var refusals = 0
    protected var opus = false // the channel's codec: decided by the owner, told to a member
    private var told = false // a member's: the ability the owner last heard
    private val voice = ArrayDeque<ByteArray>() // packets the clock still has to decode

    protected val pending = mutableListOf<Pending>()
    protected var found = emptyList<WalkieFound>()
    protected val queue = ArrayDeque<String>() // still to be asked in this round
    protected val now = MutableStateFlow(snapshot())
    val state: StateFlow<WalkieState> = now.asStateFlow()

    protected fun callsign(): String =
        walkieText(settings().callsign.ifEmpty { deviceName() }, WALKIE_CALLSIGN_MAX).second.ifEmpty { "Lightsout" }

    protected fun members() = peers.mapIndexedNotNull { i, p ->
        p?.takeIf { it.callsign.isNotEmpty() }?.let { WalkieMember(i + 1, it.callsign, i + 1 == me, it.code) }
    }

    protected fun snapshot() = WalkieState(
        settings().walkieOn, callsign(),
        if (role == Role.IDLE) null else WalkieChannel(
            id, channelName, role == Role.OWNER, role == Role.JOINING, members(), floor, button && floor == me,
            if (floor != 0) audio.level() else 0, direct, locked
        ),
        found, note, refusals, by
    )

    protected fun publish() {
        now.value = snapshot()
    }

    protected fun tone(tone: WalkieTone) {
        if (!audio.inCall()) audio.tone(tone)
    }

    /** Starts the clock. */
    protected abstract fun wake()

    /* ---- the codec ---- */

    /** What this device can, in `args` and in "codecs" messages. */
    protected fun codecs(): JsonArray = buildJsonArray { if (codec.available) add(JsonPrimitive("opus")) }

    /** Absent means PCM only. */
    protected fun hasOpus(list: JsonElement?) =
        (list as? JsonArray).orEmpty().any { (it as? JsonPrimitive)?.content == "opus" }

    private fun codecMessage() = message("codec") { put("name", if (opus) "opus" else "pcm") }

    /** The owner: Opus only while everybody has it. Tells all when that changed, and returns whether it did. */
    private fun decideCodec(): Boolean {
        val next = codec.available && peers.all { it?.channel == null || it.opus }
        if (next == opus) return false
        opus = next
        peers.forEach {
            val ch = it?.channel ?: return@forEach
            if (!opus && ch.overBluetooth) ch.close("slow") else ch.send(codecMessage())
        }
        return true
    }

    protected fun syncCodec() {
        if (role == Role.OWNER) decideCodec()
    }

    /** A change of this device's own ability: the owner decides anew, a member says so. */
    protected fun codecTick() {
        syncCodec()
        val to = link ?: return
        if (role != Role.MEMBER || told == codec.available) return
        told = !told
        to.send(message("codecs") { put("list", codecs()) })
    }

    /* ---- sound ---- */

    protected fun isSound(kind: Int, size: Int) =
        if (kind == WALKIE_SOUND) size == PACKET else kind == WALKIE_VOICE && size in 3..2 + VOICE_MAX

    /** The owner: packets go on as they are, but Opus never to a member without it. */
    protected fun relay(from: Int, kind: Int, data: ByteArray) {
        for (i in 1 until peers.size) {
            val peer = peers[i] ?: continue
            if (i + 1 != from && (kind != WALKIE_VOICE || peer.opus) &&
                (kind != WALKIE_SOUND || peer.channel?.overBluetooth != true)) {
                peer.channel?.send(kind, data, true)
            }
        }
    }

    protected fun play(kind: Int, data: ByteArray) {
        if (audio.inCall()) return
        if (kind == WALKIE_VOICE) {
            if (voice.size == VOICE_WAITING) voice.removeFirst()
            voice.addLast(data)
            return
        }
        val block = ShortArray(WALKIE_FRAMES) {
            ((data[2 + 2 * it].toInt() and 0xFF) or (data[3 + 2 * it].toInt() shl 8)).toShort()
        }
        audio.hear(number(data), block, clock())
    }

    private fun number(data: ByteArray) = (data[0].toInt() and 0xFF shl 8) or (data[1].toInt() and 0xFF)

    /** On the clock's thread. What cannot be decoded is dropped: the jitter buffer fills the gap. */
    protected fun decodeVoice() {
        fun hear(blocks: List<Pair<Int, ShortArray>>) = blocks.forEach { (seq, block) -> audio.hear(seq, block, clock()) }
        while (true) {
            val data = voice.removeFirstOrNull() ?: break
            hear(codec.decode(number(data), data.copyOfRange(2, data.size)))
        }
        hear(codec.decode(0, ByteArray(0))) // what was not ready the last time
    }

    private fun sendSound(kind: Int, seq: Int, sound: ByteArray) {
        val data = ByteArray(2 + sound.size)
        data[0] = (seq shr 8).toByte()
        data[1] = seq.toByte()
        sound.copyInto(data, 2)
        if (role == Role.OWNER) {
            if (room.sound(1, clock())) relay(1, kind, data)
        } else if (kind != WALKIE_SOUND || link?.overBluetooth != true) {
            link?.send(kind, data, true)
        }
    }

    /** What was recorded goes out only while the floor is ours. */
    protected fun sendRecorded() {
        while (true) {
            val block = audio.captured() ?: return
            if (!button || me == 0 || floor != me) continue
            val number = seq
            seq = seq + 1 and 0xFFFF
            if (opus && codec.available) {
                val made = codec.encode(number, block)
                if (codec.available) {
                    made.forEach { (n, sound) -> if (sound.size in 1..VOICE_MAX) sendSound(WALKIE_VOICE, n, sound) }
                    continue
                }
            }
            val pcm = ByteArray(2 * WALKIE_FRAMES) { (block[it / 2].toInt() shr 8 * (it % 2)).toByte() }
            sendSound(WALKIE_SOUND, number, pcm) // also a block that did not encode
        }
    }

    /* ---- the floor and the button ---- */

    protected fun closeMic() {
        button = false
        replyFromNotification = false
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
        if (n != 0) {
            voice.clear()
            codec.fresh()
        }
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

    protected fun talkOn(fromNotification: Boolean = false): String? {
        if (role != Role.OWNER && !(role == Role.MEMBER && me != 0)) return "Not in a channel."
        if (button) return null
        note = ""
        if (!onScreen && !fromNotification) return "Open Lightsout to talk."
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
        replyFromNotification = fromNotification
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
        direct = ""
        if (role != Role.JOINING) by = "" // a refusal still says who refused
        locked = false
        kicked.clear()
        role = Role.IDLE
        me = 0
        floor = 0
        opus = false
        voice.clear()
        codec.close()
        note = why
        audio.listen(false)
    }

    /** Opens a channel of our own. */
    protected fun own(name: String) {
        end("")
        by = ""
        val bytes = ByteArray(8).also(SecureRandom()::nextBytes)
        id = bytes.joinToString("") { "%02x".format(it.toInt() and 0xFF) }
        channelName = name
        room = WalkieRoom()
        me = room.join()
        peers[0] = Peer(null, callsign())
        enter(Role.OWNER)
    }

    /** A live talk ends when the other one left, or when nobody is left who could still come. */
    protected fun directOver(why: String) {
        if (role != Role.OWNER || direct.isEmpty() || room.count > 1 || pending.any { it.room == id }) return
        end(why)
    }

    protected fun enter(next: Role) {
        role = next
        told = codec.available
        opus = next == Role.OWNER && told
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
    protected fun take(channel: NearbyChannel, callsign: String, fallback: String, opus: Boolean, code: String): Boolean {
        val n = room.join()
        if (n == 0) return false
        val shown = callsign.ifEmpty { walkieText(fallback, WALKIE_CALLSIGN_MAX).second.ifEmpty { "?" } }
        peers[n - 1] = Peer(channel, shown, opus, code)
        tellMembers()
        if (!decideCodec()) channel.send(codecMessage()) // the new one hears it in any case
        if (floor != 0) channel.send(message("floor") { put("n", floor) })
        if (locked) channel.send(message("lock") { put("on", true) }) // one who was invited has not heard of it
        return true
    }

    protected fun drop(n: Int) {
        peers[n - 1] = null
        room.leave(n)
        tellMembers()
        syncCodec()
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
            put("codecs", codecs())
            if (direct.isNotEmpty()) put("direct", true)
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
        directOver(why)
        publish()
    }

    @Synchronized
    protected fun joinFailed(entry: Join, why: String) {
        if (joining !== entry) return
        end(why)
        publish()
    }
}
