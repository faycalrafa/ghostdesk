package com.ghostdesk.android.call

import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.PersonCard
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.put
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.JsonPrimitive
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyRelation

/* What a call is, and what [CallService] needs from around it. */

enum class CallPhase { IDLE, RINGING_OUT, RINGING_IN, OPEN }

data class CallMedia(
    val mic: Boolean = false, val cam: Boolean = false, val screen: Boolean = false,
    val w: Int = 0, val h: Int = 0, val what: String = ""
)

sealed interface CallSignal {
    data class Sdp(val type: String, val sdp: String) : CallSignal
    data class Ice(val c: String, val mid: String, val line: Int) : CallSignal
}

data class CallState(
    val phase: CallPhase = CallPhase.IDLE, val id: String = "", val contact: String = "", val name: String = "",
    val device: String = "", val incoming: Boolean = false,
    /** Milliseconds since 1970: since it rings, then since it is open. */
    val since: Long = 0,
    val media: CallMedia = CallMedia(), val theirs: CallMedia = CallMedia(),
    /** Of the last end, only when idle. */
    val why: String = "",
    /** The other side's, the last 64, oldest first; [seq] numbers them and never starts again. */
    val signals: List<Pair<Long, CallSignal>> = emptyList(), val seq: Long = 0,
    /** Mode `screen`: a look at an own device, without ringing. */
    val screenMode: Boolean = false,
    /** "screen", "control" or "": the question of the other side and ours. */
    val ask: String = "", val asked: String = "",
    /** Control: they may control this phone; this side may control theirs. */
    val given: Boolean = false, val got: Boolean = false,
    /** Grow with each "no" to a question of ours, and each wish to end our sharing. */
    val refused: Int = 0, val stops: Int = 0,
    /** A friend out of reach is looked for over the Internet: "Looking for {name}…". */
    val looking: Boolean = false,
    /** The other side is a device of this phone's owner. */
    val own: Boolean = false,
    /** "view" or "control": what a live screen asks for (R21). */
    val want: String = "control",
    /** "screen", "window" or "": what this side shares. */
    val what: String = ""
) {
    /** A friend asks to see and control this phone, and its owner has not agreed. */
    val friendLook: Boolean get() = screenMode && incoming && !own && phase == CallPhase.RINGING_IN

    /** The microphone may be open. */
    val live: Boolean get() = phase == CallPhase.RINGING_OUT || phase == CallPhase.OPEN
}

/** The channel under a call; [send] and [close] never block. */
internal interface CallWire {
    val device: String
    val incoming: Boolean
    val tag: Any?
    fun send(message: JsonObject): Boolean
    fun close(why: String)
}

internal data class CallContact(val name: String, val blocked: Boolean, val devices: List<String>)

/** What a call asks the chat. */
internal interface CallPeople {
    fun talkOf(device: String): Pair<String, ChatTalk>?
    fun knows(device: String): Boolean

    /** By a contact's or a device's id; null when there is no such contact. */
    fun contact(id: String): CallContact?

    /** The one local line in the chat. */
    fun line(contact: String, call: String, out: Boolean, ms: Long, why: String)
}

/** The nearby engine as a call needs it. */
internal interface CallLines {
    fun devices(): List<NearbyDevice>

    /** Asks for a channel. Returns what is wrong when nothing was started; [failed] is told when it does not open. */
    fun open(device: NearbyDevice, args: JsonObject, tag: Long, failed: (String) -> Unit): String?
    fun card(): PersonCard?

    /** This phone is locked. */
    fun locked(): Boolean = false

    /** Over `reach`: a candidate of the other side that leads through the channel; null when it cannot be made. */
    fun bridge(device: String): CallDatagramBridge?

    /** Knock for [contact]; false when it cannot be looked for over the Internet. */
    fun want(contact: String): Boolean = false
}

internal interface CallDatagramBridge {
    val candidate: String
    fun give(data: ByteArray)
    fun stop()
}

internal fun JsonObject.str(key: String): String? = (get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content
internal fun JsonObject.num(key: String): Long? = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull
internal fun JsonObject.yes(key: String): Boolean = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.booleanOrNull == true
internal fun hex16(s: String?) = s != null && s.length == 16 && s.all { it in '0'..'9' || it in 'a'..'f' }

/** The more telling of two reasons why a device did not ring. */
internal fun telling(a: String, b: String): String =
    listOf("busy", "off", "timeout", "hidden", "unpaired", "old").find { it == a || it == b } ?: b.ifEmpty { a }

/** Never rang there: nothing to tell in the chat. */
internal val NEVER_RANG = setOf("old", "off", "hidden", "unpaired", "unreachable", "identity", "limit", "noway")

/** What is said when a call is over; empty when there is nothing to tell. */
internal fun callEndWords(why: String, name: String, incoming: Boolean, screen: Boolean = false): String = when {
    why == "connection" -> "The connection was lost."
    why == "locked" -> "Unlock $name first."
    incoming -> ""
    why == "unavailable" -> "$name cannot show its screen."
    screen && why == "declined" -> "$name did not allow it."
    screen && why == "unpaired" -> "Update the app on $name's device."
    why == "timeout" -> "$name did not answer."
    why == "noway" -> "$name cannot be reached now."
    why == "declined" -> "$name declined."
    why == "busy" -> "$name is in another call."
    why == "unreachable" -> "No direct way to $name. A computer in node mode would help."
    why in setOf("off", "hidden", "unpaired", "old") -> "$name cannot be called."
    else -> ""
}

/* ---- who is let in, as R9 ---- */

/** The contact of who asks, how it is answered, and whether it is blocked. */
internal fun contactOf(people: CallPeople, ask: NearbyServiceAsk): Triple<String, ChatTalk, Boolean> {
    val talk = people.talkOf(ask.id)
    val shown = (ask.args["person"] as? JsonObject)?.let(PersonCard::parse)?.takeIf { it.names(ask.id) }
    val contact = talk?.first ?: shown?.id ?: ask.id
    val blocked = people.contact(contact)?.blocked == true || shown != null && people.contact(shown.id)?.blocked == true
    return Triple(contact, talk?.second ?: ChatTalk.ASK, blocked)
}

internal fun judgeCall(people: CallPeople, ask: NearbyServiceAsk, busy: Boolean, locked: Boolean): NearbyVerdict {
    val mode = ask.args.str("mode")
    fun away(reason: String) = NearbyVerdict.TurnAway(reason)
    if (ask.args.num("v") != 1L || !hex16(ask.args.str("call")) || mode != "call" && mode != "screen") return away("invalid")
    // A look at a screen: an own device without ringing; a friend's rings until its owner agreed.
    if (mode == "screen") {
        val want = if ("want" in ask.args) ask.args.str("want") else "control"
        if (want != "view" && want != "control") return away("invalid")
        return when (ask.relation) {
            NearbyRelation.OWN -> when {
                locked -> away("locked")
                busy -> away("busy")
                else -> NearbyVerdict.LetIn(buildJsonObject { put("ring", false) })
            }
            NearbyRelation.FRIEND -> when {
                contactOf(people, ask).third -> away("hidden")
                busy -> away("busy")
                else -> NearbyVerdict.LetIn(buildJsonObject { put("ring", true) })
            }
            else -> away("unpaired")
        }
    }
    val (_, talk, blocked) = contactOf(people, ask)
    return when {
        ask.relation == NearbyRelation.OWN -> away("invalid")
        blocked -> away("hidden")
        ask.relation != NearbyRelation.FRIEND && !people.knows(ask.id) -> away("unpaired")
        talk == ChatTalk.OFF -> away("off")
        busy -> away("busy")
        else -> NearbyVerdict.LetIn(buildJsonObject { put("ring", true) })
    }
}
