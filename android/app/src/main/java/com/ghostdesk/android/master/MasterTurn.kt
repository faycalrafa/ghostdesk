package com.ghostdesk.android.master

import com.ghostdesk.android.reach.netRelayUrl
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.longOrNull

/* TURN credential fetching and caching by least-median relay, plus limit forwarding (R16, R22, R24, R25). */

internal const val TURN_SLOTS = 2
internal const val TURN_REFRESH_MS = 50L * 60 * 1000
internal const val TURN_MAX_TTL_MS = 60L * 60 * 1000
private const val TURN_ASK_WAIT_MS = 4_000L
private const val TURN_LIST_MS = 5_000L
private const val TURN_RATE_MAX = 10
private const val TURN_RATE_WIN_MS = 60_000L

data class TurnCred(
    val nodeId: String,
    val urls: String,
    val username: String,
    val credential: String,
    val wss: String = "",
    val ttlMs: Long = TURN_MAX_TTL_MS
)

data class RelayLimit(val what: String = "", val till: Long = 0L)

internal fun isMonthLimit(limit: RelayLimit): Boolean = limit.what == "month" || limit.what == "server"

internal fun serverStateOf(
    priv: Boolean, limitTill: Long, up: Boolean, nowS: Long = System.currentTimeMillis() / 1000
): String = when {
    priv -> "private"
    limitTill >= 0L && (limitTill == 0L || nowS < limitTill) -> "month"
    up -> "up"
    else -> "off"
}

internal class MasterTurn(private val onLimit: (RelayLimit) -> Unit = {}) {
    private class Slot(val cred: TurnCred, val atMs: Long)

    private val slots = arrayOfNulls<Slot>(TURN_SLOTS)
    private val askedId = Array(TURN_SLOTS) { "" }
    private val askedMs = LongArray(TURN_SLOTS)
    private val sentMs = LongArray(TURN_RATE_MAX)
    private var sentCount = 0
    private var sentIdx = 0
    private var listMs = -TURN_LIST_MS

    private val _limitState = MutableStateFlow(RelayLimit())
    val limitState: StateFlow<RelayLimit> = _limitState.asStateFlow()

    var lastLimit: RelayLimit = RelayLimit()
        private set

    fun reset() {
        for (i in 0 until TURN_SLOTS) {
            askedId[i] = ""
            askedMs[i] = 0L
        }
    }

    fun clear() {
        reset()
        lastLimit = RelayLimit()
        _limitState.value = RelayLimit()
        for (i in 0 until TURN_SLOTS) slots[i] = null
    }

    private fun valid(slot: Slot?, nowMs: Long, maxAgeMs: Long): Boolean {
        if (slot == null || nowMs < slot.atMs) return false
        val limit = minOf(slot.cred.ttlMs, maxAgeMs)
        return nowMs - slot.atMs < limit
    }

    private fun rateAllow(nowMs: Long): Boolean {
        if (sentCount == TURN_RATE_MAX && nowMs - sentMs[sentIdx] < TURN_RATE_WIN_MS) return false
        sentMs[sentIdx] = nowMs
        sentIdx = (sentIdx + 1) % TURN_RATE_MAX
        if (sentCount < TURN_RATE_MAX) sentCount++
        return true
    }

    fun credentials(nowMs: Long): List<TurnCred> =
        slots.filterNotNull().filter { valid(it, nowMs, TURN_MAX_TTL_MS) }.map { it.cred }

    /** Is the list of relays old enough to ask for it again, before a new one is chosen? */
    fun listDue(nowMs: Long): Boolean = (nowMs - listMs >= TURN_LIST_MS).also { if (it) listMs = nowMs }

    /** This credential no longer works: the next wish asks for a new one. */
    fun forget(credential: String) {
        for (i in 0 until TURN_SLOTS) if (slots[i]?.cred?.credential == credential) slots[i] = null
    }

    /** Requests credentials for up to two least-median relays advertising `turn`. */
    fun want(relays: List<DirNode>, nowMs: Long, sendRaw: (String) -> Boolean) {
        val turnRelays = relays.filter { "turn" in it.capabilities }.take(TURN_SLOTS)
        for ((i, node) in turnRelays.withIndex()) {
            val id = node.id
            if (id.isEmpty()) continue
            if (slots.any { it?.cred?.nodeId == id && valid(it, nowMs, TURN_REFRESH_MS) }) continue
            if ((0 until TURN_SLOTS).any { askedId[it] == id && nowMs - askedMs[it] < TURN_ASK_WAIT_MS }) continue
            if (!rateAllow(nowMs)) continue
            val slot = (0 until TURN_SLOTS).firstOrNull { askedId[it].isEmpty() || nowMs - askedMs[it] >= TURN_ASK_WAIT_MS } ?: i
            askedId[slot] = id
            askedMs[slot] = nowMs
            sendRaw(buildTurn(id))
        }
    }

    fun handleMessage(type: String, json: JsonObject, nowMs: Long): Boolean {
        when (type) {
            "turn" -> return handleTurn(json, nowMs)
            "limit" -> return handleLimit(json)
        }
        return false
    }

    private fun handleTurn(json: JsonObject, nowMs: Long): Boolean {
        val nid = json["node_id"]?.jsonPrimitive?.content.orEmpty()
        val asked = (0 until TURN_SLOTS).firstOrNull { askedId[it].isNotEmpty() && askedId[it] == nid } ?: return true
        askedId[asked] = ""
        askedMs[asked] = 0L
        val urls = json["urls"]?.jsonPrimitive?.content.orEmpty()
        val user = json["username"]?.jsonPrimitive?.content.orEmpty()
        val cred = json["credential"]?.jsonPrimitive?.content.orEmpty()
        val wssRaw = json["wss"]?.jsonPrimitive?.content.orEmpty()
        val ttlS = json["ttl"]?.jsonPrimitive?.longOrNull ?: 3600L
        if (!urls.startsWith("turn:") || user.isEmpty() || cred.isEmpty() || ttlS <= 0L ||
            urls.length >= 128 || user.length >= 96 || cred.length >= 128
        ) return true
        val wss = if (wssRaw.isNotEmpty() && wssRaw.length < 256 && netRelayUrl(wssRaw)) wssRaw else ""
        val ttlMs = minOf(ttlS * 1000L, TURN_MAX_TTL_MS)
        val target = (0 until TURN_SLOTS).firstOrNull { slots[it]?.cred?.nodeId == nid } ?: asked
        slots[target] = Slot(TurnCred(nid, urls, user, cred, wss, ttlMs), nowMs)
        return true
    }

    private fun handleLimit(json: JsonObject): Boolean {
        val what = json["what"]?.jsonPrimitive?.content.orEmpty()
        if (what != "month" && what != "allocations" && what != "server") return true
        val till = json["till"]?.jsonPrimitive?.longOrNull ?: 0L
        val limit = RelayLimit(what, till)
        lastLimit = limit
        _limitState.value = limit
        onLimit(limit)
        return true
    }
}
