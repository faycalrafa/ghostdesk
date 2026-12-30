package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonObject

private const val SERVICES_MAX = 16
private const val CHANNELS_MAX = 48
private const val CHANNELS_PER_DEVICE = 8
/** Its channels stay open for good, so they alone do not keep the app alive. */
private const val CARRIER = "reach"
private const val BT_DEVICES_MAX = 4
private const val PROMPTS_MAX = 3
private const val PROMPT_ARGS_MAX = 8192 // a person card does not fit in less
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
    /** Of the answer, sent by whoever was asked; empty before there is one. */
    val accepted: JsonObject = JsonObject(emptyMap()),
    /** True when this request or channel runs over Bluetooth. */
    val overBluetooth: Boolean = false,
    /** True when this request came through a stream of `reach`. */
    val overReach: Boolean = false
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

    /** True when this service requires LAN/Direct/Tailnet and must not run over Bluetooth. */
    val requiresFast: Boolean get() = false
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
    private val friend: (String) -> Boolean = { false },
    /** Optional hook to upgrade a Bluetooth-only peer to a fast route (LAN/Direct/Tailnet). */
    private val ensureFast: ((String) -> Boolean)? = null,
    /** The device as it is listed now, with the route [ensureFast] added. */
    private val current: (String) -> NearbyDevice? = { null }
) {
    /** A place among the channels, from before the connection stands. */
    private class Slot(
        val device: String, val service: String, val ticket: NearbyTicket, val incoming: Boolean,
        var overBluetooth: Boolean = false
    ) {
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

    /**
     * A second way in while the owner's choice hides this device from [id]: for the service `chat` only, a device on a
     * friend's card.
     */
    var welcomeHook: (service: String, id: String) -> Boolean = { _, _ -> false }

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

    /** Whether a channel of one of these services to [device] runs on a route that is not Bluetooth. */
    internal fun usesFast(device: String, services: Set<String>): Boolean = synchronized(slots) {
        slots.any { it.device == device && !it.overBluetooth && it.service in services }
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

    private fun btFullLocked(device: String, service: String, skip: Slot? = null): Boolean {
        val dup = slots.any { it !== skip && it.overBluetooth && it.device == device && it.service == service }
        if (dup) return true
        val btDevices = slots.filter { it !== skip && it.overBluetooth }.mapTo(HashSet()) { it.device }
        return device !in btDevices && btDevices.size >= BT_DEVICES_MAX
    }

    private fun reserve(
        device: String, service: String, ticket: NearbyTicket, incoming: Boolean, overBluetooth: Boolean
    ): Pair<Slot?, String> = synchronized(slots) {
        when {
            overBluetooth && btFullLocked(device, service) -> null to "full"
            slots.size >= CHANNELS_MAX || slots.count { it.device == device } >= CHANNELS_PER_DEVICE -> null to "limit"
            else -> Slot(device, service, ticket, incoming, overBluetooth).also(slots::add) to ""
        }
    }

    private fun setBluetooth(slot: Slot, overBluetooth: Boolean): Boolean = synchronized(slots) {
        if (overBluetooth && !slot.overBluetooth && btFullLocked(slot.device, slot.service, skip = slot)) false
        else {
            slot.overBluetooth = overBluetooth
            true
        }
    }

    private fun release(slot: Slot) = synchronized(slots) {
        slots.remove(slot)
        busyNow.value = slots.any { it.service != CARRIER && it.channel?.open?.value == true }
    }

    /* ---- asked ---- */

    /**
     * Serves a request for a channel, [text], until the channel ends. [refusal] is why this device takes none, if so.
     * An open channel gives up its [visit].
     */
    internal fun asked(link: NearbyLink, visit: NearbyGuard.Visit, ticket: NearbyTicket, text: String, refusal: String?) {
        var why = refusal
        val open = if (why != null && why != "hidden") null else try {
            NearbyServiceOpen.parse(text)
        } catch (_: NearbyException) {
            why = "invalid"
            null
        }
        val hooked = open != null && visible() && welcomeHook(open.service, link.peerId)
        if (hooked && why == "hidden") why = if (visit.blocked(clock())) "limit" else null
        if (why != null) return refuse(link, why)
        val handler = open?.let { handlers[it.service] }
        if (open == null || handler == null) return refuse(link, why ?: "unavailable")
        val overBt = visit.bluetooth
        if (handler.requiresFast && overBt) return refuse(link, "slow")
        val known = paired(link.peerId)
        var ask = NearbyServiceAsk(
            link.peerId, known?.name ?: open.name, known?.user?.ifEmpty { null } ?: open.user, open.device, open.form,
            relation(link.peerId), !overBt && isTailnetAddress(visit.address), open.args, overBluetooth = overBt, overReach = visit.reach
        )
        val wasRemoved = removed(ask.id)
        var verdict = handler.judge(ask)
        if (verdict == NearbyVerdict.AskOwner) {
            waitForOwner(link, visit, ticket, handler.name, ask)?.let { return refuse(link, it) }
            // The owner may have changed their mind, or the settings, in the meantime.
            if (!visible() || !admits(ask.id) && !hooked || !wasRemoved && removed(ask.id)) return refuse(link, "hidden")
            ask = ask.copy(relation = relation(ask.id))
            verdict = handler.judge(ask)
        }
        if (verdict is NearbyVerdict.TurnAway) {
            return refuse(link, verdict.reason.takeIf(::nearbyServiceWord) ?: "unavailable")
        }
        val given = (verdict as? NearbyVerdict.LetIn)?.args ?: handler.answerArgs(ask)
        val reply = try {
            NearbyServiceOpen.accept(given)
        } catch (_: NearbyException) {
            return refuse(link, "unavailable")
        }
        val (slot, limitWhy) = reserve(ask.id, handler.name, ticket, true, overBt)
        if (slot == null) return refuse(link, limitWhy)
        try {
            link.allow(SAY_MS)
            try {
                writeFrame(link.output, reply)
            } catch (_: Exception) {
                return // the asker is gone
            }
            visit.close() // a channel stays open for long, so it does not count against the connections
            run(link, slot, handler, ask.copy(accepted = given), null, wasRemoved, hooked) {}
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
        wasRemoved: Boolean, hooked: Boolean = false, route: NearbyRoute? = null, opened: (NearbyChannel) -> Unit
    ) {
        val own = ask.relation == NearbyRelation.OWN
        val channel = NearbyChannel(
            link, ask.id, slot.ticket, slot.incoming, tag, idleMs, clock, handler.quietMs, slot.overBluetooth, route
        ) {
            when {
                own && paired(ask.id) == null || !wasRemoved && removed(ask.id) -> "unpaired"
                // A friendship that ended takes back what it gave; pairing instead keeps it.
                ask.relation == NearbyRelation.FRIEND && paired(ask.id) == null && !friend(ask.id) -> "unpaired"
                slot.incoming && !admits(ask.id) && !(hooked && visible()) -> "hidden"
                else -> null
            }
        }
        channel.start()
        slot.attach(channel)
        synchronized(slots) { busyNow.value = busyNow.value || slot.service != CARRIER && channel.open.value }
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
        val btOnly = device.routes.isNotEmpty() && device.routes.all { it.bluetooth }
        val (slot, limitWhy) = reserve(device.id, service, ticket, false, btOnly)
        if (slot == null) {
            return if (limitWhy == "full") "Too many Bluetooth connections are open. Close one and try again."
            else "Too many connections are open. Close one and try again."
        }
        val ask = NearbyServiceAsk(
            device.id, paired(device.id)?.name ?: device.name, device.user, device.type, "", relation(device.id), false,
            args, overBluetooth = btOnly
        )
        val wasRemoved = removed(device.id)
        thread(name = "nearby-service", isDaemon = true) {
            var link: NearbyLink? = null
            var answered = false
            try {
                var triedFast = false
                var target = device
                if (handler.requiresFast && btOnly) {
                    triedFast = true
                    if (ensureFast?.invoke(device.id) != true) throw NearbyException("slow")
                    target = current(device.id) ?: device
                }
                var tailnet = false
                var overBt = btOnly && target === device
                var chosen: NearbyRoute? = null
                val reached = connect(target, ticket) {
                    chosen = it
                    tailnet = it.tailnet
                    overBt = it.bluetooth
                }
                link = reached
                if (handler.requiresFast && overBt) {
                    reached.abort()
                    if (!triedFast) ensureFast?.invoke(device.id)
                    throw NearbyException("slow")
                }
                if (!setBluetooth(slot, overBt)) {
                    reached.abort()
                    throw NearbyException("full")
                }
                ticket.connected()
                val accepted = request(reached, ticket, message)
                answered = true
                run(
                    reached, slot, handler, ask.copy(overTailnet = tailnet, overBluetooth = overBt, accepted = accepted),
                    tag, wasRemoved, route = chosen
                ) { onResult(it, "") }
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
