package com.ghostdesk.android.reach

import com.ghostdesk.android.data.NearbyWho
import java.io.File
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.security.SecureRandom
import kotlin.concurrent.thread
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject

/* The relays, the start servers and what goes through a relay, as linux/src/net/gd_net_send.c. Only on the net
 * thread, but [mail] and the two hooks of the app. */

private val RELAYS = listOf("wss://relay.damus.io", "wss://nos.lol", "wss://relay.primal.net", "wss://nostr.mom", "wss://offchain.pub")
private const val SERVERS = "dht=router.bittorrent.com:6881,dht.transmissionbt.com:6881,dht.libtorrent.org:25401;" +
    "stun=stun.cloudflare.com:3478,stun.l.google.com:19302"
private const val OUTBOX_MS = 60_000L
private const val OUTBOX_MAX = 16
private const val SEEN_MAX = 64
private const val DAY_S = 24 * 3600L

internal typealias NetRelayMaker = (String, () -> Long, (RelayClient) -> Unit, (ByteArray) -> Unit, () -> Unit) -> RelayClient

/** The relays of the settings, or the usual ones. */
internal fun netRelayList(host: NetHost): List<String> = host.relayList().ifEmpty { RELAYS }

internal class NetWire(private val hub: NetHub, private val host: NetHost, private val relay: NetRelayMaker) {
    private class Post(val kind: Int, val to: ByteArray, val data: ByteArray, val madeMs: Long)

    private val random = SecureRandom()
    private val worker by lazy {
        java.util.concurrent.Executors.newSingleThreadExecutor { Thread(it, "net-mail").apply { isDaemon = true } }
    }
    private val relays = ArrayList<RelayClient>()
    private var urls = emptyList<String>()
    private var booted = false
    private var stunNamed = false
    private var session = 0
    private val outbox = ArrayList<Post>()
    private val seen = ArrayDeque<String>()
    private var mailSeen = 0L

    var resolving = 0
        private set

    val open: Int get() = relays.count { it.open }

    /** The list it was made with: another one starts over. */
    var list = emptyList<String>()
        private set

    fun start() {
        list = host.relayList()
        val own = list.ifEmpty { if (host.testServers != null) emptyList() else RELAYS }
        urls = own.filter(::netRelayUrl)
        mailSeen = runCatching { File(host.dir, "internet-mail").readText().trim().toLong() }.getOrDefault(0)
    }

    fun stop() {
        session++
        relays.forEach { it.close() }
        relays.clear()
        outbox.clear()
        booted = false
        stunNamed = false
        resolving = 0
    }

    fun reconnect() = relays.forEach { it.reconnect() }
    fun ping() = relays.forEach { it.ping() }

    /** As many relays as the plan allows, and the start servers once they are needed. */
    fun follow(plan: NetPlan) {
        val count = minOf(plan.relays, urls.size)
        while (relays.size > count) relays.removeAt(relays.size - 1).close()
        val of = session
        while (relays.size < count) {
            relays.add(
                relay(urls[relays.size], { hub.plan.pingMs }, { client -> hub.post { if (session == of) subscribe(client) } },
                    { text -> hub.post { if (session == of) message(text) } }, { hub.post {} }).also { it.start() }
            )
        }
        if (plan.dht || plan.publish) {
            stun()
            if (!booted) {
                booted = true
                resolve("dht=")
                runCatching { File(host.dir, "dht-nodes").readLines() }.getOrDefault(emptyList()).take(64).forEach(::addNode)
            }
        }
    }

    fun stun() {
        if (stunNamed) return
        stunNamed = true
        resolve("stun=")
    }

    /** Names are looked up away from the net thread. */
    private fun resolve(group: String) {
        val of = session
        val servers = (host.testServers ?: SERVERS).split(';').firstOrNull { it.startsWith(group) }?.substring(group.length)
        for (one in servers?.split(',').orEmpty()) {
            resolving++
            thread(name = "net-name", isDaemon = true) {
                val at = named(one)
                hub.post {
                    if (session != of) return@post
                    resolving--
                    if (at != null) hub.server(at, stun = group == "stun=")
                }
            }
        }
    }

    private fun named(hostPort: String): ByteArray? = runCatching {
        val ip = InetAddress.getAllByName(hostPort.substringBeforeLast(':')).first { it is Inet4Address }
        netAddress(InetSocketAddress(ip, hostPort.substringAfterLast(':').toInt()))
    }.getOrNull()

    private fun addNode(line: String) {
        if (line.any { it !in "0123456789.:" }) return // numbers only: nothing is looked up
        named(line)?.let { hub.server(it, stun = false) }
    }

    fun saveNodes(good: ByteArray) {
        if (good.isEmpty()) return
        val text = (0 until good.size / 6).joinToString("") {
            val at = netSocketAddress(good, it * 6)
            "${at.address.hostAddress}:${at.port}\n"
        }
        runCatching { host.dir.mkdirs(); File(host.dir, "dht-nodes").writeText(text) }
    }

    fun post(kind: Int, to: ByteArray, data: ByteArray, now: Long) {
        if (outbox.size < OUTBOX_MAX) outbox.add(Post(kind, to, data, now))
    }

    /** Each queued item as one event to every open relay. */
    fun send(now: Long) {
        val ready = relays.filter { it.open }
        val each = outbox.iterator()
        for (item in each) {
            val limit = if (item.kind == NET_MAIL) OUTBOX_MS else OUTBOX_MS / 4 // a knock ages
            if (ready.isEmpty()) {
                if (now - item.madeMs >= limit) each.remove()
                continue
            }
            val at = hub.unixTime()
            val event = ReachNative.nostrEvent(
                ByteArray(64).also(random::nextBytes), item.kind, at, item.to, if (item.kind == NET_MAIL) at + 7 * DAY_S else 0, item.data
            )
            if (event != null) ready.forEach { it.send(event) }
            each.remove()
        }
    }

    private fun subscribe(client: RelayClient) {
        val keys = hub.own ?: return
        val now = hub.unixTime()
        val since = if (mailSeen != 0L) mailSeen - 2 * DAY_S else now - 7 * DAY_S
        ReachNative.nostrReq(keys.nostrPublic, now, since)?.let { client.send(it) }
    }

    private fun message(text: ByteArray) {
        val keys = hub.own ?: return
        val event = ReachNative.nostrRead(text) ?: return
        val head = java.nio.ByteBuffer.wrap(event)
        val kind = head.int
        val created = head.long
        if (!event.copyOfRange(12, 44).contentEquals(keys.nostrPublic)) return
        val content = event.copyOfRange(108, event.size)
        if (kind == NET_KNOCK) return hub.heard(content, keys)
        val id = String(event, 44, 64)
        if (kind != NET_MAIL || id in seen) return
        seen.addLast(id)
        if (seen.size > SEEN_MAX) seen.removeFirst()
        mailed(ReachNative.open(keys.seal, content) ?: return)
        if (created <= hub.unixTime() + 600 && created > mailSeen) {
            mailSeen = created
            runCatching { host.dir.mkdirs(); File(host.dir, "internet-mail").writeText("$created") }
        }
    }

    /** `'J'` ‖ 64 hex digits of the job ‖ sealed job, or `'D'` ‖ one `done`. */
    private fun mailed(plain: ByteArray) {
        if (plain.size > 65 && plain[0] == 'J'.code.toByte()) {
            val job = String(plain, 1, 64)
            val data = plain.copyOfRange(65, plain.size)
            worker.execute {
                val (writers, done) = runCatching { host.received(job, data) }.getOrNull() ?: return@execute
                hub.post {
                    val listed = host.listed().map { it.id }.toSet()
                    // A channel tells it itself.
                    if (hub.active && writers.none { it in listed }) postDevices(writers, "D$done".toByteArray())
                }
            }
        } else if (plain.size > 1 && plain[0] == 'D'.code.toByte()) {
            val json = runCatching { Json.parseToJsonElement(String(plain, 1, plain.size - 1)) as? JsonObject }.getOrNull() ?: return
            worker.execute { runCatching { host.done(json) } }
        }
    }

    private fun postDevices(devices: List<String>, plain: ByteArray): Boolean {
        if (relays.none { it.open }) return false
        var any = false
        for (id in devices) {
            val known = host.known().find { it.id == id } ?: continue
            val keys = netKeys(known.user, id) ?: continue
            val sealed = ReachNative.seal(keys.seal, ByteArray(24).also(random::nextBytes), plain) ?: continue
            post(NET_MAIL, keys.nostrPublic, sealed, hub.clock())
            any = true
        }
        return any
    }

    /** Sends a sealed job to these devices through the relays. False when none can be written to now. */
    fun mail(job: String, devices: List<String>, data: ByteArray): Boolean =
        job.length == 64 && data.isNotEmpty() && data.size <= NET_MAIL_MAX &&
            hub.onThread { postDevices(devices, "J$job".toByteArray() + data) } == true
}

/* ---- what NetHub gives to the C side: records, DHT items, its addresses and its state ---- */

private const val OFFLINE_MS = 15_000L

internal fun NetHub.endpoints(): List<ByteArray> {
    val port = port ?: return emptyList()
    val outside = ReachNative.netOutside(net)
    val rel = relayAddr()
    val local = addresses.filter { outside == null || !it.contentEquals(outside.copyOf(4)) }
        .map { it + byteArrayOf((port ushr 8).toByte(), port.toByte()) }
    val base = (listOfNotNull(outside) + local).take(6)
    return if (rel == null) base else base.take(5) + listOf(rel)
}

internal fun NetHub.meet(link: NetLink, peers: List<ByteArray>) = links.meet(net, link, peers)

internal fun NetHub.meetWays(link: NetLink, peers: List<ByteArray>) = links.meetWays(net, link, peers)

internal fun NetHub.seal(record: NetRecord, target: String?, key: ByteArray): ByteArray? = ReachNative.netRecordSeal(
    net, this, record.pack(), target?.toByteArray(), key, ByteArray(24).also(SecureRandom()::nextBytes)
)

internal fun NetHub.open(sealed: ByteArray, key: ByteArray, id: String?, knock: Boolean): NetRecord? = ReachNative.netRecordOpen(
    net, this, sealed, key, id?.toByteArray(), knock, if (knock) clock() else unixTime() * 1000
)?.let(NetRecord::unpack)

internal fun NetHub.put(seed: ByteArray, salt: String, value: ByteArray, seq: Long) {
    if (plan.dht || plan.publish) ReachNative.netDhtPut(net, this, seed, salt.toByteArray(), value, seq)
}

internal fun NetHub.lookUp(key: ByteArray, salt: String, token: Long): Boolean =
    ReachNative.netDhtGet(net, this, key, salt.toByteArray(), token)

/** The endpoint record (R6): our addresses and up to two nodes that we have a channel to. */
internal fun NetHub.publish() {
    val keys = own ?: return
    if (host.who() == NearbyWho.NOBODY) return
    val record = NetRecord(
        "", ByteArray(8), host.id(), host.publicKey().takeLast(65).toByteArray(), unixTime(), endpoints(),
        host.nodes().take(2), "", ""
    )
    val sealed = seal(record, null, keys.seal) ?: return
    put(keys.signSeed, "ep", sealed, record.at)
}

internal fun NetHub.publishState() {
    val relayList = netRelayList(host)
    if (net == 0L) {
        val on = host.enabled()
        stateNow.value = NetState(on, if (on) "offline" else "off", relayList = relayList)
        return
    }
    val open = wire.open
    val outside = ReachNative.netOutside(net)
    val good = ReachNative.netDhtGood(net).isNotEmpty()
    val there = outside != null || good || open > 0
    val nat = if (outside != null && addresses.any { it.contentEquals(outside.copyOf(4)) }) "open"
    else listOf("", "steady", "changing")[ReachNative.netNat(net).coerceIn(0, 2)]
    val name = if (there) "ready" else if (clock() - sinceMs < OFFLINE_MS) "starting" else "offline"
    stateNow.value = NetState(true, name, open, good, nat, relayList)
}
