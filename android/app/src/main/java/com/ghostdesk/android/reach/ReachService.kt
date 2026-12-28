package com.ghostdesk.android.reach

import com.ghostdesk.android.call.CallDatagrams
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbySubnet
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.ReachDial
import com.ghostdesk.android.nearby.isNearbyAddress
import com.ghostdesk.android.nearby.nearbyClock
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyName
import com.ghostdesk.android.nearby.nearbyUser
import java.net.Socket
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

private const val CLAIMS_MAX = 64
private const val NODES_MAX = 4
private const val PROVE_AGAIN_MS = 10_000L
private const val FIRST_DELAY_MS = 5_000L
private const val LONGEST_DELAY_MS = 300_000L
private const val STABLE_MS = 60_000L
private const val DIAL_MS = 10_000L

private fun JsonObject.text(key: String): String = (get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()
private fun JsonObject.number(key: String): Long = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull ?: 0
private fun JsonObject.flag(key: String): Boolean = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.booleanOrNull == true

/**
 * The service `reach`: other connections carried inside one that is open. A phone never passes on, so it is no node
 * and lists nobody. Any thread.
 */
internal class ReachService(
    private val ownId: () -> String,
    private val everyone: () -> Boolean,
    private val trusts: (String) -> Boolean,
    private val friend: (String) -> Boolean,
    /** Whether devices are being looked for now. */
    private val active: () -> Boolean,
    private val devices: () -> List<NearbyDevice>,
    private val outer: () -> List<NearbySubnet>,
    /** Asks for a channel; false when nothing was started. [failed] is told when it does not open. */
    private val open: (NearbyDevice, JsonObject, failed: () -> Unit) -> Boolean,
    /** A stream that somebody opened to this phone, with the id it claims to come from. */
    private val incoming: (Socket, String) -> Unit,
    /** Asks who is at the far end of a stream; null unless it proved the key of that id. */
    private val hello: (Socket, String) -> NearbyHello?,
    private val clock: () -> Long = ::nearbyClock,
    private val onDevices: (List<NearbyDevice>) -> Unit
) : NearbyServiceHandler, ReachDial, CallDatagrams {
    private class Want {
        var pending = false
        var nextMs: Long? = null
        var delayMs = 0L
    }

    /** Guards what follows, the links and their streams. */
    private val lock = Object()
    private val links = ArrayList<ReachLink>()
    private val wants = HashMap<String, Want>()
    private var shown = emptyList<NearbyDevice>()
    private val proving = AtomicBoolean()

    /** A stream over the Internet that we knocked for, until its channel is open. */
    private val given = HashMap<String, Socket>()

    /** Devices met over the Internet. */
    private val far = HashSet<String>()

    /** Told of every datagram for this phone, with who sent it. */
    var onDatagram: (String, ByteArray) -> Unit = { _, _ -> }

    override val name = REACH_SERVICE

    private fun args(): JsonObject = buildJsonObject { put("v", 1); put("node", false); put("all", everyone()) }

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict = when {
        ask.args.number("v") != 1L -> NearbyVerdict.TurnAway("invalid")
        !everyone() && ask.relation == NearbyRelation.STRANGER -> NearbyVerdict.TurnAway("hidden")
        else -> NearbyVerdict.LetIn(args())
    }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) = attach(
        ChannelWire(channel), ask.id, ask.name, ask.user, ask.type, channel.incoming,
        if (channel.incoming) ask.args else ask.accepted,
        // A stream passed on never carries `reach`, so one that does came over the Internet. The side that
        // opened it sees the stream's loopback address.
        if (channel.incoming) ask.overReach else !ask.overBluetooth && channel.peerAddress?.isLoopbackAddress == true
    )

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) = packet(ChannelWire(channel), kind, data)

    override fun onClose(channel: NearbyChannel, reason: String) = closed(ChannelWire(channel), channel.peer, channel.incoming)

    /* ---- over the Internet ---- */

    /** A stream to [id] that this phone knocked for (R6): the channel is opened over it. */
    fun link(id: String, name: String, user: String, socket: Socket) {
        val old = synchronized(lock) { if (linkTo(id) != null) socket else given.put(id, socket) }
        old?.close()
        if (old === socket) return
        val device = NearbyDevice(id, name, "desktop", listOf(NearbyRoute.reach(wan = true)), user = user)
        val dropped = { synchronized(lock) { given.remove(id, socket) }; socket.close() }
        if (!open(device, args(), dropped)) dropped()
    }

    fun met(id: String) {
        synchronized(lock) { far.add(id) }
    }

    /** A stranger met over the Internet gets no list, gives none, and is in none when it asked. */
    private fun stranger(id: String) = id in far && !trusts(id) && !friend(id)

    /** Who has a channel here and is a node. */
    fun nodes(): List<String> = synchronized(lock) { links.filter { !it.dead && !it.dup && it.node }.map { it.device } }

    /* ---- channels ---- */

    private fun linkTo(device: String) = links.find { !it.dead && !it.dup && it.device == device }

    fun attach(
        wire: ReachWire, id: String, name: String, user: String, type: String, incoming: Boolean, theirs: JsonObject,
        wan: Boolean = false
    ) {
        synchronized(lock) {
            val link = ReachLink(lock, wire, id, name, user, type, incoming, theirs.flag("node"), clock())
            link.wan = wan
            // One channel for each pair: the one opened by the smaller id stays.
            linkTo(id)?.let { old ->
                val smallerIsUs = ownId() < id
                val out = if (old.incoming == incoming) old else if (incoming == smallerIsUs) link else old
                out.dup = true
                out.wire.close("ended")
            }
            links.add(link)
            publish()
        }
    }

    fun closed(wire: ReachWire, device: String, incoming: Boolean) = synchronized(lock) {
        val link = links.find { it.wire == wire }
        if (!incoming) {
            val want = wants.getOrPut(device, ::Want)
            if (link?.dup == true) want.pending = false
            else later(want, link != null && clock() - link.openedMs >= STABLE_MS)
        }
        if (link != null) {
            links.remove(link)
            link.end()
            publish()
        }
    }

    fun packet(wire: ReachWire, kind: Int, data: ByteArray) {
        if (kind == REACH_DATA) return data(wire, data)
        if (kind == REACH_DGRAM) return datagram(wire, data)
        if (kind != REACH_JSON) return
        val message = runCatching { Json.parseToJsonElement(String(data)) as? JsonObject }.getOrNull() ?: return
        var give: Pair<Socket, String>? = null
        synchronized(lock) {
            val link = links.find { it.wire == wire } ?: return
            val type = message.text("t")
            if (type == "list") {
                if (stranger(link.device)) return
                take(link, message["devices"] as? JsonArray ?: return)
                return publish()
            }
            val s = message.number("s")
            if (s !in 1..0xFFFF_FFFFL) return
            if (type == "open") give = opened(link, s, message.text("to"), message.text("from"))
            else {
                val stream = link.streams[s] ?: return
                when (type) {
                    "more" -> stream.unconfirmed = maxOf(0, stream.unconfirmed - message.number("n").coerceIn(0, REACH_WINDOW.toLong()).toInt())
                    "ok" -> stream.open = true
                    "shut" -> stream.gone = true
                }
                lock.notifyAll()
            }
        }
        give?.let { (socket, from) -> incoming(socket, from) }
    }

    private fun data(wire: ReachWire, data: ByteArray) = synchronized(lock) {
        if (data.size <= 4 || data.size - 4 > REACH_CHUNK) return@synchronized
        var s = 0L
        for (i in 0..3) s = s shl 8 or (data[i].toLong() and 0xFF)
        val stream = links.find { it.wire == wire }?.streams?.get(s) ?: return@synchronized
        if (stream.open && !stream.gone && !stream.put(data.copyOfRange(4, data.size))) stream.drop("limit")
    }

    /** The other side opens a stream. With `to` it wants to be passed on, which a phone never does. */
    private fun opened(link: ReachLink, s: Long, to: String, from: String): Pair<Socket, String>? {
        if (s <= link.peerS || s % 2 == link.nextS % 2) {
            link.say("shut", s) { put("why", "ended") }
            return null
        }
        link.peerS = s
        if (to.isNotEmpty() || link.streams.size >= REACH_STREAMS_MAX) {
            link.say("shut", s) { put("why", "limit") }
            return null
        }
        val stream = ReachStream(link, s).also {
            it.open = true
            it.peer = from.ifEmpty { link.device }
        }
        link.streams[s] = stream
        link.say("ok", s)
        return stream.socket to from.ifEmpty { link.device }
    }

    private fun take(link: ReachLink, devices: JsonArray) {
        val before = link.claims.associateBy { it.id }
        link.claims = devices.take(CLAIMS_MAX).mapNotNull { element ->
            val fields = element as? JsonObject ?: return@mapNotNull null
            val id = fields.text("id")
            if (nearbyCode(id) == null || id == ownId()) return@mapNotNull null
            val user = nearbyUser(fields.text("user")).orEmpty()
            val type = if (fields.text("type") == "phone") "phone" else "desktop"
            ReachClaim(id, nearbyName(fields.text("name")), user, type, fields.flag("node")).also { claim ->
                before[id]?.let { old ->
                    claim.proved = old.proved
                    claim.triedMs = old.triedMs
                    if (old.proved) { claim.name = old.name; claim.user = old.user; claim.type = old.type }
                }
            }
        }.distinctBy { it.id }
    }

    /* ---- streams that we open ---- */

    /** A socket whose bytes reach the device [id]: over its own channel when [via] is empty, else passed on by [via]. */
    override fun dial(via: String, id: String): Socket? =
        synchronized(lock) { if (via.isEmpty()) given.remove(id) else null } ?: openStream(via, id)?.socket

    private fun openStream(via: String, id: String): ReachStream? = synchronized(lock) {
        val link = linkTo(via.ifEmpty { id }) ?: return null
        if (link.streams.size >= REACH_STREAMS_MAX) return null
        val stream = ReachStream(link, link.nextS)
        link.nextS += 2
        stream.peer = id
        link.streams[stream.s] = stream
        link.say("open", stream.s) { if (via.isNotEmpty()) put("to", id) }
        val end = nearbyClock() + DIAL_MS
        while (!stream.open && !stream.gone) {
            val left = end - nearbyClock()
            if (left <= 0) break
            lock.wait(left)
        }
        if (stream.open && !link.dead) return stream
        stream.drop()
        null
    }

    /* ---- datagrams, for a call ---- */

    private fun datagram(wire: ReachWire, data: ByteArray) {
        if (data.size <= 4 || data.size - 4 > REACH_DGRAM_MAX) return
        var s = 0L
        for (i in 0..3) s = s shl 8 or (data[i].toLong() and 0xFF)
        val from = synchronized(lock) {
            val stream = links.find { it.wire == wire }?.streams?.get(s)?.takeIf { it.open && !it.gone } ?: return
            // The first one: what waits there for TLS ends.
            if (!stream.dgram) stream.carryDatagrams()
            stream.peer
        }
        onDatagram(from, data.copyOfRange(4, data.size))
    }

    /** On the stream this side opened, else on the other's. */
    override fun send(to: String, data: ByteArray): Boolean = synchronized(lock) {
        if (data.isEmpty() || data.size > REACH_DGRAM_MAX) return false
        val found = links.filter { !it.dead }
            .flatMap { link -> link.streams.values.filter { it.dgram && !it.gone && it.peer == to }.map { link to it } }
        val (link, stream) = found.find { (link, stream) -> stream.s % 2 == link.nextS % 2 } ?: found.firstOrNull() ?: return false
        val frame = ByteArray(4 + data.size)
        for (i in 0..3) frame[i] = (stream.s ushr (24 - 8 * i)).toByte()
        data.copyInto(frame, 4)
        link.wire.send(REACH_DGRAM, frame)
        true
    }

    /** A stream of its own for datagrams. Blocks. */
    override fun open(to: String): Boolean {
        val via = synchronized(lock) {
            if (linkTo(to) != null) "" else links.find { link -> !link.dead && link.claims.any { it.id == to && it.proved } }?.device.orEmpty()
        }
        val stream = openStream(via, to) ?: return false
        stream.carryDatagrams()
        return true
    }

    override fun close(to: String) {
        synchronized(lock) {
            links.flatMap { link -> link.streams.values.filter { it.dgram && it.peer == to } }.forEach { it.drop() }
        }
    }

    /* ---- who to open a channel to, and who is listed ---- */

    /** Call now and then. */
    fun tick() {
        synchronized(lock) { if (far.isNotEmpty()) publish() } // a stranger may have become a friend
        if (!active()) return
        openWanted()
        prove()
    }

    /** (a) devices reached in an outer network, (b) up to four nodes, own ones first. */
    private fun openWanted() {
        val nets = outer()
        val near = devices().filter { device ->
            device.routes.any { it.kind < NearbyRouteKind.REACH }
        }.sortedBy { if (trusts(it.id)) 0 else if (friend(it.id)) 1 else 2 }
        var nodes = 0
        for (device in near) {
            val want = synchronized(lock) {
                val link = linkTo(device.id)
                val node = link?.node == true || links.any { l -> l.claims.any { it.node && it.id == device.id } }
                val take = node && nodes < NODES_MAX
                if (take) nodes++
                val behind = device.routes.any { it.kind == NearbyRouteKind.LAN && isNearbyAddress(it.address, nets) && !it.address.isLoopbackAddress }
                if (link != null || !behind && !take) null
                else wants.getOrPut(device.id, ::Want).takeIf { w -> !w.pending && w.nextMs.let { it == null || clock() >= it } }
                    ?.also { it.pending = true }
            } ?: continue
            if (!open(device, args()) { synchronized(lock) { later(want, false) } }) synchronized(lock) { later(want, false) }
        }
    }

    /** A channel ended or did not open: 5, 10, 20 ... 300 s. */
    private fun later(want: Want, stable: Boolean) {
        want.pending = false
        want.delayMs = if (stable || want.delayMs == 0L) FIRST_DELAY_MS else minOf(want.delayMs * 2, LONGEST_DELAY_MS)
        want.nextMs = clock() + want.delayMs
    }

    /** Says hello to one claimed device through who claims it. */
    private fun prove() {
        if (!proving.compareAndSet(false, true)) return
        val next = synchronized(lock) {
            val now = clock()
            links.filter { !it.dead && !it.dup }.firstNotNullOfOrNull { link ->
                link.claims.find { c ->
                    !c.proved && linkTo(c.id) == null && c.triedMs.let { it == null || now - it >= PROVE_AGAIN_MS }
                }?.let { link.device to it.also { c -> c.triedMs = now } }
            }
        } ?: return proving.set(false)
        thread(name = "nearby-reach", isDaemon = true) {
            try {
                val (via, claim) = next
                val socket = dial(via, claim.id) ?: return@thread
                val said = try { hello(socket, claim.id) } finally { socket.close() } ?: return@thread
                synchronized(lock) {
                    // Its own words, with its key; the list may have been sent again meanwhile.
                    linkTo(via)?.claims?.find { it.id == claim.id }?.let {
                        it.proved = true
                        it.name = said.name
                        it.user = said.user
                        it.type = said.device
                    }
                    publish()
                }
            } finally {
                proving.set(false)
            }
        }
    }

    /** The devices with the route `reach`: the own channel first, else who passes on to it. */
    private fun publish() {
        val found = LinkedHashMap<String, NearbyDevice>()
        val live = links.filter { !it.dead && !it.dup && !(it.incoming && stranger(it.device)) }
        for (l in live) found.getOrPut(l.device) { NearbyDevice(l.device, l.name, l.type, listOf(NearbyRoute.reach(wan = l.wan)), user = l.user) }
        for (l in live) for (c in l.claims) if (c.proved) found.getOrPut(c.id) {
            NearbyDevice(c.id, c.name, c.type, listOf(NearbyRoute.reach(l.device, l.name)), user = c.user)
        }
        val list = found.values.toList()
        if (list == shown) return
        shown = list
        onDevices(list)
    }
}
