package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonObject

private const val SERVICES_MAX = 8
private const val CHANNELS_MAX = 32
private const val CHANNELS_PER_DEVICE = 6
private const val PROMPTS_MAX = 3
private const val PROMPT_ARGS_MAX = 1024
private const val SAY_MS = 10_000L
private const val LINGER_MS = 2_000L

enum class NearbyRelation { STRANGER, FRIEND, OWN }

/** The other end of a channel, or of a request for one. */
data class NearbyServiceAsk(
    val id: String,
    /** Chosen by the peer unless paired: show as plain text. */
    val name: String, val user: String, val type: String, val form: String, val relation: NearbyRelation,
    val overTailnet: Boolean,
    /** Of the request, sent by whoever asked. */
    val args: JsonObject,
    /** Of the answer; only for a channel this device asked for. */
    val accepted: JsonObject = JsonObject(emptyMap())
)

sealed interface NearbyVerdict {
    data class LetIn(val args: JsonObject = JsonObject(emptyMap())) : NearbyVerdict
    data object AskOwner : NearbyVerdict

    /** [reason] is one of the protocol. */
    data class TurnAway(val reason: String) : NearbyVerdict
}

/**
 * One service, for both directions. Every channel gets [onOpen], then its packets, then exactly one [onClose], all on
 * its own thread; a slow [onPacket] slows the sender down. [judge] must only decide: after the owner said yes it is
 * asked again.
 */
interface NearbyServiceHandler {
    /** 1 to 15 of a-z. */
    val name: String

    /** A channel closes with `quiet` after that long without a packet but pings; 0: never. */
    val quietMs: Long get() = 0
    fun judge(ask: NearbyServiceAsk): NearbyVerdict

    /** The args of the acceptance when [judge] said to ask the owner, who agreed. */
    fun answerArgs(ask: NearbyServiceAsk): JsonObject = JsonObject(emptyMap())
    fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk)
    fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray)
    fun onClose(channel: NearbyChannel, reason: String)
}

/** A request that waits for the owner. */
data class NearbyPrompt(val id: String, val service: String, val peer: NearbyServiceAsk)

/** The service channels of this device, asked for and asking. The same rules as tr_nearby_service.c. Any thread. */
class NearbyServices(
    private val name: () -> String, private val user: () -> String,
    private val connect: (NearbyDevice, NearbyTicket, (NearbyRoute) -> Unit) -> NearbyLink,
    private val paired: (String) -> NearbyPaired?, private val removed: (String) -> Boolean,
    /** Whether the owner's choice of who may reach this device includes this one. */
    private val admits: (String) -> Boolean,
    /** Whether other devices can ask right now. */
    private val visible: () -> Boolean,
    private val clock: () -> Long = ::nearbyClock, private val waits: NearbyWaits = NearbyWaits(),
    private val idleMs: Long = NEARBY_IDLE_MS,
    private val friend: (String) -> Boolean = { false }
) {
    /** A place among the channels, from before the connection stands. */
    private class Slot(val device: String, val ticket: NearbyTicket, val incoming: Boolean) {
        var channel: NearbyChannel? = null
        var why: String? = null

        @Synchronized
        fun drop(reason: String) {
            why = why ?: reason
            channel?.close(reason) ?: if (!incoming) ticket.cancel() else Unit
        }

        @Synchronized
        fun attach(next: NearbyChannel) {
            channel = next
            why?.let(next::close)
        }
    }

    private class Waiting(val prompt: NearbyPrompt, val address: Any) {
        @Volatile
        var answer: Boolean? = null

        @Volatile
        var dropped: String? = null
    }

    private val handlers = ConcurrentHashMap<String, NearbyServiceHandler>()

    /** Both guarded by [slots]. */
    private val slots = mutableListOf<Slot>()
    private val waiting = mutableListOf<Waiting>()

    private val promptsNow = MutableStateFlow(emptyList<NearbyPrompt>())
    private val busyNow = MutableStateFlow(false)

    /** Oldest first. */
    val prompts: StateFlow<List<NearbyPrompt>> = promptsNow.asStateFlow()

    /** Whether a channel is open. */
    val busy: StateFlow<Boolean> = busyNow.asStateFlow()

    /** False for a bad or repeated name, or too many. */
    fun register(handler: NearbyServiceHandler): Boolean = synchronized(handlers) {
        nearbyServiceWord(handler.name) && handlers.size < SERVICES_MAX &&
            handlers.putIfAbsent(handler.name, handler) == null
    }

    /** False unless this request still waits. */
    fun answer(id: String, accept: Boolean): Boolean = synchronized(slots) {
        val w = waiting.find { it.prompt.id == id && it.answer == null && it.dropped == null } ?: return false
        w.answer = accept
        publish()
        true
    }

    /** Ends every channel and request of this device with `unpaired`. */
    fun dropDevice(id: String) = drop("unpaired", "unpaired") { it == id }

    fun closeAll() = drop("ended", "cancelled") { true }

    private fun drop(channels: String, requests: String, matches: (String) -> Boolean) {
        val found = synchronized(slots) {
            waiting.filter { matches(it.prompt.peer.id) }.forEach { it.dropped = requests }
            publish()
            slots.filter { matches(it.device) }
        }
        found.forEach { it.drop(channels) }
    }

    private fun publish() {
        promptsNow.value = waiting.filter { it.answer == null && it.dropped == null }.map { it.prompt }
    }

    private fun relation(id: String) = when {
        paired(id) != null -> NearbyRelation.OWN
        friend(id) -> NearbyRelation.FRIEND
        else -> NearbyRelation.STRANGER
    }

    /** Whether the owner's choice lets [id] ask, as a friend may where a stranger may not. */
    internal fun welcomes(id: String): Boolean = admits(id)

    private fun reserve(device: String, ticket: NearbyTicket, incoming: Boolean): Slot? = synchronized(slots) {
        if (slots.size >= CHANNELS_MAX || slots.count { it.device == device } >= CHANNELS_PER_DEVICE) null
        else Slot(device, ticket, incoming).also(slots::add)
    }

    private fun release(slot: Slot) = synchronized(slots) {
        slots.remove(slot)
        busyNow.value = slots.any { it.channel?.open?.value == true }
    }

    /* ---- asked ---- */

    /**
     * Serves a request for a channel, [text], until the channel ends. [refusal] is why this device takes none, if so.
     * An open channel gives up its [visit].
     */
    internal fun asked(link: NearbyLink, visit: NearbyGuard.Visit, ticket: NearbyTicket, text: String, refusal: String?) {
        var why = refusal
        val open = if (why != null) null else try {
            NearbyServiceOpen.parse(text)
        } catch (_: NearbyException) {
            why = "invalid"
            null
        }
        val handler = open?.let { handlers[it.service] }
        if (open == null || handler == null) return refuse(link, why ?: "unavailable")
        val known = paired(link.peerId)
        var ask = NearbyServiceAsk(
            link.peerId, known?.name ?: open.name, known?.user?.ifEmpty { null } ?: open.user, open.device, open.form,
            relation(link.peerId), isTailnetAddress(visit.address), open.args
        )
        val wasRemoved = removed(ask.id)
        var verdict = handler.judge(ask)
        if (verdict == NearbyVerdict.AskOwner) {
            waitForOwner(link, visit, ticket, handler.name, ask)?.let { return refuse(link, it) }
            // The owner may have changed their mind, or the settings, in the meantime.
            if (!visible() || !admits(ask.id) || !wasRemoved && removed(ask.id)) return refuse(link, "hidden")
            ask = ask.copy(relation = relation(ask.id))
            verdict = handler.judge(ask)
        }
        if (verdict is NearbyVerdict.TurnAway) {
            return refuse(link, verdict.reason.takeIf(::nearbyServiceWord) ?: "unavailable")
        }
        val reply = try {
            NearbyServiceOpen.accept((verdict as? NearbyVerdict.LetIn)?.args ?: handler.answerArgs(ask))
        } catch (_: NearbyException) {
            return refuse(link, "unavailable")
        }
        val slot = reserve(ask.id, ticket, true) ?: return refuse(link, "limit")
        try {
            link.allow(SAY_MS)
            try {
                writeFrame(link.output, reply)
            } catch (_: Exception) {
                return // the asker is gone
            }
            visit.close() // a channel stays open for long, so it does not count against the connections
            run(link, slot, handler, ask, null, wasRemoved) {}
        } finally {
            release(slot)
        }
    }

    private fun refuse(link: NearbyLink, reason: String) {
        link.allow(LINGER_MS + 1_000)
        // A gone asker hears nothing.
        if (reason != "cancelled") runCatching { writeFrame(link.output, NearbyReply.refuse(reason).encode()) }
        link.finish(LINGER_MS)
    }

    /** Null when the owner allowed it; otherwise why not. The asker must stay silent meanwhile. */
    private fun waitForOwner(
        link: NearbyLink, visit: NearbyGuard.Visit, ticket: NearbyTicket, service: String, ask: NearbyServiceAsk
    ): String? {
        // Nothing is approved unseen.
        if (ask.args.toString().toByteArray().size >= PROMPT_ARGS_MAX) return "invalid"
        val w = Waiting(NearbyPrompt(UUID.randomUUID().toString(), service, ask), visit.peerKey)
        synchronized(slots) {
            val other = ask.relation != NearbyRelation.OWN
            val taken = other && waiting.any { it.address == w.address || it.prompt.peer.id == ask.id }
            if (taken || waiting.size >= PROMPTS_MAX) return "busy"
            waiting.add(w)
            publish()
        }
        var why: String? = null
        try {
            link.allow(waits.answer)
            while (w.answer == null && w.dropped == null) {
                val heard = try {
                    link.listen()
                } catch (_: Exception) {
                    -1
                }
                why = when {
                    heard != null || ticket.cancelled -> "cancelled"
                    link.late -> "timeout"
                    else -> continue
                }
                break
            }
        } finally {
            synchronized(slots) {
                waiting.remove(w)
                publish()
            }
        }
        // An answer given at the last moment counts.
        val answer = w.answer
        why = w.dropped ?: if (why != "cancelled" && answer != null) (if (answer) null else "declined") else why
        if (why != null && why != "unpaired") visit.strike(clock()) // a withdrawn request counts too
        return why
    }

    /* ---- both sides ---- */

    private fun run(
        link: NearbyLink, slot: Slot, handler: NearbyServiceHandler, ask: NearbyServiceAsk, tag: Any?,
        wasRemoved: Boolean, opened: (NearbyChannel) -> Unit
    ) {
        val own = ask.relation == NearbyRelation.OWN
        val channel = NearbyChannel(link, ask.id, slot.ticket, slot.incoming, tag, idleMs, clock, handler.quietMs) {
            when {
                own && paired(ask.id) == null || !wasRemoved && removed(ask.id) -> "unpaired"
                // A friendship that ended takes back what it gave; pairing instead keeps it.
                ask.relation == NearbyRelation.FRIEND && paired(ask.id) == null && !friend(ask.id) -> "unpaired"
                slot.incoming && !admits(ask.id) -> "hidden"
                else -> null
            }
        }
        channel.start()
        slot.attach(channel)
        synchronized(slots) { busyNow.value = busyNow.value || channel.open.value }
        guarded { handler.onOpen(channel, ask) }
        guarded { opened(channel) }
        val why = channel.receive { kind, data -> guarded { handler.onPacket(channel, kind, data) } }
        release(slot)
        guarded { handler.onClose(channel, why) }
    }

    private fun guarded(block: () -> Unit) {
        try {
            block()
        } catch (e: Exception) {
            AppLog.e("Nearby", "A service failed: $e")
        }
    }

    /* ---- asking ---- */

    /**
     * Asks [device] for a channel. Returns what is wrong when nothing can be started, and then nothing is called.
     * Otherwise [onResult] gets the open channel, or null and why not. Cancelling [ticket] ends both.
     */
    fun open(
        device: NearbyDevice, service: String, args: JsonObject = JsonObject(emptyMap()), tag: Any? = null,
        ticket: NearbyTicket = NearbyTicket(), onResult: (NearbyChannel?, String) -> Unit = { _, _ -> }
    ): String? {
        val handler = handlers[service] ?: return "That service is not available."
        val message = try {
            NearbyServiceOpen(service, nearbyName(name()), "phone", user = user(), args = args).encode()
        } catch (_: NearbyException) {
            return "That request cannot be sent."
        }
        val slot = reserve(device.id, ticket, false) ?: return "Too many connections are open. Close one and try again."
        val ask = NearbyServiceAsk(
            device.id, paired(device.id)?.name ?: device.name, device.user, device.type, "", relation(device.id), false,
            args
        )
        val wasRemoved = removed(device.id)
        thread(name = "nearby-service", isDaemon = true) {
            var link: NearbyLink? = null
            var answered = false
            try {
                var tailnet = false
                val reached = connect(device, ticket) { tailnet = it.tailnet }
                link = reached
                ticket.connected()
                val accepted = request(reached, ticket, message)
                answered = true
                run(reached, slot, handler, ask.copy(overTailnet = tailnet, accepted = accepted), tag, wasRemoved) { onResult(it, "") }
            } catch (e: Exception) {
                if (!answered) {
                    val why = slot.why ?: if (ticket.cancelled) "cancelled" else (e as? NearbyException)?.reason
                    guarded { onResult(null, why ?: "connection") }
                } else AppLog.e("Nearby", "A channel failed: $e")
            } finally {
                release(slot)
                link?.abort()
            }
        }
        return null
    }

    /** Sends the request and returns the args of the acceptance; otherwise throws why not. */
    private fun request(link: NearbyLink, ticket: NearbyTicket, message: String): JsonObject {
        link.onTick = { if (ticket.cancelled || link.late) throw NearbyException(if (link.late) "timeout" else "cancelled") }
        link.allow(SAY_MS)
        writeFrame(link.output, message)
        link.allow(waits.reply)
        val answer = try {
            readFrame(link.input)
        } catch (e: NearbyException) {
            throw e
        } catch (e: Exception) {
            throw NearbyException(if (link.late) "timeout" else "connection", e)
        }
        NearbyServiceOpen.accepted(answer)?.let { return it }
        val reply = runCatching { NearbyReply.parse(answer) }.getOrNull()
        throw NearbyException(reply?.takeIf { it.type == "refuse" }?.reason?.ifEmpty { null } ?: "invalid")
    }
}
