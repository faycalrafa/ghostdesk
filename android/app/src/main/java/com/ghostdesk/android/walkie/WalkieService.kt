package com.ghostdesk.android.walkie

import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/**
 * The service `walkie`, as gd_walkie.c: push-to-talk channels between devices, one at a time. The microphone is
 * open only while the talk button is held and the app is on screen. Every function is safe from any thread.
 */
class WalkieService(
    services: NearbyServices, audio: WalkieAudio, codec: WalkieCodec,
    settings: () -> AppSettings, private val update: ((AppSettings) -> AppSettings) -> Unit,
    deviceName: () -> String, devices: () -> List<NearbyDevice>,
    /** Paired or a friend: who may see and be called. */
    private val known: (String) -> Boolean,
    clock: () -> Long = { System.nanoTime() / 1_000_000 },
    /** For a live talk from a chat; without it an invitation to one is an ordinary one. */
    private val people: WalkiePeople? = null
) : WalkieLine(services, audio, codec, settings, deviceName, devices, clock), NearbyServiceHandler {
    override val name = WALKIE_SERVICE

    private val timer = ScheduledThreadPoolExecutor(1) { Thread(it, "walkie").apply { isDaemon = true } }.apply {
        setKeepAliveTime(10, TimeUnit.SECONDS)
        allowCoreThreadTimeOut(true)
        removeOnCancelPolicy = true
    }
    private var ticking: ScheduledFuture<*>? = null
    private var tickAt = 0L // microseconds
    private var lookUntil = 0L
    private var nextLook = 0L
    private var levelAt = 0L

    /* ---- the service ---- */

    /** Who calls from a chat, and that contact's rule; null for every other request. Without the lock. */
    private fun caller(ask: NearbyServiceAsk): Pair<String, ChatTalk>? =
        if (ask.args.string("op") == "invite" && ask.args.flag("direct") == true) people?.talkOf(ask.id) else null

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        val caller = caller(ask)
        // Any device of a known person may ask for a live talk (K7), not only the one that is a friend.
        val stranger = ask.relation == NearbyRelation.STRANGER && !(caller != null && people?.knows(ask.id) == true)
        return synchronized(this) { judge(ask, caller?.second, stranger) }
    }

    /** [talk]: the rule of a contact who calls from a chat. It answers for itself, the switch does not matter. */
    private fun judge(ask: NearbyServiceAsk, talk: ChatTalk?, stranger: Boolean): NearbyVerdict {
        val op = ask.args.string("op")
        return when {
            stranger -> NearbyVerdict.TurnAway("unpaired")
            if (talk != null) talk == ChatTalk.OFF else !settings().walkieOn -> NearbyVerdict.TurnAway("off")
            talk != null && role != Role.IDLE -> NearbyVerdict.TurnAway("busy")
            op == "status" -> NearbyVerdict.LetIn(buildJsonObject {
                put("callsign", callsign())
                put("channels", buildJsonArray {
                    if (role == Role.OWNER && direct.isEmpty()) add(buildJsonObject {
                        put("id", id); put("name", channelName); put("owner", callsign()); put("count", room.count)
                    })
                })
            })
            op == "join" -> when {
                role != Role.OWNER || direct.isNotEmpty() || ask.args.string("channel") != id -> NearbyVerdict.TurnAway("ended")
                room.count >= WALKIE_MEMBERS_MAX -> NearbyVerdict.TurnAway("full")
                ask.overBluetooth && (!opus || !codec.available || !hasOpus(ask.args["codecs"])) ->
                    NearbyVerdict.TurnAway("slow")
                else -> NearbyVerdict.LetIn(buildJsonObject {
                    put("callsign", callsign()); put("name", channelName); put("codecs", codecs())
                })
            }
            op == "invite" ->
                if (ask.overBluetooth && (!codec.available || !hasOpus(ask.args["codecs"]))) NearbyVerdict.TurnAway("slow")
                else if (talk == ChatTalk.ON) NearbyVerdict.LetIn(answerArgs(ask))
                else NearbyVerdict.AskOwner
            else -> NearbyVerdict.TurnAway("invalid")
        }
    }

    override fun answerArgs(ask: NearbyServiceAsk): JsonObject =
        buildJsonObject { put("callsign", callsign()); put("codecs", codecs()) }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        val contact = if (channel.incoming) caller(ask)?.first.orEmpty() else ""
        synchronized(this) {
            val why = if (channel.incoming) admit(channel, ask, contact) else accepted(channel, ask)
            if (why != null) channel.close(why)
            publish()
        }
    }

    /** A device that asked here, for a live talk with [contact]. Returns why the channel ends at once, or null. */
    private fun admit(channel: NearbyChannel, ask: NearbyServiceAsk, contact: String): String? {
        val op = ask.args.string("op")
        val asked = ask.args.string("channel").orEmpty()
        val callsign = ask.args.text("callsign", WALKIE_CALLSIGN_MAX)
        if (op == "status") return "ended"
        if (!settings().walkieOn && contact.isEmpty()) return "off"
        if (op == "join") {
            if (role != Role.OWNER || direct.isNotEmpty() || asked != id) return "ended"
            val hasOpus = hasOpus(ask.args["codecs"])
            if (channel.overBluetooth && (!opus || !codec.available || !hasOpus)) return "slow"
            return if (take(channel, callsign, ask.name, hasOpus)) null else "full"
        }
        if (channel.overBluetooth && (!codec.available || !hasOpus(ask.args["codecs"]))) return "slow"
        val next = ask.args.text("name", WALKIE_NAME_MAX)
        if (!roomId(asked) || next.isEmpty()) return "invalid"
        if (contact.isNotEmpty() && role != Role.IDLE) return "busy"
        end("")
        direct = contact
        link = channel
        id = asked
        channelName = next
        enter(Role.MEMBER)
        return null
    }

    /** A channel asked for here was accepted. */
    private fun accepted(channel: NearbyChannel, ask: NearbyServiceAsk): String? {
        val tag = channel.tag
        if (tag is Join) {
            if (joining !== tag) return "ended"
            if (channel.overBluetooth && (!codec.available || !hasOpus(ask.accepted["codecs"]))) return "slow"
            joining = null
            link = channel
            role = Role.MEMBER
            ask.accepted.text("name", WALKIE_NAME_MAX).let { if (it.isNotEmpty()) channelName = it }
            return null
        }
        val entry = tag as? Pending ?: return "ended"
        if (!pending.remove(entry)) return "ended"
        if (entry.room.isEmpty()) {
            if (settings().walkieOn) keep(entry.device, ask.accepted)
            return "ended"
        }
        if (role != Role.OWNER || entry.room != id) return "ended"
        val callsign = ask.accepted.text("callsign", WALKIE_CALLSIGN_MAX)
        val hasOpus = hasOpus(ask.accepted["codecs"])
        if (channel.overBluetooth && (!opus || !codec.available || !hasOpus)) return "slow"
        if (direct.isNotEmpty() && room.count > 1) return "ended" // another device was first
        if (!take(channel, callsign, ask.name, hasOpus)) return "full"
        if (direct.isNotEmpty()) pending.removeAll { it.room == id } // the other invitations end
        return null
    }

    private fun keep(device: String, args: JsonObject) {
        val owner = args.text("callsign", WALKIE_CALLSIGN_MAX)
        val others = found.filterNot { it.device == device }
        val new = (args["channels"] as? JsonArray).orEmpty().take(4).mapNotNull { it as? JsonObject }.mapNotNull {
            val channel = it.string("id").orEmpty()
            val shown = it.text("name", WALKIE_NAME_MAX)
            val count = it.number("count") ?: 0
            if (!roomId(channel) || shown.isEmpty() || count !in 1..WALKIE_MEMBERS_MAX) null
            else WalkieFound(device, channel, shown, owner, count.toInt())
        }
        found = (others + new).take(FOUND_MAX)
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (kind != WALKIE_SOUND && kind != WALKIE_VOICE && kind != NearbyPacket.JSON) return
        val root = if (kind == NearbyPacket.JSON) {
            runCatching { Json.parseToJsonElement(String(data)) as JsonObject }.getOrNull() ?: return
        } else null
        synchronized(this) {
            val n = if (role == Role.OWNER) numberOf(channel) else 0
            val changed = when {
                n != 0 -> fromMember(n, channel, kind, data, root)
                channel === link -> fromOwner(kind, data, root)
                else -> false
            }
            if (changed) publish()
        }
    }

    /** The owner, from member [n]; [root] is null for sound. Returns whether the state changed. */
    private fun fromMember(n: Int, channel: NearbyChannel, kind: Int, data: ByteArray, root: JsonObject?): Boolean {
        if (root == null) {
            if (kind == WALKIE_SOUND && channel.overBluetooth) return false
            if (isSound(kind, data.size) && room.sound(n, clock())) {
                relay(n, kind, data)
                play(kind, data)
            }
            return syncFloor()
        }
        when (root.string("t")) {
            "talk" -> {
                val on = root.flag("on") ?: return false
                if (!on) room.release(n, clock())
                else when (room.askFloor(n, clock())) {
                    WalkieFloor.BUSY -> channel.send(message("denied") { put("why", "busy") })
                    WalkieFloor.WAIT -> channel.send(message("denied") { put("why", "wait") })
                    else -> Unit
                }
                return syncFloor()
            }
            "codecs" -> {
                val hasOpus = hasOpus(root["list"] as? JsonArray ?: return false)
                if (!hasOpus && channel.overBluetooth) {
                    channel.close("slow")
                    return false
                }
                peers[n - 1]?.opus = hasOpus
                syncCodec()
            }
            "invite" -> if (direct.isEmpty()) {
                val device = root.string("device").orEmpty()
                if (device.length == 32 && known(device)) call(device)
                else channel.send(message("denied") { put("why", "unpaired") })
            }
        }
        return false
    }

    /** A member, from the owner; [root] is null for sound. */
    private fun fromOwner(kind: Int, data: ByteArray, root: JsonObject?): Boolean {
        if (root == null) {
            if (kind == WALKIE_SOUND && link?.overBluetooth == true) return false
            if (isSound(kind, data.size) && floor != 0 && floor != me) play(kind, data)
            return false
        }
        when (root.string("t")) {
            "members" -> {
                peers.fill(null)
                me = 0
                (root["list"] as? JsonArray).orEmpty().take(WALKIE_MEMBERS_MAX).forEach {
                    val m = it as? JsonObject ?: return@forEach
                    val n = (m.number("n") ?: 0).toInt()
                    if (n !in 1..WALKIE_MEMBERS_MAX) return@forEach
                    peers[n - 1] = Peer(null, m.text("callsign", WALKIE_CALLSIGN_MAX))
                    if (m.flag("you") == true) me = n
                }
            }
            "codec" -> {
                opus = root.string("name") == "opus"
                if (!opus && link?.overBluetooth == true) {
                    end("slow")
                    return true
                }
                return false
            }
            "floor" -> moveFloor(root.number("n")?.takeIf { it in 0..WALKIE_MEMBERS_MAX }?.toInt() ?: return false)
            "denied" -> when (val why = root.string("why")) {
                "busy", "wait" -> refused(why)
                "unpaired" -> note = why
                else -> return false
            }
            "kicked" -> end("kicked")
            else -> return false
        }
        return true
    }

    @Synchronized
    override fun onClose(channel: NearbyChannel, reason: String) {
        val tag = channel.tag
        val n = if (role == Role.OWNER) numberOf(channel) else 0
        if (n != 0) drop(n)
        else if (channel === link || tag != null && tag === joining) end(reason)
        if (tag is Pending) pending.remove(tag)
        directOver(reason)
        publish()
    }

    /* ---- the clock ---- */

    override fun wake() {
        if (ticking != null) return
        tickAt = System.nanoTime() / 1000
        plan()
    }

    private fun plan() {
        tickAt = walkieNextTick(tickAt, System.nanoTime() / 1000)
        ticking = timer.schedule(::tick, tickAt * 1000 - System.nanoTime(), TimeUnit.NANOSECONDS)
    }

    @Synchronized
    private fun tick() {
        try {
            val time = clock()
            if (role == Role.IDLE && time >= lookUntil) {
                queue.clear()
                ticking = null
                return
            }
            var changed = time < lookUntil && look(time)
            val call = audio.inCall()
            if (button && (call || time - heldSince >= WALKIE_TALK_MS)) {
                // Whatever the owner says, the microphone does not stay open longer than a talk.
                talkOff()
                if (call) note = "call"
                changed = true
            }
            codecTick()
            sendRecorded()
            if (role == Role.OWNER) {
                room.tick(time)
                changed = syncFloor() || changed
            }
            decodeVoice()
            if (call) audio.focus(false) else audio.play(time)
            if (floor != 0 && time - levelAt >= LEVEL_MS) {
                levelAt = time
                changed = true
            }
            if (changed) publish()
        } catch (e: Exception) { // without a clock the microphone must not stay open
            closeMic()
            AppLog.e("Walkie", "A step failed: ${e.javaClass.simpleName}")
        } finally {
            if (ticking != null) plan() // unless the service went idle
        }
    }

    /** Asks the known devices for their channels, a few at a time. Returns whether what was found changed. */
    private fun look(time: Long): Boolean {
        var changed = false
        if (time >= nextLook) {
            queue.clear()
            devices().filter { known(it.id) }.forEach { queue.add(it.id) }
            val left = found.filter { it.device in queue }
            changed = left.size != found.size
            found = left
            nextLook = time + SCAN_MS
        }
        var asking = pending.count { it.room.isEmpty() }
        while (asking < SCANS_MAX && pending.size < PENDING_MAX) {
            val device = queue.removeLastOrNull() ?: break
            val target = devices().find { it.id == device } ?: continue
            if (ask(target, buildJsonObject { put("op", "status") }, Pending(device, "")) == null) asking++
        }
        return changed
    }

    /* ---- the owner of this phone ---- */

    /** Whether the microphone can be used; the screen asks for the permission at the first press. */
    fun mic(): WalkieMic = audio.mic()

    @Synchronized
    fun setOn(on: Boolean) {
        update { it.copy(walkieOn = on) }
        if (!on) {
            end("")
            found = emptyList()
            queue.clear()
            lookUntil = 0
        }
        publish()
    }

    /** An empty name means the device name. Returns what is wrong, or null. */
    @Synchronized
    fun setCallsign(next: String): String? {
        val (points, cut) = walkieText(next, WALKIE_CALLSIGN_MAX)
        if (points > WALKIE_CALLSIGN_MAX || next.isNotEmpty() && points == 0) return "A callsign is 1 to 16 characters."
        update { it.copy(callsign = cut) }
        if (role == Role.OWNER) {
            peers[0]?.callsign = callsign()
            tellMembers()
        }
        publish()
        return null
    }

    @Synchronized
    fun create(next: String): String? {
        if (!settings().walkieOn) return "The walkie-talkie is off."
        val (points, cut) = walkieText(next, WALKIE_NAME_MAX)
        if (points == 0 || points > WALKIE_NAME_MAX) return "A channel name is 1 to 24 characters."
        own(cut)
        publish()
        return null
    }

    /** A live talk with a contact of the chat: a channel of its own, and every device of theirs in reach is asked. */
    fun direct(contact: String): String? {
        val to = people?.reach(contact) ?: return "That device cannot be reached."
        if (to.problem != null) return to.problem
        return synchronized(this) { call(to).also { publish() } }
    }

    private fun call(to: WalkieReach): String? {
        if (role != Role.IDLE) return if (direct == to.contact) null else "You are already in a channel."
        if (to.devices.isEmpty()) return "They are not in reach."
        own(callsign())
        direct = to.contact
        val problems = to.devices.map { call(it) }
        if (null in problems) return null // one device was asked: that will do
        end("")
        return problems.first()
    }

    @Synchronized
    fun join(device: String, channel: String): String? {
        if (!settings().walkieOn) return "The walkie-talkie is off."
        if (!known(device) || !roomId(channel)) return "Invalid request."
        val target = devices().find { it.id == device } ?: return "That device cannot be reached."
        val args = buildJsonObject { put("op", "join"); put("channel", channel); put("callsign", callsign()); put("codecs", codecs()) }
        end("")
        val entry = Join()
        joining = entry
        id = channel
        channelName = found.find { it.device == device && it.channel == channel }?.name.orEmpty()
        enter(Role.JOINING)
        val problem = services.open(target, WALKIE_SERVICE, args, entry) { open, why ->
            if (open == null) joinFailed(entry, why)
        }
        if (problem != null) end("")
        publish()
        return problem
    }

    @Synchronized
    fun leave() {
        end("")
        publish()
    }

    /** The talk button went down or up. Returns what is wrong, or null. */
    @Synchronized
    fun talk(on: Boolean, fromNotification: Boolean = false): String? {
        val problem = if (on) talkOn(fromNotification) else null.also { talkOff() }
        publish()
        return problem
    }

    /** Toggles push-to-talk directly from the ongoing Walkie-Talkie notification. */
    @Synchronized
    fun toggleNotificationReply(): String? = talk(on = !button, fromNotification = true)

    /** Whether the app is on screen; without it the microphone closes unless replying from the notification. */
    @Synchronized
    fun screen(shown: Boolean) {
        onScreen = shown
        if (!shown && button && !replyFromNotification) {
            talkOff()
            publish()
        }
    }

    /** The owner of the channel calls [device]; a member asks the owner to. */
    @Synchronized
    fun invite(device: String): String? {
        note = ""
        val problem = when {
            direct.isNotEmpty() -> "This talk is between two."
            role == Role.OWNER -> if (known(device)) call(device) else "That device is not paired."
            role != Role.MEMBER -> "Not in a channel."
            else -> null.also { link?.send(message("invite") { put("device", device) }) }
        }
        publish()
        return problem
    }

    @Synchronized
    fun kick(member: Int): String? {
        if (role != Role.OWNER) return "Only the owner of the channel can do that."
        val channel = peers.getOrNull(member - 1)?.channel ?: return "That member has left."
        channel.send(message("kicked"))
        channel.close("ended")
        drop(member)
        publish()
        return null
    }

    /** The screen is looking; asked again while it is open. */
    @Synchronized
    fun scan() {
        if (!settings().walkieOn) return
        val time = clock()
        if (time >= lookUntil) nextLook = time
        lookUntil = time + LOOK_MS
        wake()
    }
}
