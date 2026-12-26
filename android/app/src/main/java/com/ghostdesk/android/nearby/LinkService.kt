package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import java.net.InetAddress
import java.util.concurrent.Executors
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.add
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.put

/* As gd_link.c (B4): two devices that only share Bluetooth agree on a temporary direct Wi-Fi network. Whoever hosts
 * sends {"t":"net"} once the network is up; the other joins, reaches it and sends {"t":"up","ip","port"}; the host
 * answers {"t":"up"}. {"t":"fail","why"}: busy, denied, radio or timeout. */

const val LINK_SERVICE = "link"
private const val SETUP_MS = 30_000L
private const val ASK_MS = 75_000L // longer than any device waits for its owner
private const val IDLE_MS = 60_000L
private const val TICK_MS = 250L
private const val REACH_TRIES = 4

enum class LinkState { OFF, ASKING, STARTING, UP }

/** [why] is how the last one ended: busy, denied, radio, timeout or ended. */
data class LinkStatus(
    val state: LinkState = LinkState.OFF, val device: String = "", val name: String = "",
    val hosting: Boolean = false, val why: String = ""
)

private fun JsonObject.word(key: String): String = (this[key] as? JsonPrimitive)?.takeIf { it.isString }?.contentOrNull.orEmpty()

private fun JsonObject.portOf(key: String): Int = (this[key] as? JsonPrimitive)?.intOrNull ?: 0

/** Printable ASCII of a usable length. */
internal fun linkValid(ssid: String, pass: String) =
    ssid.length in 1..32 && pass.length in 8..63 && (ssid + pass).all { it.code in 0x20..0x7e }

class LinkService(
    private val radio: LinkRadio,
    /** Opens the channel; returns what is wrong when nothing can be started. */
    private val open: (deviceId: String, args: JsonObject, ticket: NearbyTicket, failed: (String) -> Unit) -> String?,
    /** The port this phone listens on; 0: none. */
    private val port: () -> Int,
    /** Dials the address and checks the id; returns this phone's address there, or null. */
    private val reach: (address: InetAddress, port: Int, id: String) -> InetAddress?,
    /** A transfer, folder, sound, camera or screen runs with the device. */
    private val busy: (String) -> Boolean,
    /** The direct route came or went. */
    private val changed: () -> Unit,
    private val clock: () -> Long = ::nearbyClock,
    private val setupMs: Long = SETUP_MS,
    private val idleMs: Long = IDLE_MS
) : NearbyServiceHandler {
    override val name = LINK_SERVICE

    private class Session(val gen: Long, val device: String, val asker: Boolean) {
        var name = ""
        var type = "desktop"
        var channel: NearbyChannel? = null
        val ticket = NearbyTicket()
        var hosting = false
        var joining = false
        var up = false
        var deadline = 0L
        var used = 0L
    }

    private val lock = Object()
    private var session: Session? = null
    private var count = 0L
    private var decided: Pair<String, Boolean>? = null

    /** One at a time, so that a network is given back before the next one is made. */
    private val wifi = Executors.newSingleThreadExecutor { Thread(it, "link-wifi").apply { isDaemon = true } }

    private val now = MutableStateFlow(LinkStatus())
    val status: StateFlow<LinkStatus> = now.asStateFlow()

    /** The device reached over the direct network, with that one route. */
    @Volatile
    var direct: NearbyDevice? = null
        private set

    /* ---- the session; with the lock held ---- */

    private fun publish(s: Session, state: LinkState) {
        now.value = LinkStatus(state, s.device, s.name, s.hosting)
    }

    private fun begin(device: String, asker: Boolean): Session? {
        if (session != null) return null
        val s = Session(++count, device, asker)
        s.deadline = clock() + if (asker) ASK_MS else setupMs
        session = s
        publish(s, if (asker) LinkState.ASKING else LinkState.STARTING)
        watch(s)
        return s
    }

    private fun end(s: Session, why: String, tell: Boolean = false) {
        if (session !== s) return
        session = null
        if (tell) s.channel?.send(buildJsonObject { put("t", "fail"); put("why", why) })
        s.channel?.close(why) ?: s.ticket.cancel()
        now.value = LinkStatus(device = s.device, name = s.name, hosting = s.hosting, why = why)
        val had = direct != null
        direct = null
        radio.cancel()
        wifi.execute { guarded { radio.close() } }
        if (had) thread(name = "link-changed", isDaemon = true) { changed() }
        lock.notifyAll()
    }

    private fun up(s: Session) {
        s.up = true
        s.used = clock()
        publish(s, LinkState.UP)
        lock.notifyAll()
    }

    private fun watch(s: Session) = thread(name = "link-watch", isDaemon = true) {
        while (true) {
            val check = synchronized(lock) {
                if (session !== s) return@thread
                if (!s.up && clock() >= s.deadline) end(s, "timeout", tell = true)
                s.up && s.hosting
            }
            if (check) {
                val running = busy(s.device)
                synchronized(lock) {
                    if (session !== s) return@thread
                    if (running) s.used = clock() else if (clock() - s.used >= idleMs) end(s, "ended")
                }
            }
            Thread.sleep(TICK_MS)
        }
    }

    private fun guarded(block: () -> Unit) = try {
        block()
    } catch (e: Exception) {
        AppLog.e("Nearby", "The direct network failed: ${e.javaClass.simpleName}")
    }

    /* ---- the asking side ---- */

    /** Brings up a direct route to the device; blocks until it is there or has failed. */
    fun ensureFast(deviceId: String): Boolean {
        if (!radio.canHost && !radio.canJoin) return false
        var started: Session? = null
        val s = synchronized(lock) {
            session?.takeIf { it.device == deviceId } ?: begin(deviceId, asker = true)?.also { started = it }
        } ?: return false
        started?.let { mine ->
            val args = buildJsonObject {
                put("op", "wifi")
                put("can", buildJsonArray {
                    if (radio.canHost) add("host")
                    if (radio.canJoin) add("join")
                })
                put("inuse", false)
            }
            val problem = open(deviceId, args, mine.ticket) { why -> synchronized(lock) { end(mine, refusal(why)) } }
            if (problem != null) synchronized(lock) { end(mine, "radio") }
        }
        synchronized(lock) {
            while (session === s && !s.up) lock.wait(TICK_MS)
            if (session !== s) return false
            s.used = clock()
            return true
        }
    }

    /** Ends the direct network. */
    fun cancel(): Unit = synchronized(lock) { session?.let { end(it, "ended") } ?: Unit }

    private fun refusal(why: String) = when (why) {
        "declined", "denied" -> "denied"
        "busy", "timeout" -> why
        else -> "radio"
    }

    /* ---- the service ---- */

    /** Whether this phone hosts: a computer hosts before a phone. Null when neither side can. */
    private fun hosts(ask: NearbyServiceAsk): Boolean? {
        val can = (ask.args["can"] as? JsonArray).orEmpty().mapNotNull { (it as? JsonPrimitive)?.contentOrNull }
        val host = radio.canHost && "join" in can
        val join = radio.canJoin && "host" in can
        return when {
            join && ask.type != "phone" -> false
            host -> true
            join -> false
            else -> null
        }
    }

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        if (ask.relation == NearbyRelation.STRANGER) return NearbyVerdict.TurnAway("unpaired")
        if (ask.args.word("op") != "wifi") return NearbyVerdict.TurnAway("invalid")
        synchronized(lock) {
            if (session != null) return NearbyVerdict.TurnAway("busy")
            val host = hosts(ask) ?: return NearbyVerdict.TurnAway("radio")
            decided = ask.id to host
            return NearbyVerdict.LetIn(buildJsonObject { put("role", if (host) "host" else "join") })
        }
    }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk): Unit = synchronized(lock) {
        val s = if (channel.incoming) begin(ask.id, asker = false)
        else session?.takeIf { it.asker && it.device == ask.id && it.channel == null }
        if (s == null) return channel.close("busy")
        s.channel = channel
        s.name = ask.name
        s.type = ask.type
        s.deadline = clock() + setupMs
        // "role" says what the asked device does.
        s.hosting = if (channel.incoming) decided?.takeIf { it.first == ask.id }?.second == true
        else ask.accepted.word("role") == "join"
        publish(s, LinkState.STARTING)
        if (s.hosting) open(s)
    }

    private fun open(s: Session) = wifi.execute {
        if (synchronized(lock) { session !== s }) return@execute
        var network: LinkHotspot? = null
        guarded { network = radio.host() }
        synchronized(lock) {
            if (session !== s) return@execute
            val own = port()
            val made = network
            if (made == null || own == 0) end(s, "radio", tell = true)
            else s.channel?.send(buildJsonObject { put("t", "net"); put("ssid", made.ssid); put("pass", made.pass); put("port", own) })
        }
    }

    private fun join(s: Session, ssid: String, pass: String, theirs: Int) = wifi.execute {
        if (synchronized(lock) { session !== s }) return@execute
        var gateway: InetAddress? = null
        guarded { gateway = radio.join(ssid, pass) }
        val own = gateway?.let { verify(s, it, theirs) }
        synchronized(lock) {
            if (session !== s) return@execute
            if (own == null) end(s, if (gateway == null) "radio" else "timeout", tell = true)
            else s.channel?.send(buildJsonObject {
                put("t", "up")
                put("ip", own.hostAddress.orEmpty())
                put("port", port())
            })
        }
    }

    /** Right after a network appears, the first try may be too early. */
    private fun verify(s: Session, address: InetAddress, theirs: Int): InetAddress? {
        for (attempt in 0 until REACH_TRIES) {
            if (attempt > 0) Thread.sleep(500)
            if (synchronized(lock) { session !== s }) return null
            var own: InetAddress? = null
            guarded { own = reach(address, theirs, s.device) }
            if (own != null) {
                synchronized(lock) {
                    if (session !== s) return null
                    val route = NearbyRoute(address, theirs, NearbyRouteKind.DIRECT)
                    direct = NearbyDevice(s.device, s.name, s.type, listOf(route))
                }
                changed()
                return own
            }
        }
        return null
    }

    /** The joiner says where it is. */
    private fun answered(s: Session, ip: String, theirs: Int) = wifi.execute {
        val address = ip.takeIf { it.isNotEmpty() && it.all { c -> c.isDigit() || c == '.' } }
            ?.let { runCatching { InetAddress.getByName(it) }.getOrNull() }
        val reached = address != null && theirs in 1..65535 && verify(s, address, theirs) != null
        synchronized(lock) {
            if (session !== s) return@execute
            // The side that asked needs the route; for the other one it is a gain.
            if (!reached && s.asker) end(s, "timeout", tell = true)
            else {
                s.channel?.send(buildJsonObject { put("t", "up") })
                up(s)
            }
        }
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (kind != NearbyPacket.JSON) return
        val root = runCatching {
            kotlinx.serialization.json.Json.parseToJsonElement(data.decodeToString()) as JsonObject
        }.getOrNull() ?: return
        synchronized(lock) {
            val s = session?.takeIf { it.channel === channel && !it.up } ?: return
            when (root.word("t")) {
                "net" -> if (!s.hosting && !s.joining) {
                    val ssid = root.word("ssid")
                    val pass = root.word("pass")
                    val theirs = root.portOf("port")
                    s.joining = true
                    if (linkValid(ssid, pass) && theirs in 1..65535) join(s, ssid, pass, theirs) else end(s, "radio", tell = true)
                }
                "up" -> if (s.hosting) answered(s, root.word("ip"), root.portOf("port")) else up(s)
                "fail" -> end(s, refusal(root.word("why")))
            }
        }
    }

    override fun onClose(channel: NearbyChannel, reason: String): Unit = synchronized(lock) {
        val s = session?.takeIf { it.channel === channel } ?: return
        s.channel = null
        end(s, if (s.up) "ended" else refusal(reason))
    }
}
