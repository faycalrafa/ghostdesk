package com.ghostdesk.android.call

import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.PersonCard
import java.security.SecureRandom
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/* The service "call" (contract R9), as linux/src/services/gd_call*.c: what a call is at any time, who is let in and what
 * comes over the channels. Sound and pictures are CallPeer's. */

internal const val CALL_SERVICE = "call"
internal const val LIVE_TAG_BASE = 1L shl 40
internal const val CALL_RING_MS = 45_000L
internal const val CALL_RUNG_MS = 50_000L // the caller ends it first
private const val LOOK_MS = 15_000L // over the Internet, then `noway`
private const val SIGNALS_MAX = 64
private const val SDP_MAX = 60_000
private const val ICE_MAX = 1000
private const val MID_MAX = 16
internal const val CALL_ASK_MS = 30_000L // a question not answered by then counts as no
internal const val CALL_AGREE_MS = 180_000L // its owner said yes, and is at Android's question or the accessibility page
private val WHATS = setOf("screen", "control")

/** Any thread. */
internal class CallService(
    private val people: CallPeople, private val lines: CallLines,
    private val clock: () -> Long, private val wall: () -> Long = System::currentTimeMillis,
    private val live: Boolean = false
) {
    private class Leg(val device: String) {
        var wire: CallWire? = null
        var done = false
    }

    private class After(val line: Boolean, val contact: String, val id: String, val out: Boolean, val ms: Long, val why: String)

    /** Guards what follows. Nothing outside is called with it but the wires. */
    private val lock = Any()
    private var call = CallState()
    private var wire: CallWire? = null
    private var legs = mutableListOf<Leg>()
    private var bridge: CallDatagramBridge? = null
    private var reach = false
    private var generation = if (live) LIVE_TAG_BASE else 0L
    private var startedMs = 0L
    private var openedMs = 0L
    private var bestWhy = ""
    private var askedUntil = 0L

    /** What the channels are asked with, while a friend is looked for. */
    private var lookArgs: JsonObject? = null

    private val now = MutableStateFlow(CallState())
    val state: StateFlow<CallState> = now.asStateFlow()

    private fun publish() {
        now.value = call
    }

    fun judge(ask: NearbyServiceAsk): NearbyVerdict =
        judgeCall(people, ask, synchronized(lock) { call.phase != CallPhase.IDLE }, lines.locked())

    /* ---- the owner ---- */

    /** Calls a contact or a device. Returns what is wrong, or null. */
    fun start(contact: String, screen: Boolean = live, want: String = "control"): String? {
        require(screen == live) { "mode must match CallService(live=$live)" }
        if (live && want != "view" && want != "control") return "Invalid request."
        val known = people.contact(contact).takeUnless { screen }
        if (known?.blocked == true) return "You blocked this device."
        val listed = lines.devices()
        // A look is at one device: an own one, or a friend's device that is not removed (the other side judges who may).
        val seen = if (screen) listed.find { it.id == contact && !it.removed } else null
        val ids = known?.devices ?: if (screen) listOfNotNull(seen?.id) else listed.filter { it.id == contact && !it.paired }.map { it.id }
        if (known == null && ids.isEmpty()) return if (screen) "This device is not in reach." else "This chat is no longer here."
        val name = known?.name?.ifEmpty { null } ?: listed.find { it.id == ids.firstOrNull() }?.name.orEmpty()
        val devices = ids.mapNotNull { id -> listed.find { it.id == id } }
        // A friend can be looked for over the Internet.
        val looking = devices.isEmpty() && !screen && lines.want(contact)
        if (devices.isEmpty() && !looking) return "${name.ifEmpty { "This person" }} is not in reach."
        val id = ByteArray(8).also(SecureRandom()::nextBytes).joinToString("") { "%02x".format(it.toInt() and 0xFF) }
        val args = buildJsonObject {
            put("v", 1)
            put("call", id)
            put("mode", if (screen) "screen" else "call")
            if (live) put("want", want)
            lines.card()?.let { put("person", Json.encodeToJsonElement(PersonCard.serializer(), it)) }
        }
        val tag = synchronized(lock) {
            if (call.phase != CallPhase.IDLE) return if (live) "A screen is open already." else "You are in a call already."
            reset()
            generation++
            call = CallState(
                CallPhase.RINGING_OUT, id, contact, name, since = wall(), seq = call.seq,
                screenMode = screen, looking = looking, want = if (live) want else "control"
            )
            startedMs = clock()
            lookArgs = if (looking) args else null
            devices.forEach { legs.add(Leg(it.id)) }
            publish()
            generation
        }
        if (looking) return null
        val (asked, wrong) = dial(devices, args, tag)
        if (asked > 0) return null
        synchronized(lock) {
            if (generation == tag) {
                reset()
                call = CallState(seq = call.seq)
                publish()
            }
        }
        return wrong
    }

    /** Asks each for a channel: how many were asked, and what was wrong with one that was not. */
    private fun dial(devices: List<NearbyDevice>, args: JsonObject, tag: Long): Pair<Int, String?> {
        var wrong: String? = null
        var asked = 0
        for (device in devices) {
            val problem = lines.open(device, args, tag) { why -> failed(tag, device.id, why) }
            if (problem == null) asked++ else {
                wrong = problem
                synchronized(lock) { legs.removeAll { it.device == device.id } }
            }
        }
        return asked to wrong
    }

    /** A friend that was looked for: ring once it is listed, or give up. */
    private fun look() {
        val (contact, tag) = synchronized(lock) {
            if (!call.looking) return
            call.contact to generation
        }
        val listed = lines.devices()
        val ids = people.contact(contact)?.devices ?: listOf(contact)
        val devices = ids.mapNotNull { id -> listed.find { it.id == id } }
        var args: JsonObject? = null
        val after = synchronized(lock) {
            if (!call.looking || generation != tag) return
            when {
                devices.isNotEmpty() -> {
                    args = lookArgs
                    call = call.copy(looking = false)
                    devices.forEach { legs.add(Leg(it.id)) }
                    publish()
                    null
                }
                clock() - startedMs >= LOOK_MS -> end("noway")
                else -> null
            }
        }
        tell(after)
        val ask = args ?: return
        if (dial(devices, ask, tag).first == 0) tell(synchronized(lock) { if (generation == tag) end("noway") else null })
    }

    /** Answers the ringing call. False when none rings. */
    fun take(): Boolean = synchronized(lock) {
        if (call.phase != CallPhase.RINGING_IN) return false
        wire?.send(buildJsonObject { put("t", "take") })
        open()
        publish()
        true
    }

    /** Declines a ringing call, or ends any. */
    fun hangUp() {
        val after = synchronized(lock) {
            val declined = call.phase == CallPhase.RINGING_IN
            if (declined) wire?.send(buildJsonObject { put("t", "no") })
            end(if (declined) "declined" else "ended")
        }
        tell(after)
    }

    /** Hands a signal on; false unless the call is open. */
    fun signal(signal: CallSignal): Boolean = synchronized(lock) {
        if (call.phase != CallPhase.OPEN) return false
        wire?.send(buildJsonObject {
            when (signal) {
                is CallSignal.Sdp -> { put("t", "sdp"); put("type", signal.type); put("sdp", signal.sdp) }
                is CallSignal.Ice -> { put("t", "ice"); put("c", signal.c); put("mid", signal.mid); put("line", signal.line) }
            }
        }) == true
    }

    /** What is sent from here now; the other side is told. */
    fun media(media: CallMedia) = synchronized(lock) {
        if (call.phase == CallPhase.IDLE) return
        call = call.copy(media = media, what = media.what)
        if (call.phase == CallPhase.OPEN) sendMedia()
        if ((!media.screen || media.what == "window") && call.given) { // the end of sharing ends control, and so does a window
            call = call.copy(given = false)
            sendWhat("stop", "control")
        }
        publish()
    }

    /** Asks the other side for its screen, or to control it. */
    fun ask(what: String): Boolean = synchronized(lock) {
        if (call.phase != CallPhase.OPEN || what !in WHATS) return false
        sendWhat("ask", what)
        call = call.copy(asked = what)
        publish()
        true
    }

    /** Answers the question of the other side; a yes to control needs the screen to be shared, and is a no for a window (R21). */
    fun say(what: String, yes: Boolean): Boolean = synchronized(lock) {
        if (call.phase != CallPhase.OPEN || call.ask != what) return false
        if (yes && what == "control" && !call.media.screen) return false
        val allowed = yes && !(what == "control" && call.what == "window")
        sendWhat("say", what, allowed)
        call = call.copy(ask = "", given = if (what == "control") allowed else call.given)
        publish()
        true
    }

    /** The owner agrees; Android's part of the answer may take longer than the question lasts. */
    fun agreeing(what: String) = synchronized(lock) {
        if (call.phase == CallPhase.OPEN && call.ask == what) askedUntil = clock() + CALL_AGREE_MS
    }

    fun stopWhat(what: String): Boolean = synchronized(lock) {
        if (call.phase != CallPhase.OPEN || what !in WHATS) return false
        sendWhat("stop", what)
        if (what == "control") call = call.copy(given = false, got = false)
        publish()
        true
    }

    /** May [device] control this phone now: allowed here, the screen shared, the call open. */
    fun controls(device: String): Boolean = synchronized(lock) {
        call.phase == CallPhase.OPEN && call.given && call.media.screen && call.device == device
    }

    /** Call now and then: nobody rings for ever. */
    fun tick() {
        look()
        val after = synchronized(lock) {
            val rung = clock() - startedMs
            val over = call.phase == CallPhase.RINGING_OUT && rung >= CALL_RING_MS ||
                call.phase == CallPhase.RINGING_IN && rung >= CALL_RUNG_MS
            if (!over && call.phase == CallPhase.OPEN && call.ask.isNotEmpty() && clock() >= askedUntil) {
                sendWhat("say", call.ask, false)
                call = call.copy(ask = "")
                publish()
            }
            if (over) end("timeout") else null
        }
        tell(after)
    }

    /** A datagram that came through `reach` from [from]. */
    fun datagram(from: String, data: ByteArray) = synchronized(lock) {
        if (from == call.device) bridge?.give(data)
        Unit
    }

    /* ---- the channels ---- */

    fun opened(channel: CallWire, ask: NearbyServiceAsk) {
        if (!channel.incoming) {
            synchronized(lock) {
                val leg = legOf(channel)
                if (leg != null) leg.wire = channel else channel.close(if (call.phase == CallPhase.OPEN) "taken" else "ended")
            }
            return
        }
        val contact = contactOf(people, ask).first
        val name = people.contact(contact)?.name?.ifEmpty { null } ?: ask.user.ifEmpty { ask.name }
        synchronized(lock) {
            if (call.phase != CallPhase.IDLE) return channel.close("busy")
            reset()
            val want = ask.args.str("want")?.takeIf { it == "view" || it == "control" } ?: "control"
            call = CallState(
                CallPhase.RINGING_IN, ask.args.str("call").orEmpty(), contact, name, channel.device, incoming = true,
                since = wall(), seq = call.seq, screenMode = ask.args.str("mode") == "screen",
                own = ask.relation == NearbyRelation.OWN, want = if (live) want else "control"
            )
            wire = channel
            reach = ask.overReach
            startedMs = clock()
            publish()
        }
    }

    fun packet(channel: CallWire, message: JsonObject) {
        val type = message.str("t")
        // Before the lock: the list is another's.
        val overReach = type == "take" && lines.devices().find { it.id == channel.device }
            ?.routes?.firstOrNull()?.kind == NearbyRouteKind.REACH
        val after = synchronized(lock) {
            val leg = legOf(channel)
            when {
                leg != null && type == "take" && leg.wire != null -> {
                    chosen(leg, overReach)
                    null
                }
                leg != null && type == "no" -> end("declined")
                channel == wire && call.phase == CallPhase.OPEN -> {
                    when (type) {
                        "sdp", "ice" -> takeSignal(type, message)
                        "media" -> takeMedia(message)
                        "ask", "say", "stop" -> takeQuestion(type.orEmpty(), message)
                    }
                    null
                }
                else -> null
            }.also { publish() }
        }
        tell(after)
    }

    fun closed(channel: CallWire, reason: String) {
        val after = synchronized(lock) {
            if (channel == wire) end(reason)
            else if (legOf(channel) != null) legEnded(channel.device, reason)
            else null
        }
        tell(after)
    }

    /** A channel that never opened. */
    private fun failed(tag: Long, device: String, reason: String) {
        val after = synchronized(lock) {
            if (call.phase == CallPhase.RINGING_OUT && generation == tag) legEnded(device, reason) else null
        }
        tell(after)
    }

    /* ---- locked ---- */

    private fun legOf(channel: CallWire): Leg? =
        if (call.phase != CallPhase.RINGING_OUT || channel.incoming || channel.tag != generation) null
        else legs.find { it.device == channel.device }

    private fun legEnded(device: String, reason: String): After? {
        val leg = legs.find { it.device == device && !it.done } ?: return null
        leg.done = true
        leg.wire = null
        // An app without calls does not know the service.
        val why = if (reason == "invalid" || reason == "unavailable" && !call.screenMode) "old" else reason
        bestWhy = if (bestWhy.isEmpty()) why else telling(bestWhy, why)
        return if (why == "declined") end("declined") else if (legs.all { it.done }) end(bestWhy) else null
    }

    /** One device took it: the others are told. */
    private fun chosen(leg: Leg, overReach: Boolean) {
        wire = leg.wire
        leg.wire = null
        reach = overReach
        call = call.copy(device = leg.device)
        legs.forEach { it.wire?.close("taken") }
        legs.clear()
        open()
    }

    private fun open() {
        openedMs = clock()
        call = call.copy(phase = CallPhase.OPEN, since = wall())
        sendMedia()
        if (reach) {
            bridge = lines.bridge(call.device)
            // One of the other side's, for this side's connection.
            bridge?.let { add(CallSignal.Ice(it.candidate, "0", 0)) }
        }
    }

    private fun sendMedia() {
        val m = call.media
        wire?.send(buildJsonObject {
            put("t", "media")
            put("mic", m.mic)
            put("cam", m.cam)
            put("screen", m.screen)
            if (m.w > 0 && m.h > 0) {
                put("w", m.w)
                put("h", m.h)
            }
            if (m.what.isNotEmpty()) put("what", m.what)
        })
    }

    private fun sendWhat(t: String, what: String, yes: Boolean? = null) {
        wire?.send(buildJsonObject {
            put("t", t)
            put("what", what)
            if (yes != null) put("yes", yes)
        })
    }

    private fun takeQuestion(type: String, m: JsonObject) {
        val what = m.str("what")?.takeIf { it in WHATS } ?: return
        val control = what == "control"
        when {
            type == "ask" -> {
                if (control && call.what == "window") {
                    sendWhat("say", "control", false)
                } else {
                    askedUntil = clock() + CALL_ASK_MS
                    call = call.copy(ask = what)
                }
            }
            type == "say" && call.asked == what -> {
                val yes = m.yes("yes")
                call = call.copy(asked = "", got = if (yes && control) true else call.got, refused = call.refused + if (yes) 0 else 1)
            }
            type == "stop" -> call = call.copy(
                given = false, got = if (control) false else call.got, stops = call.stops + if (control) 0 else 1
            )
        }
    }

    private fun add(signal: CallSignal) {
        val n = call.seq + 1
        call = call.copy(signals = (call.signals + (n to signal)).takeLast(SIGNALS_MAX), seq = n)
    }

    private fun takeSignal(type: String, m: JsonObject) {
        if (type == "sdp") {
            val sdp = m.str("sdp")
            val word = m.str("type")
            if (sdp != null && sdp.toByteArray().size <= SDP_MAX && (word == "offer" || word == "answer")) add(CallSignal.Sdp(word, sdp))
        } else {
            val c = m.str("c")
            val mid = m.str("mid")
            val line = m.num("line")
            if (c != null && c.length <= ICE_MAX && mid != null && mid.length <= MID_MAX && line != null && line in 0..255) {
                add(CallSignal.Ice(c, mid, line.toInt()))
            }
        }
    }

    private fun takeMedia(m: JsonObject) {
        fun size(key: String) = m.num(key)?.takeIf { it in 1..32768 }?.toInt() ?: 0
        val what = m.str("what")?.takeIf { it == "screen" || it == "window" }.orEmpty()
        val theirs = CallMedia(m.yes("mic"), m.yes("cam"), m.yes("screen"), size("w"), size("h"), what)
        call = call.copy(theirs = theirs, got = call.got && theirs.screen)
    }

    private fun reset() {
        legs = mutableListOf()
        wire = null
        reach = false
        openedMs = 0
        bestWhy = ""
        lookArgs = null
    }

    private fun end(why: String): After? {
        val old = call
        if (old.phase == CallPhase.IDLE) return null
        val ms = if (old.phase == CallPhase.OPEN) maxOf(1, clock() - openedMs) else 0
        legs.forEach { it.wire?.close(why) }
        wire?.close(why)
        bridge?.stop()
        bridge = null
        reset()
        call = CallState(
            contact = old.contact, name = old.name, incoming = old.incoming, why = why, seq = old.seq, screenMode = old.screenMode
        )
        publish()
        // Another device of this person took it: that one tells of the call.
        val line = !old.screenMode && why != "taken" && (old.incoming || why !in NEVER_RANG)
        return After(line, old.contact, old.id, !old.incoming, ms, why)
    }

    private fun tell(after: After?) {
        if (after != null && after.line && after.contact.isNotEmpty()) {
            people.line(after.contact, after.id, after.out, after.ms, after.why)
        }
    }
}
