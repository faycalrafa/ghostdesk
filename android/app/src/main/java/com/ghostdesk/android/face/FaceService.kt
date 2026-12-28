package com.ghostdesk.android.face

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.PersonCard
import java.io.File
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

private const val SERVICE = "face"
private const val DATA = 0xA8
private const val QUIET_MS = 15_000L
private const val LOOK_MS = 5_000L
private const val AGAIN_MS = 24L * 3600 * 1000
private const val RETRY_MS = 60_000L
private val BROKE = setOf("connection", "quiet", "busy")

/** What the pictures ask about people, as `who` of gd_face.c. Called from any thread. */
internal interface FacePeople {
    /** Null without a person. */
    fun card(): PersonCard?
    fun sign(data: ByteArray): String?
    fun paired(device: String): Boolean

    /** The person of the friend with this device, "" when unknown; null for no friend. */
    fun friend(device: String): String?

    /** The persons of the friends. */
    fun friends(): Set<String>

    /** The conversation this device belongs to, and whether it is blocked. */
    fun contact(device: String): Pair<String, Boolean>?

    /** An accepted contact. */
    fun knows(device: String): Boolean
}

/** The pictures of the running app, for the screen; null before there is one. */
internal val faceShown = MutableStateFlow<FaceService?>(null)

/**
 * Profile pictures and the service `face` (icm/docs/reach.md, R14), with the rules of gd_face.c. [devices] are those in
 * reach now, none while nearby is off. Safe from any thread; [set], [clear] and [bitmap] read or write files.
 */
internal class FaceService(
    folder: File, private val services: NearbyServices, private val people: FacePeople,
    private val devices: () -> List<NearbyDevice>, lookMs: Long = LOOK_MS,
    private val clock: () -> Long = { System.currentTimeMillis() }
) : NearbyServiceHandler {
    /** One channel; only its own thread touches what changes. */
    private class Link(val device: String, val person: String, val mine: String, val have: String) {
        var expect = false
        var theirs: FaceHead? = null // while its picture is on the way
        var data = ByteArray(0)
        var got = 0
    }

    private class Peer(val person: String, val at: Long, val gen: Long)

    /** Guards the store; never held while the services or [people] are called. */
    private val lock = Any()
    private val store = FaceStore(folder)
    private val links = ConcurrentHashMap<String, Link>()
    private val peers = HashMap<String, Peer>() // guarded by itself

    @Volatile
    private var gen = 0L

    private val facesNow = MutableStateFlow(shown())

    /** person → sha, only those with a picture. */
    val faces: StateFlow<Map<String, String>> = facesNow.asStateFlow()

    private val worker = ScheduledThreadPoolExecutor(1) { Thread(it, "nearby-face").apply { isDaemon = true } }

    init {
        worker.scheduleWithFixedDelay(::tick, minOf(1_000L, lookMs), lookMs, TimeUnit.MILLISECONDS)
    }

    override val name = SERVICE
    override val quietMs = QUIET_MS

    fun stop() {
        worker.shutdownNow()
    }

    /** The own person id, "" without a person. */
    val own: String get() = people.card()?.id.orEmpty()

    fun read(person: String): ByteArray? = synchronized(lock) { store.read(person) }

    fun bitmap(person: String): Bitmap? =
        read(person)?.let { runCatching { BitmapFactory.decodeByteArray(it, 0, it.size) }.getOrNull() }

    /** Sets the own picture. Returns what is wrong, or null. */
    fun set(jpeg: ByteArray): String? =
        if (!faceJpegOk(jpeg)) "This picture cannot be used." else setOwn(jpeg)

    fun clear(): String? = setOwn(null)

    /** Signs and stores the own head; [jpeg] null: the picture is removed. */
    private fun setOwn(jpeg: ByteArray?): String? {
        val card = people.card() ?: return "This could not be saved."
        val sha = jpeg?.let(::faceDigest).orEmpty()
        synchronized(lock) {
            val old = store.find(card.id)?.head
            if (jpeg == null && old?.sha.isNullOrEmpty()) return null
            val at = maxOf(clock() / 1000, (old?.at ?: 0) + 1)
            val head = FaceHead.sign(card, sha, at, people::sign)
            if (head == null || !store.put(FaceEntry(head, own = true), jpeg)) return "This could not be saved."
        }
        changed(true)
        return null
    }

    private fun shown(): Map<String, String> =
        synchronized(lock) { store.entries.filter { it.head.sha.isNotEmpty() }.associate { it.head.person to it.head.sha } }

    /** After the store changed; without the lock. A new own picture is told to everybody again. */
    private fun changed(own: Boolean) {
        synchronized(lock) { facesNow.value = shown() }
        if (!own) return
        gen++
        if (!worker.isShutdown) worker.execute(::tick)
    }

    /* ---- who ---- */

    /** The person of a device of this relation, "" when unknown; or why nothing is said to it. */
    private fun who(device: String, relation: NearbyRelation): Pair<String, String?> {
        if (relation == NearbyRelation.OWN) return own to null
        val contact = people.contact(device)
        if (contact?.second == true) return "" to "hidden"
        if (relation == NearbyRelation.FRIEND) return people.friend(device).orEmpty() to null
        if (!people.knows(device)) return "" to "unpaired"
        return contact?.first.orEmpty() to null
    }

    /* ---- what is told and taken ---- */

    /** {"v":1,"head":H|null,"have":sha}, and the own and the held sha as said. */
    private fun offer(person: String): Triple<JsonObject, String, String> {
        val mine = own
        synchronized(lock) {
            val head = if (mine.isEmpty()) null else store.find(mine)?.head
            val have = if (person.isEmpty()) "" else store.find(person)?.head?.sha.orEmpty()
            val args = buildJsonObject {
                put("v", 1)
                put("head", head?.json() ?: JsonNull)
                put("have", have)
            }
            return Triple(args, head?.sha.orEmpty(), have)
        }
    }

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        if ((ask.args["v"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull != 1L) return NearbyVerdict.TurnAway("invalid")
        if (ask.overBluetooth) return NearbyVerdict.TurnAway("limit")
        val (person, why) = who(ask.id, ask.relation)
        return if (why != null) NearbyVerdict.TurnAway(why) else NearbyVerdict.LetIn(offer(person).first)
    }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        val theirs = if (channel.incoming) ask.args else ask.accepted
        val link = if (channel.incoming) {
            val (person, why) = who(ask.id, ask.relation)
            if (why != null) return channel.close("unpaired")
            val mine = text(ask.accepted["head"] as? JsonObject, "sha")
            Link(ask.id, person, mine, text(ask.accepted, "have")).also { links[channel.id] = it }
        } else {
            (channel.tag as? Link ?: return channel.close("ended")).also { links[channel.id] = it }
        }
        give(channel, link, text(theirs, "have"))
        consider(link, theirs["head"] as? JsonObject)
        if (!channel.incoming && !link.expect) channel.close("ended") // what is queued still goes
    }

    private fun text(o: JsonObject?, name: String) = (o?.get(name) as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()

    /** The own picture, when the other side holds another one. */
    private fun give(channel: NearbyChannel, link: Link, theirHave: String) {
        if (link.mine.isEmpty() || link.mine == theirHave) return
        val mine = own
        val data = synchronized(lock) { if (store.find(mine)?.head?.sha == link.mine) store.read(mine) else null } ?: return
        channel.send(DATA, data)
        channel.send(buildJsonObject { put("t", "end") })
    }

    /** Their head, as the request or the answer holds it. */
    private fun consider(link: Link, given: JsonObject?) {
        if (link.person.isEmpty()) return
        val head = FaceHead.parse(given, clock() / 1000)?.takeIf { it.person == link.person } ?: return
        link.theirs = head
        if (keep(head, null)) {
            link.expect = true
            link.data = ByteArray(FACE_MAX)
        }
    }

    /** Stores a head that is newer than the held one. True when its picture is needed first. */
    private fun keep(head: FaceHead, jpeg: ByteArray?): Boolean {
        val own = head.person == own
        val friend = !own && head.person in people.friends()
        synchronized(lock) {
            val old = store.find(head.person)?.head
            if (old != null && head.at <= old.at) return false
            if (head.sha.isNotEmpty() && jpeg == null && old?.sha != head.sha) return true
            if (!store.put(FaceEntry(head, own, friend), jpeg)) return false
        }
        changed(own)
        return false
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        val link = links[channel.id] ?: return
        if (!link.expect) return
        if (kind == DATA) {
            if (data.size > link.data.size - link.got) {
                link.expect = false
                channel.close("invalid")
                return
            }
            data.copyInto(link.data, link.got)
            link.got += data.size
            return
        }
        if (kind != NearbyPacket.JSON) return
        val message = runCatching { Json.parseToJsonElement(String(data)) as? JsonObject }.getOrNull()
        if (text(message, "t") != "end") return
        link.expect = false
        val jpeg = link.data.copyOf(link.got)
        val head = link.theirs
        if (head != null && faceJpegOk(jpeg) && faceDigest(jpeg) == head.sha) keep(head, jpeg)
        if (!channel.incoming) channel.close("ended")
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        val link = links.remove(channel.id) ?: return
        if (!channel.incoming && reason in BROKE) retry(link.device)
    }

    /* ---- the looking ---- */

    /** A connection that broke is tried again soon; an answer is one, whatever it says. */
    private fun retry(device: String) = synchronized(peers) {
        peers[device]?.let { peers[device] = Peer(it.person, clock() - AGAIN_MS + RETRY_MS, it.gen) }
        Unit
    }

    /** Whether this device is to be asked now; noted as asked then. */
    private fun due(device: String, person: String): Boolean = synchronized(peers) {
        val last = peers[device]
        val yes = last == null || last.gen != gen || last.person != person || clock() - last.at >= AGAIN_MS
        if (yes) peers[device] = Peer(person, clock(), gen)
        yes
    }

    private fun tick() {
        try {
            val card = people.card()
            val friends = people.friends()
            val (told, own) = synchronized(lock) { store.tidy(card, friends, clock() / 1000, people::sign) }
            if (told) {
                synchronized(lock) { facesNow.value = shown() }
                if (own) gen++
            }
            look()
        } catch (e: Exception) {
            AppLog.e("Nearby", "The pictures failed: ${e.javaClass.simpleName}")
        }
    }

    /** Own devices and friends that are in reach. */
    private fun look() {
        for (device in devices()) {
            if (device.routes.isNotEmpty() && device.routes.all { it.bluetooth }) continue
            val relation = when {
                people.paired(device.id) -> NearbyRelation.OWN
                people.friend(device.id) != null -> NearbyRelation.FRIEND
                else -> continue
            }
            val (person, why) = who(device.id, relation)
            if (why != null || person.isEmpty() || !due(device.id, person)) continue
            val (args, mine, have) = offer(person)
            val problem = services.open(device, SERVICE, args, Link(device.id, person, mine, have)) { channel, reason ->
                if (channel == null && reason in BROKE) retry(device.id)
            }
            if (problem != null) retry(device.id)
        }
    }
}
