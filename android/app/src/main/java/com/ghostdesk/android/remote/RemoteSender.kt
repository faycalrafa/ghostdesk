package com.ghostdesk.android.remote

import android.view.KeyEvent
import android.view.MotionEvent
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyVerdict
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

internal const val REMOTE_SERVICE = "remote"

/** The other device releases what is held after 1 s of silence. */
private const val HELD_REPEAT_MS = 250L

enum class RemotePhase { CONNECTING, OPEN, CLOSED }

data class RemoteState(
    val phase: RemotePhase = RemotePhase.CONNECTING,
    /** Why it is closed: a reason of the protocol. */
    val why: String = "",
    val text: Boolean = false,
    val pointer: Boolean = false,
    val nav: Boolean = false,
    val gamepad: Boolean = false,
    /** What must be switched on there: accessibility, bluetooth or uinput; empty for nothing. */
    val need: String = "",
    /** Characters the other device could not type. */
    val untyped: Long = 0
)

/** Where the screens send their input. */
interface RemoteOutput {
    val state: StateFlow<RemoteState>
    fun action(a: RemoteAction, down: Boolean)
    fun move(dx: Int, dy: Int)
    fun button(i: Int, down: Boolean)
    fun scroll(dx: Int, dy: Int)
    fun text(s: String)
    fun key(domCode: String, mods: Int, down: Boolean)

    /** Null takes the controller away. [type] is 1 Xbox, 2 PlayStation. */
    fun gamepad(s: ControllerSnapshot?, type: Int)
    fun close()
}

/** The phone's own volume keys and paired controllers, while a remote screen takes them. Main thread. */
object RemoteKeys {
    var volume: ((RemoteAction, Boolean) -> Unit)? = null

    /** True from these means the event was a controller's and went to the other device. */
    var padKey: ((KeyEvent) -> Boolean)? = null
    var padMotion: ((MotionEvent) -> Boolean)? = null
}

/** The service `remote` of this phone: what it asks of others here, what others ask of it in [target]. */
object RemoteLinks : NearbyServiceHandler {
    override val name = REMOTE_SERVICE

    /** Without it nobody is let in to control this phone. */
    var target: NearbyServiceHandler? = null

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict = target?.judge(ask) ?: NearbyVerdict.TurnAway("unavailable")

    override fun answerArgs(ask: NearbyServiceAsk) = target?.answerArgs(ask) ?: JsonObject(emptyMap())

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        if (channel.incoming) return target?.onOpen(channel, ask) ?: channel.close()
        (channel.tag as? RemoteNetworkOutput)?.opened(channel, ask.accepted) ?: channel.close()
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (channel.incoming) target?.onPacket(channel, kind, data)
        else if (kind == NearbyPacket.JSON) (channel.tag as? RemoteNetworkOutput)?.told(String(data))
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        if (channel.incoming) target?.onClose(channel, reason)
        else (channel.tag as? RemoteNetworkOutput)?.closed(reason)
    }
}

private val timer = ScheduledThreadPoolExecutor(1) { Thread(it, "remote-held").apply { isDaemon = true } }.apply {
    removeOnCancelPolicy = true
    setKeepAliveTime(10, TimeUnit.SECONDS)
    allowCoreThreadTimeOut(true)
}

/** Over a channel to [device], asked for at once. Safe from any thread. */
class RemoteNetworkOutput(services: NearbyServices, device: NearbyDevice, use: String = "remote") : RemoteOutput {
    private val now = MutableStateFlow(RemoteState())
    override val state: StateFlow<RemoteState> = now.asStateFlow()

    private val ticket = NearbyTicket()
    private var channel: NearbyChannel? = null
    private var done = false

    /** What is held: its packet to repeat, and the one that lets go. */
    private val held = LinkedHashMap<String, Pair<RemotePacket, RemotePacket>>()
    private var repeating: ScheduledFuture<*>? = null
    private var padType = 0
    private var seq = 0

    init {
        val problem = services.open(device, REMOTE_SERVICE, buildJsonObject { put("use", use) }, this, ticket) { open, why ->
            if (open == null) closed(why)
        }
        if (problem != null) closed("connection")
    }

    @Synchronized
    internal fun opened(next: NearbyChannel, accepted: JsonObject) {
        if (done) return next.close()
        channel = next
        fun can(key: String) = (accepted[key] as? JsonPrimitive)?.booleanOrNull == true
        now.value = RemoteState(
            RemotePhase.OPEN, text = can("text"), pointer = can("pointer"), nav = can("nav"), gamepad = can("gamepad")
        )
    }

    @Synchronized
    internal fun told(message: String) {
        val root = runCatching { Json.parseToJsonElement(message) as JsonObject }.getOrNull() ?: return
        fun field(key: String) = root[key] as? JsonPrimitive
        when (field("t")?.content) {
            "need" -> {
                val what = field("what")?.content
                if (what == "accessibility" || what == "bluetooth" || what == "uinput") now.value = now.value.copy(need = what)
            }
            "untyped" -> {
                val count = field("count")?.longOrNull ?: return
                if (count in 1..1024) now.value = now.value.copy(untyped = now.value.untyped + count)
            }
        }
    }

    @Synchronized
    internal fun closed(why: String) {
        channel = null
        held.clear()
        repeating?.cancel(false)
        repeating = null
        if (now.value.phase != RemotePhase.CLOSED) now.value = now.value.copy(phase = RemotePhase.CLOSED, why = why)
    }

    private fun send(packet: RemotePacket?) {
        if (packet != null) channel?.send(packet.kind, packet.data, packet.droppable)
    }

    private fun hold(name: String, down: Boolean, press: RemotePacket?, release: RemotePacket?) {
        if (press == null || release == null) return
        if (!down) {
            held.remove(name)
            return send(release)
        }
        if (channel == null) return
        held[name] = press to release
        send(press)
        if (repeating == null) {
            repeating = timer.scheduleWithFixedDelay(::repeat, HELD_REPEAT_MS, HELD_REPEAT_MS, TimeUnit.MILLISECONDS)
        }
    }

    @Synchronized
    private fun repeat() {
        held.values.forEach { send(it.first) }
        if (held.isEmpty()) {
            repeating?.cancel(false)
            repeating = null
        }
    }

    @Synchronized
    override fun action(a: RemoteAction, down: Boolean) {
        // Home is pressed once: each repeat would press it again.
        if (a == RemoteAction.HOME) return send(RemoteWire.action(a, down))
        hold("a${a.code}", down, RemoteWire.action(a, true), RemoteWire.action(a, false))
    }

    @Synchronized
    override fun move(dx: Int, dy: Int) = send(RemoteWire.move(dx, dy))

    @Synchronized
    override fun button(i: Int, down: Boolean) =
        hold("b$i", down, RemoteWire.button(i, true), RemoteWire.button(i, false))

    @Synchronized
    override fun scroll(dx: Int, dy: Int) = send(RemoteWire.scroll(dx, dy))

    /** A place on the other side's shared picture; a finger that is down is repeated where it is now. */
    @Synchronized
    fun point(phase: Int, x: Int, y: Int) {
        val up = RemoteWire.point(2, x, y)
        when (phase) {
            1 -> hold("p", true, RemoteWire.point(1, x, y), up)
            0 -> {
                if ("p" in held) held["p"] = RemoteWire.point(1, x, y) to up
                send(RemoteWire.point(0, x, y))
            }
            else -> {
                held.remove("p")
                send(up)
            }
        }
    }

    @Synchronized
    override fun text(s: String) = RemoteWire.text(s).forEach(::send)

    @Synchronized
    override fun key(domCode: String, mods: Int, down: Boolean) =
        hold("k$domCode", down, RemoteWire.key(domCode, mods, true), RemoteWire.key(domCode, mods, false))

    @Synchronized
    override fun gamepad(s: ControllerSnapshot?, type: Int) {
        if (channel == null) return
        if (s == null) {
            if (padType != 0) send(RemoteWire.padDisconnect())
            padType = 0
            return
        }
        if (type != padType) {
            padType = type
            send(RemoteWire.padConnect(type))
        }
        send(RemoteWire.padState(++seq, s))
    }

    override fun close() {
        val open = synchronized(this) {
            if (done) return
            done = true
            held.values.forEach { send(it.second) }
            held.clear()
            channel
        }
        // Cancelling may close a socket, which must not happen on the screen's thread.
        if (open != null) open.close() else timer.execute { ticket.cancel() }
        closed("ended")
    }
}
