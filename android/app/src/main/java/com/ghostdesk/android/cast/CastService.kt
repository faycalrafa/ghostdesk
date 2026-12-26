package com.ghostdesk.android.cast

import android.content.Context
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyVerdict
import java.io.InputStream
import java.net.Inet6Address
import java.net.InetAddress
import java.util.concurrent.ConcurrentHashMap
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

const val CAST_SERVICE = "cast"
const val CAST_RECEIVERS = 5
private const val SHOWN_MAX = 4 // casts opened here at once
private const val TITLE_MAX = 200
private const val EXPECT_MS = 30_000L
internal const val DRM_SENTENCE = "This service protects its videos. They cannot be cast."
private val KINDS = setOf("video", "audio", "image")
private val TOKEN = Regex("[0-9a-f]{64}")

/** The clock of casts, in ms. */
fun castNow(): Long = System.nanoTime() / 1_000_000

internal fun JsonObject.castText(key: String) = (get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content
internal fun JsonObject.castNumber(key: String) = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull
internal fun JsonObject.castFlag(key: String) = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.booleanOrNull

/** Why a device is not receiving, as a sentence; "" when there is nothing to say. */
internal fun castSentence(why: String, name: String): String = when (why) {
    "refused", "declined" -> "$name refused."
    "off" -> "$name has this switched off."
    "unpaired" -> "$name does not allow this device."
    "full" -> "$name cannot take another cast."
    "permission" -> "$name does not allow this."
    "unavailable" -> "$name cannot show a cast."
    "invalid" -> "Update GhostDesk on $name."
    "connection" -> "The connection to $name was lost."
    "format" -> "$name cannot play this kind of file."
    "left" -> "$name closed the player."
    "slow" -> "Turn on \"Find devices without Wi-Fi\" and allow it, so a direct connection to $name can open."
    else -> ""
}

enum class CastPhase { IDLE, OPENING, CASTING, ENDED, FAILED }

data class CastReceiver(val id: String, val name: String, val state: String, val why: String, val error: String)

/** What this phone casts. [copied] of [total] bytes while a file is copied first. */
data class CastState(
    val phase: CastPhase = CastPhase.IDLE, val title: String = "", val kind: String = "", val live: Boolean = false,
    val playing: Boolean = false, val pos: Long = 0, val dur: Long = 0, val receivers: List<CastReceiver> = emptyList(),
    val why: String = "", val error: String = "", val copied: Long = 0, val total: Long = 0
) {
    val active: Boolean get() = phase == CastPhase.OPENING || phase == CastPhase.CASTING
}

/** A cast another device opened here. [ready] once its first clock arrived; [at] when the last one did. */
data class CastShown(
    val channel: String, val peer: String, val name: String, val title: String, val kind: String, val mime: String,
    val live: Boolean, val url: String, val ready: Boolean = false, val playing: Boolean = false, val pos: Long = 0,
    val dur: Long = 0, val at: Long = 0
) {
    /** Where the device that casts is now. */
    fun wanted(now: Long = castNow()): Long = pos + if (playing) now - at else 0

    /** Never the url: its token opens the cast. */
    override fun toString() = "CastShown($channel, ready=$ready)"
}

private fun args(ask: JsonObject): Boolean {
    val port = ask.castNumber("port") ?: return false
    val title = ask.castText("title") ?: return false
    return port in 1..65535 && TOKEN.matches(ask.castText("token").orEmpty()) && title.isNotEmpty() &&
        title.toByteArray().size <= TITLE_MAX && ask.castText("kind") in KINDS
}

private fun castUrl(address: InetAddress, port: Long, token: String): String {
    val host = address.hostAddress.orEmpty()
    val shown = if (address is Inet6Address) "[${host.substringBefore('%')}]" else host
    return "http://$shown:$port/c/$token/media"
}

/** The service `cast` (C9), as gd_cast.c: this phone casts, or is cast to. Safe from any thread. */
class CastService(
    context: Context, dial: (NearbyDevice, JsonObject, Any, (NearbyChannel?, String) -> Unit) -> String?,
    private val paired: (String) -> Boolean, private val friend: (String) -> Boolean,
    /** When a cast from here begins or ends. */
    private val changed: () -> Unit,
    private val device: (String) -> NearbyDevice? = { null }
) : NearbyServiceHandler {
    override val name = CAST_SERVICE
    override val requiresFast: Boolean = true

    private val stateNow = MutableStateFlow(CastState())
    val state: StateFlow<CastState> = stateNow.asStateFlow()

    private val shownNow = MutableStateFlow(emptyList<CastShown>())
    val shown: StateFlow<List<CastShown>> = shownNow.asStateFlow()

    private val lines = ConcurrentHashMap<String, NearbyChannel>()
    private val expected = ConcurrentHashMap<String, Long>()
    private val sending = CastSending(context, dial, ::publish)

    init {
        castSweep(context)
    }

    private fun publish(next: CastState) {
        val was = stateNow.value.active
        stateNow.value = next
        if (was != next.active) changed()
    }

    /* ---- the source side ---- */

    /** Returns what is wrong when nothing can be started. */
    fun start(devices: List<NearbyDevice>, what: CastWhat): String? = sending.start(devices, what)

    /** Casts a file of a shared folder to the device that asked; false when that cannot start, and then [stream] stays open. */
    fun playShared(peer: String, stream: InputStream, size: Long, name: String): Boolean {
        val to = device(peer) ?: return false
        return sending.start(listOf(to), CastWhat.Shared(stream, size, name)) == null
    }

    /** A share changed: a cast that came from one ends. */
    fun endShared() {
        sending.endShared()
    }

    fun add(device: NearbyDevice): String? = sending.add(device)

    fun drop(id: String) = sending.drop(id)

    fun command(what: String, pos: Long = 0) = sending.command(what, pos)

    fun stop() = sending.command("stop", 0)

    /* ---- the receiving side ---- */

    /** Lets one cast of this device in within 30 s without a question. */
    fun expect(deviceId: String) {
        expected[deviceId] = castNow() + EXPECT_MS
    }

    private fun isExpected(id: String) = (expected[id] ?: 0) > castNow()

    /** How the player of [channel] is: `loading|playing|paused|ended|format|lost`. */
    fun report(channel: String, at: String, pos: Long, dur: Long) {
        lines[channel]?.send(buildJsonObject {
            put("t", "state")
            put("at", at)
            put("pos", pos)
            if (dur > 0) put("dur", dur)
        })
    }

    fun ask(channel: String, what: String, pos: Long = 0) {
        lines[channel]?.send(buildJsonObject {
            put("t", "cmd")
            put("do", what)
            put("pos", pos)
        })
    }

    fun stopShown(channel: String) {
        lines[channel]?.let {
            it.send(buildJsonObject { put("t", "bye") })
            it.close("ended")
        }
    }

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict = when {
        ask.relation == NearbyRelation.STRANGER -> NearbyVerdict.TurnAway("unpaired")
        !args(ask.args) -> NearbyVerdict.TurnAway("invalid")
        shownNow.value.size >= SHOWN_MAX -> NearbyVerdict.TurnAway("full")
        isExpected(ask.id) || ask.relation == NearbyRelation.OWN -> NearbyVerdict.LetIn()
        else -> NearbyVerdict.AskOwner
    }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        if (!channel.incoming) return sending.opened(channel, ask)
        if (!args(ask.args)) return channel.close("invalid")
        // Checked again: the owner may have changed their mind since judge().
        val still = if (ask.relation == NearbyRelation.OWN) paired(ask.id) else friend(ask.id)
        if (!still) return channel.close("permission")
        // The address is the one of this connection, never one from the message.
        val address = channel.peerAddress ?: return channel.close("unavailable")
        expected.remove(ask.id)
        lines[channel.id] = channel
        val entry = CastShown(
            channel.id, ask.id, ask.name, ask.args.castText("title").orEmpty(), ask.args.castText("kind").orEmpty(),
            ask.args.castText("mime").orEmpty(), ask.args.castFlag("live") == true,
            castUrl(address, ask.args.castNumber("port") ?: 0, ask.args.castText("token").orEmpty())
        )
        shownNow.update { it + entry }
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (kind != NearbyPacket.JSON) return
        val message = runCatching { Json.parseToJsonElement(String(data)) }.getOrNull() as? JsonObject ?: return
        if (!channel.incoming) return sending.packet(channel, message)
        if (message.castText("t") != "clock") return
        shownNow.update { list ->
            list.map {
                if (it.channel != channel.id) it else it.copy(
                    ready = true, playing = message.castFlag("playing") == true,
                    pos = message.castNumber("pos") ?: 0, dur = message.castNumber("dur") ?: 0, at = castNow()
                )
            }
        }
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        if (!channel.incoming) return sending.closed(channel, reason)
        lines.remove(channel.id)
        shownNow.update { list -> list.filterNot { it.channel == channel.id } }
    }
}
