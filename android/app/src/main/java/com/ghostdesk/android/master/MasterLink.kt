package com.ghostdesk.android.master

import com.ghostdesk.android.reach.RelayClient
import java.util.Base64
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put

/* Handshake, enter, ping and message framing for one master/server WebSocket (R16, R22, R23). */

internal const val MASTER_HANDSHAKE_MS = 5_000L
internal const val MASTER_SILENT_MS = 45_000L

internal interface MasterTransport {
    val url: String
    val open: Boolean
    fun start()
    fun reconnect()
    fun close()
    fun send(text: ByteArray): Boolean
    fun ping()
}

internal class RelayMasterTransport(private val client: RelayClient) : MasterTransport {
    override val url: String get() = client.url
    override val open: Boolean get() = client.open
    override fun start() = client.start()
    override fun reconnect() = client.reconnect()
    override fun close() = client.close()
    override fun send(text: ByteArray): Boolean = client.send(text)
    override fun ping() = client.ping()
}

internal typealias MasterTransportMaker = (
    url: String,
    pingMs: () -> Long,
    opened: () -> Unit,
    message: (ByteArray) -> Unit,
    changed: () -> Unit
) -> MasterTransport

internal enum class LoginState { HELLO, PROVE, ENTER, READY, DENIED, FAILED }

internal fun isHex64(s: String): Boolean =
    s.length == 64 && s.all { it in '0'..'9' || it in 'a'..'f' }

internal fun buildHello(): String = """{"type":"hello","v":1}"""

/** Signs the id from OUR list, never the nonce's `master` field (R16). */
internal fun buildProve(
    deviceId: String,
    publicKeySpki: ByteArray,
    sign: (ByteArray) -> ByteArray?,
    listId: String,
    nonce: String
): String? {
    if (!isHex64(nonce) || publicKeySpki.size < 65) return null
    val point = publicKeySpki.copyOfRange(publicKeySpki.size - 65, publicKeySpki.size)
    if (point[0] != 0x04.toByte()) return null
    val toSign = "lightsout-master-v1\n$listId\n$nonce".toByteArray(Charsets.UTF_8)
    val sig = runCatching { sign(toSign) }.getOrNull() ?: return null
    if (sig.isEmpty()) return null
    val enc = Base64.getEncoder()
    return buildJsonObject {
        put("type", "prove")
        put("device", deviceId)
        put("key", enc.encodeToString(point))
        put("sig", enc.encodeToString(sig))
    }.toString()
}

internal fun buildEnter(code: String): String? {
    if (code.isEmpty() || code.length > SERVER_CODE_MAX) return null
    return buildJsonObject {
        put("type", "enter")
        put("code", code)
    }.toString()
}

internal fun buildListen(keyHex: String): String? {
    if (!isHex64(keyHex)) return null
    return buildJsonObject {
        put("type", "listen")
        put("keys", buildJsonArray { add(JsonPrimitive(keyHex)) })
    }.toString()
}

internal fun buildPost(toHex: String, data: ByteArray): String? {
    if (!isHex64(toHex) || data.isEmpty() || data.size > 4096) return null
    return buildJsonObject {
        put("type", "post")
        put("to", toHex)
        put("data", Base64.getEncoder().encodeToString(data))
    }.toString()
}

internal fun buildDirectory(place: Pair<Int, Int>?): String = buildJsonObject {
    put("type", "directory")
    if (place != null) {
        put("lat", place.first)
        put("lon", place.second)
    }
}.toString()

internal fun buildProbe(nodeId: String, n: Int): String = buildJsonObject {
    put("type", "probe")
    put("node_id", nodeId)
    put("n", n)
}.toString()

internal fun buildTurn(nodeId: String): String = buildJsonObject {
    put("type", "turn")
    put("node_id", nodeId)
}.toString()

internal fun buildPeopleSet(own: List<String>, friends: List<String>): String = buildJsonObject {
    put("type", "people_set")
    put("own", buildJsonArray { own.take(64).forEach { add(JsonPrimitive(it)) } })
    put("friends", buildJsonArray { friends.take(512).forEach { add(JsonPrimitive(it)) } })
}.toString()

internal fun decodePostData(b64: String): ByteArray? {
    if (b64.isEmpty() || b64.length > 5600 || b64.length % 4 != 0) return null
    val pad = (if (b64.endsWith("=")) 1 else 0) + (if (b64.endsWith("==")) 1 else 0)
    val expected = (b64.length / 4) * 3 - pad
    if (expected !in 1..4096) return null
    val raw = runCatching { Base64.getDecoder().decode(b64) }.getOrNull() ?: return null
    return if (raw.size in 1..4096) raw else null
}

/** One connection to a master or extra server. Driven on the owner thread. */
internal class MasterLink(
    val entry: MasterEntry,
    private val deviceId: String,
    private val publicKeySpki: ByteArray,
    private val sign: (ByteArray) -> ByteArray?,
    private val enterCode: () -> String,
    private val pingMs: () -> Long,
    private val maker: MasterTransportMaker,
    private val onEvent: (MasterLink, Event) -> Unit,
    private val clock: () -> Long = { System.nanoTime() / 1_000_000 }
) {
    sealed class Event {
        data object Welcome : Event()
        data class Denied(val reason: String) : Event()
        data object Failed : Event()
        data class Message(val type: String, val json: JsonObject, val raw: String) : Event()
    }

    var state = LoginState.HELLO
        private set
    var role = ""
        private set
    var region = entry.region
        private set
    var openSeen = false
        private set
    var featPost = false
        private set
    var featWss = false
        private set
    var featLimits = false
        private set
    var beganMs = 0L
        private set
    var heardMs = 0L
        private set
    var welcomeMs = 0L
        private set
    var pingedMs = 0L
        private set

    val ready: Boolean get() = state == LoginState.READY
    private var transport: MasterTransport? = null

    fun start(nowMs: Long) {
        beganMs = nowMs
        heardMs = nowMs
        pingedMs = nowMs
        state = LoginState.HELLO
        val made = maker(
            entry.signalUrl, pingMs,
            { onOpen(clock()) },
            { bytes -> onText(bytes, clock()) },
            { onChanged() }
        )
        transport = made
        made.start()
    }

    fun close() {
        transport?.close()
        transport = null
    }

    fun reconnect() {
        transport?.reconnect()
    }

    fun send(json: String): Boolean = transport?.send(json.toByteArray(Charsets.UTF_8)) == true

    fun sendPing(nowMs: Long) {
        if (!ready) return
        pingedMs = nowMs
        if (!send("""{"type":"ping"}""")) transport?.ping()
    }

    fun isOpen(): Boolean = transport?.open == true

    fun onOpen(nowMs: Long) {
        openSeen = true
        beganMs = nowMs
        heardMs = nowMs
        state = LoginState.HELLO
        send(buildHello())
    }

    private fun onChanged() {
        if (openSeen && transport?.open == false && state != LoginState.DENIED) {
            onEvent(this, Event.Failed)
        }
    }

    fun onText(bytes: ByteArray, nowMs: Long = System.nanoTime() / 1_000_000) {
        heardMs = nowMs
        val raw = String(bytes, Charsets.UTF_8)
        val obj = runCatching { Json.parseToJsonElement(raw) as? JsonObject }.getOrNull() ?: return
        val type = obj["type"]?.jsonPrimitive?.content.orEmpty()
        if (type.isEmpty()) return
        if (!ready) {
            when {
                type == "nonce" && state == LoginState.HELLO -> {
                    val nonce = obj["nonce"]?.jsonPrimitive?.content.orEmpty()
                    val prove = buildProve(deviceId, publicKeySpki, sign, entry.id, nonce)
                    if (prove == null) {
                        state = LoginState.FAILED
                        onEvent(this, Event.Failed)
                        return
                    }
                    state = LoginState.PROVE
                    send(prove)
                    val code = enterCode()
                    if (code.isNotEmpty()) {
                        buildEnter(code)?.let {
                            state = LoginState.ENTER
                            send(it)
                        }
                    }
                }
                type == "welcome" && (state == LoginState.PROVE || state == LoginState.ENTER) -> {
                    role = obj["role"]?.jsonPrimitive?.content.orEmpty()
                    val reg = obj["region"]?.jsonPrimitive?.content.orEmpty()
                    if (isMasterSlug(reg)) region = reg
                    val feats = obj["features"] as? JsonArray
                    feats?.forEach {
                        when (it.jsonPrimitive.content) {
                            "post" -> featPost = true
                            "wss" -> featWss = true
                            "limits" -> featLimits = true
                        }
                    }
                    val open = obj["open"]?.jsonPrimitive?.booleanOrNull ?: false
                    if (open && region.isEmpty()) region = entry.region
                    state = LoginState.READY
                    welcomeMs = nowMs
                    pingedMs = nowMs
                    onEvent(this, Event.Welcome)
                }
                type == "error" -> {
                    val err = obj["error"]?.jsonPrimitive?.content.orEmpty()
                    if (err == "not allowed") {
                        state = LoginState.DENIED
                        onEvent(this, Event.Denied(err))
                    } else {
                        state = LoginState.FAILED
                        onEvent(this, Event.Failed)
                    }
                }
            }
            return
        }
        onEvent(this, Event.Message(type, obj, raw))
    }
}
