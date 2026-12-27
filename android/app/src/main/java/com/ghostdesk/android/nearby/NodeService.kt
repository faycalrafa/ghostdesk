package com.ghostdesk.android.nearby

import java.io.ByteArrayOutputStream
import java.security.KeyFactory
import java.security.MessageDigest
import java.security.Signature
import java.security.spec.X509EncodedKeySpec
import java.util.Base64
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

internal const val NODE_SERVICE = "node"
private const val NODE_DATA = 0x90
private const val CHUNK = 65536
private const val DATA_MAX = 1_200_000 // as GD_NODE_DATA_MAX
private const val GIVES_MAX = 64
private const val NODES_MAX = 3
private const val TX_MS = 30_000L

/** SubjectPublicKeyInfo of an uncompressed P-256 point, up to the point. */
private val SPKI = "3059301306072a8648ce3d020106082a8648ce3d030107034200".let { hex ->
    ByteArray(hex.length / 2) { hex.substring(2 * it, 2 * it + 2).toInt(16).toByte() }
}

/** The device key, with which `done` is signed. */
class NodeKey(val publicKey: () -> ByteArray, val sign: (ByteArray) -> ByteArray)

private fun doneText(job: String, at: Long) = "lightsout-done-v1\n$job\n$at".toByteArray()

private fun deviceId(spki: ByteArray) = MessageDigest.getInstance("SHA-256").digest(spki).copyOf(16)
    .joinToString("") { "%02x".format(it.toInt() and 0xFF) }

/** The device whose key signed this `done`, or null when it is none. */
internal fun nodeDoneBy(d: JsonObject): Pair<String, String>? = runCatching {
    fun text(key: String) = (d[key] as JsonPrimitive).also { require(it.isString) }.content
    val job = text("job")
    val by = text("by")
    val spki = SPKI + Base64.getDecoder().decode(text("key"))
    if (spki.size != SPKI.size + 65 || deviceId(spki) != by) return null
    val at = (d["at"] as JsonPrimitive).longOrNull ?: return null
    val right = Signature.getInstance("SHA256withECDSA").run {
        initVerify(KeyFactory.getInstance("EC").generatePublic(X509EncodedKeySpec(spki)))
        update(doneText(job, at))
        verify(Base64.getDecoder().decode(text("sig")))
    }
    (job to by).takeIf { right }
}.getOrNull()

/**
 * The service `node` as a phone speaks it (R7): a phone is never a node. It gives sealed jobs to the nodes in reach and
 * takes the ones for itself. Safe from any thread; the three hooks are called without its lock.
 */
class NodeService(
    private val services: NearbyServices, private val ownId: () -> String, private val key: NodeKey,
    private val clock: () -> Long = ::nearbyClock
) : NearbyServiceHandler {
    override val name = NODE_SERVICE
    override val quietMs = 15_000L
    override val requiresFast = true // a job may be larger than what Bluetooth queues

    /** A job for this phone: true once it is taken, and then `done` is given. */
    var receive: ((job: String, data: ByteArray) -> Boolean)? = null

    /** A node keeps a job given here. */
    var kept: (String) -> Unit = {}

    /** The receiver of a job given here has it. */
    var done: (String) -> Unit = {}

    private class Give(val to: List<String>, val till: Long, val data: ByteArray) {
        val asked = mutableListOf<String>()
        val sent = mutableSetOf<String>()
    }

    private class Link(val channel: NearbyChannel) {
        /** Our `put` that waits for its answer. */
        var tx = ""
        var txAt = 0L

        /** A `put` coming in. */
        var job = ""
        var mine = false
        var size = 0
        var rx: ByteArrayOutputStream? = null
    }

    /* All guarded by this. */
    private val gives = LinkedHashMap<String, Give>()
    private val links = HashMap<NearbyChannel, Link>()
    private val nodes = HashMap<String, NearbyRelation>()
    private val opening = HashSet<String>()
    private var devices = emptyMap<String, NearbyDevice>()

    private fun args() = buildJsonObject { put("v", 1); put("node", false) }

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict =
        if ((ask.args["v"] as? JsonPrimitive)?.longOrNull == 1L) NearbyVerdict.LetIn(args())
        else NearbyVerdict.TurnAway("invalid")

    override fun answerArgs(ask: NearbyServiceAsk): JsonObject = args()

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        val theirs = if (channel.incoming) ask.args else ask.accepted
        val node = (theirs["node"] as? JsonPrimitive)?.booleanOrNull == true
        synchronized(this) {
            val link = Link(channel)
            links[channel] = link
            if (!channel.incoming) opening.remove(channel.peer)
            if (node) nodes[channel.peer] = ask.relation else nodes.remove(channel.peer)
            assign()
            pump(link)
        }
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        synchronized(this) {
            val link = links.remove(channel) ?: return
            // What was on its way goes again.
            gives[link.tx]?.sent?.remove(channel.peer)
        }
    }

    /** Hands a sealed job to at most 3 nodes in reach, own first. False when it is too large or 64 wait. */
    fun give(job: String, to: List<String>, till: Long, data: ByteArray): Boolean {
        if (to.isEmpty() || to.size > GIVES_MAX || data.isEmpty() || data.size > DATA_MAX) return false
        synchronized(this) {
            if (job !in gives && gives.size >= GIVES_MAX) return false
            gives[job] = Give(to, till, data)
        }
        pump()
        return true
    }

    /** Only these still wait; the others are dropped. */
    fun retain(jobs: Set<String>) {
        synchronized(this) { gives.keys.retainAll(jobs) }
    }

    fun devicesChanged(list: List<NearbyDevice>) {
        synchronized(this) { devices = list.associateBy { it.id } }
        pump()
    }

    /** Sends what it can over the open channels, and opens those that are needed. */
    fun pump() {
        val open = synchronized(this) {
            val now = System.currentTimeMillis() / 1000
            gives.values.removeAll { it.till <= now }
            assign()
            links.values.toList().forEach(::pump)
            val linked = links.keys.map { it.peer }.toSet()
            nodes.keys.filter { id ->
                id !in linked && gives.values.any { id in it.asked && id !in it.sent }
            }.mapNotNull { devices[it] }.filter { opening.add(it.id) }
        }
        for (device in open) {
            val problem = services.open(device, NODE_SERVICE, args()) { channel, _ ->
                if (channel == null) synchronized(this) { opening.remove(device.id) }
            }
            if (problem != null) synchronized(this) { opening.remove(device.id) }
        }
    }

    /** At most 3 nodes for each job: own ones first, then friends', then others. */
    private fun assign() {
        val reach = nodes.filterKeys { it in devices }.entries.sortedByDescending { it.value.ordinal }.map { it.key }
        for (give in gives.values) {
            for (id in reach) if (give.asked.size < NODES_MAX && id !in give.asked) give.asked.add(id)
        }
    }

    /** One `put` at a time on each channel. */
    private fun pump(link: Link) {
        if (link.tx.isNotEmpty() && clock() - link.txAt < TX_MS) return
        link.tx = ""
        val peer = link.channel.peer
        if (peer !in nodes || !link.channel.open.value) return
        val (job, give) = gives.entries.firstOrNull { peer in it.value.asked && peer !in it.value.sent }
            ?.let { it.key to it.value } ?: return
        give.sent.add(peer)
        var ok = link.channel.send(buildJsonObject {
            put("t", "put")
            put("job", job)
            put("to", buildJsonArray { give.to.forEach { add(JsonPrimitive(it)) } })
            put("till", give.till)
            put("size", give.data.size)
        })
        var at = 0
        while (ok && at < give.data.size) {
            ok = link.channel.send(NODE_DATA, give.data.copyOfRange(at, minOf(at + CHUNK, give.data.size)))
            at += CHUNK
        }
        if (ok) ok = link.channel.send(buildJsonObject { put("t", "end"); put("job", job) })
        if (!ok) return
        link.tx = job
        link.txAt = clock()
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (kind == NODE_DATA) {
            synchronized(this) {
                val link = links[channel] ?: return
                val rx = link.rx ?: return
                if (data.size <= link.size - rx.size()) rx.write(data)
            }
            return
        }
        if (kind != NearbyPacket.JSON) return
        val m = runCatching { Json.parseToJsonElement(String(data)) as JsonObject }.getOrNull() ?: return
        fun text(key: String) = (m[key] as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()
        val job = text("job")
        when (text("t")) {
            "put" -> coming(channel, job, m)
            "end" -> arrived(channel, job)
            "kept", "no" -> {
                val news = synchronized(this) {
                    val link = links[channel]?.takeIf { it.tx == job && job.isNotEmpty() } ?: return
                    link.tx = ""
                    pump(link)
                    text("t") == "kept"
                }
                if (news) kept(job)
            }
            "done" -> ended(channel, m["list"] as? JsonArray)
            "have" -> ended(channel, m["done"] as? JsonArray)
        }
    }

    private fun coming(channel: NearbyChannel, job: String, m: JsonObject) {
        val size = (m["size"] as? JsonPrimitive)?.longOrNull ?: 0
        val to = (m["to"] as? JsonArray)?.map { (it as? JsonPrimitive)?.content.orEmpty() }.orEmpty()
        synchronized(this) {
            val link = links[channel] ?: return
            link.rx = null
            if (job.length != 64 || size !in 1..DATA_MAX) return
            link.job = job
            link.size = size.toInt()
            link.mine = ownId() in to
            link.rx = ByteArrayOutputStream()
        }
    }

    private fun arrived(channel: NearbyChannel, job: String) {
        val (whole, mine) = synchronized(this) {
            val link = links[channel] ?: return
            val rx = link.rx?.takeIf { link.job == job && it.size() == link.size } ?: return
            link.rx = null
            rx.toByteArray() to link.mine
        }
        val take = receive
        if (!mine || take == null) return refuse(channel, job, "off")
        // Not taken: said as a refusal, so that no node forgets the job for a broken copy.
        if (!take(job, whole)) return refuse(channel, job, "limit")
        channel.send(buildJsonObject {
            put("t", "done")
            put("list", buildJsonArray { add(doneOf(job)) })
        })
    }

    private fun refuse(channel: NearbyChannel, job: String, why: String) {
        channel.send(buildJsonObject { put("t", "no"); put("job", job); put("why", why) })
    }

    /** That this phone has the job: also sent back through a relay. */
    internal fun doneOf(job: String): JsonObject {
        val at = System.currentTimeMillis() / 1000
        val spki = key.publicKey()
        return buildJsonObject {
            put("job", job)
            put("by", deviceId(spki))
            put("key", Base64.getEncoder().encodeToString(spki.copyOfRange(spki.size - 65, spki.size)))
            put("at", at)
            put("sig", Base64.getEncoder().encodeToString(key.sign(doneText(job, at))))
        }
    }

    private fun ended(channel: NearbyChannel, list: JsonArray?) {
        val over = mutableListOf<String>()
        synchronized(this) {
            val link = links[channel] ?: return
            for (entry in list.orEmpty().take(200)) {
                val (job, by) = (entry as? JsonObject)?.let(::nodeDoneBy) ?: continue
                if (link.tx == job) link.tx = ""
                if (gives[job]?.to?.contains(by) != true) continue // not one of its receivers
                gives.remove(job)
                over.add(job)
            }
            pump(link)
        }
        over.forEach(done)
    }
}
