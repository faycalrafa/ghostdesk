package com.ghostdesk.android.nearby

import java.net.InetAddress
import java.util.concurrent.ConcurrentHashMap
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put

const val CAN_SERVICE = "can"
private const val CAN_TTL_MS = 60_000L
private const val CAN_QUIET_MS = 15_000L
private const val CAN_PINGS_MAX = 5
private const val CAN_ASK_PINGS = 3
private const val CAN_PING_GAP_MS = 200L

data class CanAnswer(
    val app: String = "",
    val control: Boolean = true,
    val picture: Boolean = true,
    val live: Boolean = true,
    val busy: Boolean = false,
    val rttMs: Int? = null,
    val atMs: Long = 0L,
    val old: Boolean = false,
    val route: NearbyRoute? = null,
    val peerAddress: InetAddress? = null
)

fun canArgs(version: String, hands: Boolean, sharing: Boolean): JsonObject = buildJsonObject {
    put("v", 1)
    put("app", version)
    put("control", hands)
    put("picture", hands)
    put("live", true)
    put("busy", sharing)
}

internal fun appAtLeast(app: String, major: Int, minor: Int): Boolean {
    val parts = app.split('.').map { it.toIntOrNull() ?: return false }
    return parts.size >= 2 && (parts[0] > major || parts[0] == major && parts[1] >= minor)
}

/**
 * Service `can` (R26): reports what this phone can do now and asks other own/friend devices.
 * Never persists or logs answers.
 */
class CanService(
    private val openChannel: (NearbyDevice, String, JsonObject, Any?, (NearbyChannel?, String) -> Unit) -> String?,
    private val hands: () -> Boolean,
    private val sharing: () -> Boolean,
    private val version: String,
    private val clock: () -> Long = ::nearbyClock
) : NearbyServiceHandler {
    override val name: String = CAN_SERVICE
    override val quietMs: Long = CAN_QUIET_MS

    private val _answers = MutableStateFlow<Map<String, CanAnswer>>(emptyMap())
    val answers: StateFlow<Map<String, CanAnswer>> = _answers.asStateFlow()

    private class AskState(val deviceId: String, val sentAt: LongArray = LongArray(CAN_ASK_PINGS)) {
        var sent = 0
        val rtts = mutableListOf<Int>()
        var route: NearbyRoute? = null
        var addr: InetAddress? = null
        var base: CanAnswer? = null
    }

    private val lock = Object()
    private val asking = HashSet<String>()
    private val inPongs = ConcurrentHashMap<String, Int>()
    private val outStates = ConcurrentHashMap<String, AskState>()

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict = when (ask.relation) {
        NearbyRelation.OWN, NearbyRelation.FRIEND -> NearbyVerdict.LetIn(canArgs(version, hands(), sharing()))
        NearbyRelation.STRANGER -> NearbyVerdict.TurnAway("unpaired")
    }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        if (channel.incoming) {
            inPongs[channel.id] = 0
            return
        }
        val base = CanAnswer(
            app = ask.accepted["app"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            control = ask.accepted["control"]?.jsonPrimitive?.booleanOrNull ?: true,
            picture = ask.accepted["picture"]?.jsonPrimitive?.booleanOrNull ?: true,
            live = ask.accepted["live"]?.jsonPrimitive?.booleanOrNull ?: true,
            busy = ask.accepted["busy"]?.jsonPrimitive?.booleanOrNull ?: false,
            atMs = clock(),
            old = false,
            route = channel.route,
            peerAddress = channel.peerAddress
        )
        val st = AskState(channel.peer).apply {
            this.base = base
            this.route = channel.route
            this.addr = channel.peerAddress
        }
        outStates[channel.id] = st
        putAnswer(channel.peer, base)
        sendPing(channel, st, 0)
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (kind != NearbyPacket.JSON) return
        val obj = runCatching { Json.parseToJsonElement(String(data)) as? JsonObject }.getOrNull() ?: return
        val t = obj["t"]?.jsonPrimitive?.contentOrNull ?: return
        val n = obj["n"]?.jsonPrimitive?.intOrNull ?: return
        if (channel.incoming) {
            if (t == "ping") {
                val count = inPongs.compute(channel.id) { _, v -> (v ?: 0) + 1 } ?: return
                if (count <= CAN_PINGS_MAX) {
                    channel.send(buildJsonObject { put("t", "pong"); put("n", n) })
                }
            }
            return
        }
        if (t != "pong" || n !in 0 until CAN_ASK_PINGS) return
        val st = outStates[channel.id] ?: return
        val next: Int
        val rtt: Int
        synchronized(st) {
            if (n >= st.sent) return
            st.rtts.add((clock() - st.sentAt[n]).coerceAtLeast(0).toInt())
            val sorted = st.rtts.sorted()
            rtt = sorted[sorted.size / 2]
            st.base = st.base?.copy(rttMs = rtt)
            st.base?.let { putAnswer(st.deviceId, it) }
            next = st.sent
        }
        if (next < CAN_ASK_PINGS) {
            thread(name = "can-ping", isDaemon = true) {
                runCatching { Thread.sleep(CAN_PING_GAP_MS) }
                if (channel.open.value) sendPing(channel, st, next)
            }
        } else {
            channel.close("ended")
        }
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        inPongs.remove(channel.id)
        outStates.remove(channel.id)
        if (!channel.incoming) {
            synchronized(lock) { asking.remove(channel.peer) }
            if (reason == "unavailable") {
                putAnswer(channel.peer, CanAnswer(atMs = clock(), old = true, route = channel.route, peerAddress = channel.peerAddress))
            }
        }
    }

    fun look(device: NearbyDevice) {
        val now = clock()
        synchronized(lock) {
            val existing = _answers.value[device.id]
            if (existing != null && existing.atMs > 0 && now - existing.atMs < CAN_TTL_MS) return
            if (!asking.add(device.id)) return
        }
        val err = openChannel(device, CAN_SERVICE, buildJsonObject { put("v", 1) }, null) { ch, why ->
            if (ch == null) {
                synchronized(lock) { asking.remove(device.id) }
                if (why == "unavailable") {
                    putAnswer(device.id, CanAnswer(atMs = clock(), old = true))
                }
            }
        }
        if (err != null) synchronized(lock) { asking.remove(device.id) }
    }

    /** Can [device] go on with a transfer (R27)? Asks when nothing is known, and waits up to 4 s: not on the screen's thread. */
    fun resumes(device: NearbyDevice): Boolean {
        look(device)
        for (i in 0 until 80) {
            answerOf(device.id)?.let { return !it.old && appAtLeast(it.app, 3, 6) }
            if (synchronized(lock) { device.id !in asking }) break
            Thread.sleep(50)
        }
        return answerOf(device.id)?.let { !it.old && appAtLeast(it.app, 3, 6) } == true
    }

    fun answerOf(id: String): CanAnswer? {
        val a = _answers.value[id] ?: return null
        return if (a.atMs > 0 && clock() - a.atMs < CAN_TTL_MS) a else null
    }

    fun prune(presentIds: Set<String>) {
        val cur = _answers.value
        val kept = cur.filterKeys { it in presentIds }
        if (kept.size != cur.size) _answers.value = kept
    }

    private fun putAnswer(id: String, answer: CanAnswer) {
        _answers.value = _answers.value + (id to answer)
    }

    private fun sendPing(channel: NearbyChannel, st: AskState, n: Int) {
        synchronized(st) {
            st.sentAt[n] = clock()
            st.sent = n + 1
        }
        channel.send(buildJsonObject { put("t", "ping"); put("n", n) })
    }
}
