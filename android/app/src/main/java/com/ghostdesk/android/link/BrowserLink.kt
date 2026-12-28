package com.ghostdesk.android.link

import com.ghostdesk.android.call.CallSignal
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.remote.RemoteSession
import com.ghostdesk.android.remote.RemoteWire
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonObjectBuilder
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* The control link of this phone (contract R15): who is let in and when it ends. No Android. */

private const val LINK_PAGE = "https://faycalrafa.github.io/ghostdesk/r/#1"
internal const val LINK_OPEN_MS = 10 * 60_000L
internal const val LINK_ANSWER_MS = 60_000L
/** After the owner's yes, for Android's question; the page gives up then. */
internal const val LINK_AGREED_MS = 90_000L
private const val MAX_AGE_S = 90L
private const val SEEN_MAX = 4096
private const val NAME_MAX = 40
private const val PACKET_MAX = 1100
private val PACKETS = setOf(RemoteWire.ACTION, RemoteWire.SCROLL, RemoteWire.TEXT, RemoteWire.KEY, RemoteWire.POINT)

internal enum class LinkPhase { NONE, OPEN, ASKED, LIVE, ENDED }

internal data class LinkShown(
    val phase: LinkPhase = LinkPhase.NONE,
    /** What the browser calls itself. */
    val name: String = "",
    val why: String = "",
    val url: String = "",
    /** On the clock of the link: until when an open one waits. */
    val until: Long = 0,
    /** The owner said yes; Android's question is open. */
    val agreed: Boolean = false
) {
    val active: Boolean get() = phase == LinkPhase.OPEN || phase == LinkPhase.ASKED || phase == LinkPhase.LIVE
}

/** One packet of the data channel, `[kind][payload]`; false ends the session. */
internal fun linkPacket(session: RemoteSession, message: ByteArray): Boolean {
    if (message.isEmpty() || message.size > PACKET_MAX) return false
    val kind = message[0].toInt() and 0xFF
    return kind in PACKETS && session.packet(kind, message.copyOfRange(1, message.size))
}

/** One link at a time; all of it on one thread. */
internal class BrowserLink(
    private val clock: () -> Long, private val wall: () -> Long, private val secret: () -> ByteArray,
    /** A call is on. */
    private val busy: () -> Boolean,
    /** To the page, to be sealed. */
    private val send: (String) -> Unit,
    /** The answer and the candidates of the page. */
    private val signal: (CallSignal) -> Unit
) {
    private val state = MutableStateFlow(LinkShown())
    val shown: StateFlow<LinkShown> = state.asStateFlow()

    /** The `s` of the browser that asked or is in. */
    private var visitor = ""
    private var askedAt = 0L
    private var sent = 0
    /** `s:n` of each message taken, with its `at`. */
    private val seen = LinkedHashMap<String, Long>()

    /** A new link, which makes the old one void; the 64 digits S, or null during a call. */
    fun create(): String? {
        if (busy()) return null
        stop("ended")
        val made = secret().joinToString("") { "%02x".format(it) }
        seen.clear()
        state.value = LinkShown(LinkPhase.OPEN, url = LINK_PAGE + made, until = clock() + LINK_OPEN_MS)
        return made
    }

    /** A text of the page, already opened. */
    fun receive(text: String) {
        tick()
        if (!state.value.active) return
        val m = runCatching { Json.parseToJsonElement(text) as? JsonObject }.getOrNull() ?: return
        fun str(key: String) = (m[key] as? JsonPrimitive)?.takeIf { it.isString }?.content
        val s = str("s")?.takeIf { it.length == 16 && it.all { c -> c in '0'..'9' || c in 'a'..'f' } } ?: return
        val n = (m["n"] as? JsonPrimitive)?.intOrNull?.takeIf { it >= 1 } ?: return
        val at = (m["at"] as? JsonPrimitive)?.longOrNull ?: return
        val now = wall()
        if (now - at > MAX_AGE_S) return
        seen.values.removeAll { now - it > MAX_AGE_S }
        if (seen.size >= SEEN_MAX || seen.putIfAbsent("$s:$n", at) != null) return
        val type = str("t")
        if (type == "hello") return hello(s, str("name").orEmpty())
        if (s != visitor) return
        val phase = state.value.phase
        when (type) {
            "bye" -> if (phase == LinkPhase.LIVE || state.value.agreed) end("left") else reopen()
            "sdp" -> if (phase == LinkPhase.LIVE && str("type") == "answer") signal(CallSignal.Sdp("answer", str("sdp") ?: return))
            "ice" -> if (phase == LinkPhase.LIVE) {
                signal(CallSignal.Ice(str("c") ?: return, str("mid").orEmpty(), (m["line"] as? JsonPrimitive)?.intOrNull ?: 0))
            }
        }
    }

    private fun hello(s: String, name: String) {
        val now = state.value
        if (now.phase == LinkPhase.OPEN && !busy()) {
            visitor = s
            askedAt = clock()
            val clean = nearbyPlain(name).take(NAME_MAX).ifBlank { "unknown" }
            state.value = now.copy(phase = LinkPhase.ASKED, name = clean)
            tell(s) { put("t", "wait") }
        } else if (s == visitor) {
            if (now.phase == LinkPhase.ASKED) tell(s) { put("t", "wait") }
        } else {
            no(s, "busy")
        }
    }

    /** The owner said yes; Android is asked next. */
    fun agree() {
        val now = state.value
        if (now.phase == LinkPhase.ASKED) state.value = now.copy(agreed = true)
    }

    /** The owner, or Android's question, said no: the link ends. */
    fun refuse() {
        if (state.value.phase != LinkPhase.ASKED) return
        no(visitor, "declined")
        end("declined")
    }

    /** The screen can be shared: the browser is in. */
    fun letIn(): Boolean {
        val now = state.value
        if (now.phase != LinkPhase.ASKED || !now.agreed) return false
        state.value = now.copy(phase = LinkPhase.LIVE, url = "")
        return true
    }

    /** The offer and the candidates of this phone. */
    fun signalled(what: CallSignal) {
        if (state.value.phase != LinkPhase.LIVE) return
        tell(visitor) {
            when (what) {
                is CallSignal.Sdp -> { put("t", "sdp"); put("type", what.type); put("sdp", what.sdp) }
                is CallSignal.Ice -> { put("t", "ice"); put("c", what.c); put("mid", what.mid); put("line", what.line) }
            }
        }
    }

    fun tick() {
        val now = state.value
        if (now.phase == LinkPhase.OPEN && clock() >= now.until) end("expired")
        if (now.phase != LinkPhase.ASKED) return
        if (clock() - askedAt < if (now.agreed) LINK_AGREED_MS else LINK_ANSWER_MS) return
        no(visitor, "timeout")
        if (now.agreed) end("timeout") else reopen()
    }

    fun stop(why: String = "stopped") {
        when (state.value.phase) {
            LinkPhase.ASKED -> no(visitor, "ended")
            LinkPhase.LIVE -> tell(visitor) { put("t", "bye") }
            LinkPhase.OPEN -> Unit
            else -> return
        }
        end(why)
    }

    /** No answer, or the browser left before one: the link stays for the rest of its time. */
    private fun reopen() {
        visitor = ""
        val now = state.value
        state.value = now.copy(phase = LinkPhase.OPEN, name = "", agreed = false)
        if (clock() >= now.until) end("expired")
    }

    private fun end(why: String) {
        visitor = ""
        state.value = LinkShown(LinkPhase.ENDED, state.value.name, why)
    }

    private fun no(s: String, why: String) = tell(s) { put("t", "no"); put("why", why) }

    private fun tell(s: String, what: JsonObjectBuilder.() -> Unit) = send(
        buildJsonObject {
            what()
            put("s", s)
            put("n", ++sent)
            put("at", wall())
        }.toString()
    )
}
