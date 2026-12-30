package com.ghostdesk.android.reach

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.master.MasterHub
import com.ghostdesk.android.master.MasterState
import com.ghostdesk.android.master.RelayLimit
import com.ghostdesk.android.master.masterPlan
import java.io.File
import java.net.DatagramSocket
import java.security.SecureRandom
import java.util.concurrent.FutureTask
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/* Reached over the Internet (contracts R6, R8 step 3, R3 (c)), as linux/src/net/: the switch, the one thread with
 * the UDP socket and `lo_net_t`, the relays, publishing and mail. While the switch is off there is no thread, no
 * socket, no name lookup and no packet. */

internal const val NET_KNOCK = 20445
internal const val NET_MAIL = 4455
/** The largest sealed job that goes through a relay (R8). */
internal const val NET_MAIL_MAX = 45 * 1024 - 41 - 65

private const val STUN_EVERY_MS = 25_000L
private const val PUBLISH_EVERY_MS = 45 * 60_000L
private const val PUBLISH_AFTER_MS = 5_000L
private const val NODES_SAVE_MS = 5 * 60_000L
private const val KNOCK_ITEM_MS = 60_000L
private const val KNOCK_ITEM = -1L
private const val KNOCKED_MS = 120_000L


internal class NetHub(
    val host: NetHost, private val networks: NetNetworks,
    relay: NetRelayMaker =
        { url, ping, opened, message, changed -> RelayClient(url, ping, opened, message, changed) }
) : NetCallbacks {
    private val queue = LinkedBlockingQueue<Runnable>()
    private val random = SecureRandom()
    private var worker: Thread? = null
    @Volatile
    private var foreground = false

    @Volatile
    private var running = false

    val stateNow = MutableStateFlow(NetState())
    val state: StateFlow<NetState> = stateNow.asStateFlow()
    private val _relayLimit = MutableStateFlow(RelayLimit())
    val relayLimit: StateFlow<RelayLimit> = _relayLimit.asStateFlow()
    private val knockedAt = HashMap<String, Long>() // the net thread's
    private val knockedNow = MutableStateFlow(emptySet<String>())

    /** Devices that answered a knock in the last two minutes although no way to them was found. */
    val knocked: StateFlow<Set<String>> = knockedNow.asStateFlow()
    internal fun answered(id: String) { knockedAt[id] = clock() }
    private fun seeKnocked() {
        knockedAt.values.removeAll { clock() - it > KNOCKED_MS }
        knockedNow.value = knockedAt.keys.filter { id -> links.all.none { !it.dead && it.stream != 0L && it.id == id } }.toSet()
    }

    /* All that follows is the net thread's. */
    var net = 0L
        private set
    private var socket: NetSocket? = null
    val port: Int? get() = socket?.port
    private var unwatch: (() -> Unit)? = null
    private var wifi = true
    private var metered = false
    private var bind: (DatagramSocket) -> Unit = {}
    var plan = NetPlan(false)
        private set
    var own: ReachNative.FindKeys? = null
        private set
    val wire = NetWire(this, host, relay)
    val masters = MasterHub(
        host = host,
        postToOwner = ::post,
        sendUdp = { to, data -> socket?.send(to, data) },
        onPosted = { data -> post { if (net != 0L) own?.let { people.heard(data, it, clock()) } } },
        ownKeyHex = { own?.nostrPublic?.joinToString("") { "%02x".format(it.toInt() and 0xFF) } },
        builtinJson = host::builtinMasters,
        zonesTable = host::zones
    )
    val masterState: StateFlow<MasterState> get() = masters.state
    val active: Boolean get() = net != 0L
    private var ownUser = ""
    var sinceMs = 0L
        private set
    private var stunMs = 0L
    private var publishMs = 0L
    private var stunAsked = false
    private var knockItemMs = 0L
    private var nodesMs = 0L
    private var addressMs = 0L
    private var pingedMs = 0L
    var addresses = emptyList<ByteArray>()
        private set

    val links = NetLinks(this) { post {} }
    private val people = NetPeople(this, host)
    internal val relay = NetRelay(object : NetRelayNative {
        override fun relaySet(slot: Int, server: ByteArray, tunnel: Boolean, user: String, pass: String) =
            net != 0L && ReachNative.relaySet(net, this@NetHub, slot, server, tunnel, user.toByteArray(), pass.toByteArray())
        override fun relayDrop(slot: Int) { if (net != 0L) ReachNative.relayDrop(net, this@NetHub, slot) }
        override fun relayAt(slot: Int) = if (net != 0L) ReachNative.relayAt(net, slot) else null
        override fun relayAllow(peer: ByteArray) { if (net != 0L) ReachNative.relayAllow(net, peer) }
        override fun tunnelInput(slot: Int, data: ByteArray, nowMs: Long) {
            if (net != 0L) ReachNative.tunnelInput(net, this@NetHub, slot, data, nowMs)
        }
        override fun streamWaySlot(stream: Long) = if (net != 0L) ReachNative.streamWaySlot(net, stream) else -1
    }, ::post, ::clock, pingMs = { plan.pingMs }).also {
        masters.onLimit = { lim ->
            _relayLimit.value = lim
            post { if (net != 0L) it.onLimit(lim, clock()) }
        }
    }

    /* ---- the switch; any thread ---- */

    private fun wanted() = running && host.enabled() && host.user().isNotEmpty()

    /** [foreground]: the app is on screen; [running]: it is, or receives in the background. */
    fun update(foreground: Boolean, running: Boolean) {
        this.foreground = foreground
        this.running = running
        synchronized(this) {
            if (worker == null && !wanted()) {
                stateNow.value = NetState(host.enabled(), if (host.enabled()) "offline" else "off", relayList = netRelayList(host))
                return
            }
            if (worker == null) worker = thread(name = "net", isDaemon = true) { loop() }
        }
        post {}
    }

    fun online(): Boolean = wanted()

    /** The met address ("ip:port") and creation time of a living link with [id], if any. */
    fun way(id: String): Pair<String, Long>? = onThread {
        links.all.firstOrNull { !it.dead && it.stream != 0L && it.id == id && it.found != null }?.let { l ->
            val at = netSocketAddress(l.found!!)
            "${at.address.hostAddress}:${at.port}" to l.madeMs
        }
    }

    fun post(task: () -> Unit) {
        queue.add(Runnable(task))
    }

    /** Runs [task] on the net thread and waits a little; null while off. */
    fun <T> onThread(task: () -> T): T? {
        if (synchronized(this) { worker } == null) return null
        val future = FutureTask { if (net != 0L) task() else null }
        queue.add(future)
        return runCatching { future.get(3, TimeUnit.SECONDS) }.getOrNull()
    }

    fun later(ms: Long, task: () -> Unit) {
        val of = net
        thread(name = "net-later", isDaemon = true) {
            Thread.sleep(ms)
            post { if (net == of && net != 0L) task() }
        }
    }

    private fun loop() {
        var waitMs = 0L
        while (true) {
            try {
                queue.poll(waitMs, TimeUnit.MILLISECONDS)?.run()
                while (true) queue.poll()?.run() ?: break
                waitMs = step()
                if (waitMs < 0) synchronized(this) {
                    if (queue.isEmpty() && !wanted()) {
                        worker = null
                        return
                    }
                    waitMs = 1_000
                }
            } catch (e: Exception) {
                AppLog.w("Internet", "Reaching over the internet failed: ${e.javaClass.simpleName}")
                waitMs = 1_000
            }
        }
    }

    fun clock() = System.nanoTime() / 1_000_000

    /** One round; how long to wait, or -1 while off. */
    private fun step(): Long {
        val next = netPlan(foreground, wifi, metered, wanted() && ReachNative.available)
        if (!next.on || host.user() != ownUser || net != 0L && host.relayList() != wire.list) deactivate()
        if (!next.on) {
            publishState()
            return -1
        }
        if (net == 0L && !activate()) return 2_000
        val now = clock()
        if (next != plan) replan(next)
        tick(now)
        links.pump(net, now, ::hand)
        val due = ReachNative.netTick(net, this, clock()) - clock()
        publishState()
        return if (links.all.isNotEmpty()) due.coerceIn(1, 200) else if (foreground) due.coerceIn(1, 1_000) else 5_000
    }

    /* ---- on and off ---- */

    private fun activate(): Boolean {
        val user = host.user()
        val keys = netKeys(user, host.id()) ?: return false
        val made = ReachNative.netNew(host.testServers != null)
        if (made == 0L) return false
        net = made
        own = keys
        ownUser = user
        wire.start()
        val now = clock()
        masters.start(now)
        sinceMs = now
        stunMs = 0
        publishMs = now + PUBLISH_AFTER_MS
        stunAsked = false
        knockItemMs = now + 5_000
        nodesMs = now + NODES_SAVE_MS
        addressMs = 0
        pingedMs = now
        plan = NetPlan(false)
        openSocket()
        unwatch = networks.watch { wifi, metered, bind -> post { network(wifi, metered, bind) } }
        AppLog.i("Internet", "on")
        return true
    }

    private fun deactivate() {
        ownUser = ""
        if (net == 0L) return
        wire.saveNodes(ReachNative.netDhtGood(net))
        people.clear()
        relay.stop(keepRefused = false)
        links.clear(net)
        wire.stop()
        masters.stop()
        unwatch?.invoke()
        unwatch = null
        socket?.close()
        socket = null
        ReachNative.netFree(net)
        net = 0
        own?.let { ReachNative.wipe(it.f); ReachNative.wipe(it.signSeed); ReachNative.wipe(it.seal); ReachNative.wipe(it.nostrSecret) }
        own = null
        plan = NetPlan(false)
        _relayLimit.value = RelayLimit()
        AppLog.i("Internet", "off")
    }

    private fun openSocket() {
        socket?.close()
        val of = net
        socket = NetSocket(bind) { from, data ->
            post {
                if (net == of && net != 0L) {
                    val now = clock()
                    relay.udpIn(from)
                    if (!masters.onUdp(from, data, now)) ReachNative.netInput(net, this, from, data, now)
                }
            }
        }
    }

    private fun network(wifi: Boolean, metered: Boolean, bind: (DatagramSocket) -> Unit) {
        this.wifi = wifi
        this.metered = metered
        this.bind = bind
        if (net == 0L) return
        openSocket()
        val now = clock()
        stunMs = 0
        publishMs = now + PUBLISH_AFTER_MS
        stunAsked = false
        addressMs = 0
        relay.networkChanged()
        for (link in links.all.toList()) {
            if (link.stream != 0L && link.peerMany) ReachNative.streamWays(net, this, link.stream, null, null)
            else if (link.stream != 0L) links.drop(net, link)
        }
        people.networkChanged()
        wire.reconnect()
        masters.reconnect()
    }

    private fun replan(next: NetPlan) {
        plan = next
        wire.follow(next)
    }

    /** A start server or saved node. */
    fun server(at: ByteArray, stun: Boolean) {
        if (net == 0L) return
        if (stun) {
            ReachNative.netStunServer(net, at)
            stunMs = 0
        } else ReachNative.netDhtAdd(net, this, at)
    }

    /* ---- the clock ---- */

    private fun tick(now: Long) {
        if (now >= addressMs) {
            addressMs = now + 3_000
            addresses = netOwnAddresses()
        }
        if (plan.dht && now >= stunMs) {
            stunMs = now + STUN_EVERY_MS
            ReachNative.netStunAsk(net, this)
        }
        people.tick(plan, now, sinceMs, wire.resolving == 0 && now - sinceMs > 1_000, wire.open > 0, masters.connected())
        seeKnocked()
        masters.tick(masterPlan(foreground, wifi, metered, plan.on), now)
        relay.tick(now, links.all, { masters.turnCredentials(now) }, { masters.wantTurn(now) }, people::sendWays, masters::forgetTurn)
        if (plan.publish && now >= publishMs) {
            if (!plan.dht && !stunAsked) { // in the background the address is asked for just before
                stunAsked = true
                ReachNative.netStunAsk(net, this)
                publishMs = now + PUBLISH_AFTER_MS
            } else {
                stunAsked = false
                publishMs = now + PUBLISH_EVERY_MS
                publish()
            }
        }
        if (plan.knockItem && now >= knockItemMs) {
            knockItemMs = now + KNOCK_ITEM_MS
            own?.let { lookUp(it.signPublic, "knock", KNOCK_ITEM) }
        }
        if (plan.dht && now >= nodesMs) {
            nodesMs = now + NODES_SAVE_MS
            wire.saveNodes(ReachNative.netDhtGood(net))
        }
        if (now - pingedMs >= plan.pingMs) {
            pingedMs = now
            wire.ping()
        }
        wire.send(now)
    }

    /* ---- what NetPeople uses ---- */

    /** True when our outside address was unknown and is asked for now. */
    fun askOutside(): Boolean {
        if (foreground && ReachNative.netOutside(net) != null) return false
        wire.stun()
        ReachNative.netStunAsk(net, this)
        return true
    }

    fun post(kind: Int, to: ByteArray, data: ByteArray) {
        wire.post(kind, to, data, clock())
        if (kind == NET_KNOCK) masters.post(to, data)
    }

    fun heard(sealed: ByteArray, keys: ReachNative.FindKeys) = people.heard(sealed, keys, clock())

    /* ---- mail ---- */

    /** Sends a sealed job to these devices through the relays. False when none can be written to now. */
    fun mail(job: String, devices: List<String>, data: ByteArray): Boolean = wire.mail(job, devices, data)

    /** Something waits for this device or person: knock. False when it cannot be looked for. */
    fun want(id: String): Boolean = wanted() && onThread { people.want(id, clock()) } == true

    /** A search by hand; [done] gets who was found, or null and why not, on another thread. */
    fun find(user: String, code: String, done: (NetFound?, String) -> Unit) = find(user, code, null, NET_FIND_MS, done)

    /** With what a code of R13 says of the device, and at most [ms] long. */
    fun find(user: String, code: String, first: NetRecord?, ms: Long, done: (NetFound?, String) -> Unit) =
        netFind(this, host, people, user, code, first, ms, done)

    /** For our code of R13: our public address, and up to two nodes with theirs. Not on the net thread. */
    fun invitePlaces(): Pair<ByteArray?, List<Pair<String, ByteArray?>>> {
        val nodes = host.nodes().take(2)
        return onThread { ReachNative.netOutside(net) to nodes.map { it to people.publicAddress(it) } }
            ?: (null to nodes.map { it to null })
    }

    /* ---- streams ---- */

    private fun hand(link: NetLink, stream: java.net.Socket) {
        host.met(link.id)
        if (link.knocker) host.link(link.id, link.name.ifEmpty { link.user }, link.user, stream)
        else host.incoming(stream, link.id)
    }

    /* ---- the callbacks of the C side, all inside a call of the net thread ---- */

    internal fun relayReady(): Boolean = relay.ready()
    internal fun relayWaiting(): Boolean = relay.waiting(masters.hasTurnRelay())
    internal fun relayNeed() = relay.need(clock())
    internal fun relayAddr(): ByteArray? = relay.addr()
    internal fun relayAllow(eps: List<ByteArray>) = relay.allowEps(eps, host.testServers != null)

    override fun send(to: ByteArray, data: ByteArray) {
        relay.udpOut(to)
        socket?.send(to, data)
    }

    override fun unixTime(): Long = System.currentTimeMillis() / 1000

    override fun outside() {
        if (plan.publish && !stunAsked) publishMs = clock() + PUBLISH_AFTER_MS
        for (link in links.all) { // a direct way may work now
            if (!link.dead && link.stream != 0L && link.peerMany) ReachNative.streamWays(net, this, link.stream, null, null)
        }
    }

    override fun dhtDone(token: Long, value: ByteArray?) {
        if (token != KNOCK_ITEM) people.lookedUp(token, value, clock())
        else if (value != null) own?.let { people.heard(value, it, clock()) }
    }

    override fun met(token: Long, found: ByteArray?, slot: Int) = links.met(net, token, found, slot)

    override fun ended(token: Long) = links.ended(token)

    override fun relay(slot: Int, event: Int, code: Int) {
        relay.onEvent(slot, event, code, clock())
        if (event == LO_RELAY_READY) people.relayReady()
    }

    override fun tunnel(slot: Int, data: ByteArray) = relay.onTunnelOut(slot, data)

    override fun wantWay(token: Long) {
        if (links.wantWay(token, clock())) relay.other(clock())
    }

    override fun sign(message: ByteArray): ByteArray? = runCatching { host.sign(message) }.getOrNull()

    override fun check(id: ByteArray, key: ByteArray, message: ByteArray, signature: ByteArray): Boolean =
        netCheck(String(id), key, message, signature)

}

