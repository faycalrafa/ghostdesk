package com.ghostdesk.android.chat

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriends
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.PERSON_GEN_MAX
import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.PersonShare
import java.io.File
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonObjectBuilder
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

internal const val SYNC_SERVICE = "sync"
internal const val SYNC_QUIET_MS = 15_000L
private const val TRIES = 5 // channels in a row that end because something changed meanwhile
private const val AGAIN = "busy" // the reason then: another channel begins with the present state
private const val ROOM = 59_000 // of a list of records: with the rest of the packet under 60 000
private const val BT_ROOM = 16_000 // its queue is short
private const val CHUNK = 65_536
private const val ROOM_FRIENDS = 14_000 // and one entry more: a queue over Bluetooth takes it

/**
 * The service `sync`, as gd_sync.c: one person key, one card and one chat history on all of the owner's devices. First
 * both sides come to one key and one card, then each sends the other what changed in its chat since they last met, and
 * last the small files that are missing.
 *
 * Its lock may be taken with the chat's held, never the other way round: with it held, neither the chat nor the person is
 * asked anything.
 */
class SyncService internal constructor(
    /** The chat's. */
    private val folder: File, private val services: NearbyServices, private val chat: ChatService,
    /** Null when there is none: then there is nothing to share. */
    private val person: () -> Person?,
    /** Removes a device that another own device removed, and tells it. Must not wait for this service. */
    private val remove: (String) -> Unit,
    /** Friends and requests, the same on every own device. */
    private val friends: NearbyFriends? = null,
    override val quietMs: Long = SYNC_QUIET_MS
) : NearbyServiceHandler {
    override val name = SYNC_SERVICE

    private enum class Step { PERSON, SECRET, MOVED, READY }

    /** An open channel. What is not guarded by the lock belongs to the channel's own thread. */
    private class Link(
        val channel: NearbyChannel, val computer: Boolean, val epoch: String,
        /** The key this channel began with. */
        @Volatile var person: String,
        /** The card when our lists were sent. */
        val stamp: String, var step: Step
    ) {
        val device: String get() = channel.peer

        /** The key changes by this very channel. */
        var moving = false

        var heard = false
        var awaiting = false
        var dirty = false

        /** What they have, and the number of the packet they have not confirmed. */
        var sent = 0L
        var last = 0L

        /** The store's number when nothing was left to send. */
        var done = 0L

        /** The number of the friends they have, plus one; 0 before the first time. */
        var friends = 0L

        /** Files that come in. */
        val asked = mutableSetOf<String>()
        var asking: ChatFile? = null
        var writer: ChatMedia.Writer? = null
    }

    /** An own device, and what of this one it was last offered. */
    private class Peer {
        var stamp = ""
        var here = false
        var want = false
        var pending = false
        var tries = 0
        var clock = 0L
    }

    private val links = LinkedHashMap<NearbyChannel, Link>()
    private val peers = mutableMapOf<String, Peer>()
    private var store: SyncStore? = null // there as soon as a channel is
    private var recovered = false

    /** Paired, and not removed on any device this one has heard of. */
    private fun allowed(device: String) = device in chat.people.paired() && person()?.dropped(device) == false

    /** The present key and card; every change of either gives another one. */
    private fun stamp(card: PersonCard) = "${card.id}:${card.at}"

    /** With the lock. One that still stands comes first. */
    private fun linkTo(device: String): Link? =
        links.values.filter { it.device == device }.let { all -> all.find { it.channel.open.value } ?: all.firstOrNull() }

    /** With the lock. */
    private fun peer(device: String): Peer = peers.getOrPut(device) { Peer() }

    private fun args(p: PersonShare, epoch: String): JsonObject = buildJsonObject {
        put("v", 1)
        put("epoch", epoch)
        put("person", buildJsonObject { put("id", p.id); put("since", p.since); put("gen", p.gen) })
    }

    private fun say(channel: NearbyChannel, type: String, fields: JsonObjectBuilder.() -> Unit) =
        channel.send(buildJsonObject { put("t", type); fields() })

    /* ---- channels ---- */

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        val p = person()
        val epoch = if (p != null && ask.relation == NearbyRelation.OWN && allowed(ask.id)) chat.syncEpoch() else null
        return if (p == null || epoch == null) NearbyVerdict.TurnAway("unpaired") else NearbyVerdict.LetIn(args(p.share(), epoch))
    }

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        val theirs = if (channel.incoming) ask.args else ask.accepted
        val mine = (if (channel.incoming) ask.accepted else ask.args)["person"] as? JsonObject
        val who = theirs["person"] as? JsonObject
        val epoch = theirs.textOf("epoch").orEmpty()
        val id = who?.textOf("id").orEmpty()
        val since = who?.longOf("since") ?: -1
        val gen = who?.longOf("gen") ?: -1
        val p = person()
        val card = p?.card?.value
        val ours = p?.share()
        val own = chat.syncEpoch()
        var end = when {
            theirs.longOf("v") != 1L || !syncEpochOk(epoch) || !chatIdOk(id) || since < 0 || gen !in 0..PERSON_GEN_MAX -> "invalid"
            card == null || ours == null || own == null || ask.relation != NearbyRelation.OWN || !allowed(channel.peer) -> "unpaired"
            // Both have to decide from what was exchanged when the channel was opened.
            card.id != ours.id || ours.id != mine?.textOf("id") -> AGAIN
            else -> null
        }
        val step = when {
            ours == null || ours.id == id -> Step.PERSON
            ours.stays(id, since, gen) -> Step.MOVED
            else -> Step.SECRET
        }
        synchronized(this) {
            val peer = peer(channel.peer)
            if (!channel.incoming) peer.pending = false
            val other = linkTo(channel.peer)
            if (end == null && other != null && other.channel.incoming != channel.incoming &&
                channel.peer < chat.people.ownId() != channel.incoming
            ) end = AGAIN // both asked at once: the channel of the smaller id stays, on both sides
            if (end == null && card != null && own != null) {
                store = store ?: SyncStore(folder, own)
                other?.channel?.close(AGAIN)
                links[channel] = Link(channel, ask.type == "desktop", epoch, card.id, stamp(card), step)
            }
        }
        val why = end
        if (why != null) channel.close(why)
        else if (ours != null && step != Step.SECRET) channel.send(syncPersonJson("person", ours, step == Step.MOVED))
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        val l = synchronized(this) { links[channel] } ?: return
        if (kind != NearbyPacket.JSON && kind != CHAT_BLOB) return
        if (!allowed(l.device)) return channel.close("unpaired")
        if (kind == CHAT_BLOB) {
            l.writer?.write(data) // finish() tells
            return
        }
        val root = runCatching { Json.parseToJsonElement(String(data)) as JsonObject }.getOrNull()
        val type = root?.textOf("t").orEmpty()
        if (l.step != Step.READY) {
            data.fill(0) // the only packet that may hold a secret
            if (root == null || type != if (l.step == Step.MOVED) "moved" else "person") channel.close("invalid")
            else takePerson(l, root)
            return
        }
        if (root == null) return
        when (type) {
            // A new pairing may make a friend an own device: the store tells of the change.
            "friends" -> (root["list"] as? JsonArray)?.let { friends?.merge(it) }
            "have" -> {
                takeHave(l, root)
                wantNext(l)
            }
            "rec" -> takeRecords(l, root)
            "got" -> takeGot(l, root)
            "want" -> giveFile(channel, root.textOf("sha").orEmpty())
            "blob", "end", "none" -> takeFile(l, type, root)
        }
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        val epoch = chat.syncEpoch()
        val clock = if (epoch != null) chat.syncClock() else 0
        synchronized(this) {
            val l = links.remove(channel)
            l?.writer?.drop()
            val peer = peers[channel.peer] ?: return@synchronized
            if (l == null && !channel.incoming) peer.pending = false
            if (reason == "quiet") peer.tries = 0
            // Something changed as it closed.
            val more = l != null && reason == "quiet" && l.heard && l.done != clock
            if (linkTo(channel.peer) == null && (more || reason == AGAIN && peer.tries++ < TRIES)) peer.want = true
        }
        changed()
    }

    /** It could not be opened. */
    private fun failed(device: String, why: String) {
        synchronized(this) { peers[device]?.pending = false }
        changed() // something may have changed meanwhile
        // A device that is listed and does not answer is asked again at the next change of anything, a few times.
        if (why != "connection" && why != "timeout") return
        synchronized(this) { peers[device]?.let { if (!it.pending && it.tries++ < TRIES) it.want = true } }
    }

    /**
     * The devices, the person or the chat may have changed: what is new goes to the own devices in reach. Reads files the
     * first time, returns without waiting for anybody, and may be called with the chat's lock held.
     */
    fun changed() {
        val p = person() ?: return
        val epoch = chat.syncEpoch() ?: return
        recover(p)
        val near = synchronized(chat) { chat.devices.values.toList() }.filter { allowed(it.id) }
        // Grows with every change of the chat, and of the friends and requests.
        val clock = chat.syncClock() + (friends?.stamp ?: 0)
        val card = p.card.value
        val stamp = stamp(card)
        val tell = mutableListOf<NearbyChannel>()
        val open = mutableListOf<NearbyDevice>()
        synchronized(this) {
            peers.entries.removeAll { (id, peer) -> !peer.pending && near.none { it.id == id } && linkTo(id) == null }
            peers.forEach { (id, peer) -> if (near.none { it.id == id }) peer.here = false }
            for (device in near) {
                val peer = peer(device.id)
                if (!peer.here) {
                    peer.want = true
                    peer.tries = 0
                }
                peer.here = true
                if (peer.stamp != stamp) peer.want = true
                val l = linkTo(device.id)
                if (l != null && !l.moving && l.person != card.id) {
                    l.channel.close(AGAIN)
                } else if (l != null && clock != peer.clock) {
                    peer.clock = clock
                    tell.add(l.channel)
                } else if (l == null && !peer.pending && (peer.want || clock != peer.clock)) {
                    peer.pending = true
                    peer.want = false
                    peer.clock = clock
                    peer.stamp = stamp
                    open.add(device)
                }
            }
        }
        tell.forEach(::push)
        for (device in open) {
            val problem = services.open(device, SYNC_SERVICE, args(p.share(), epoch)) { channel, why ->
                if (channel == null) failed(device.id, why)
            }
            if (problem != null) synchronized(this) {
                peer(device.id).pending = false
                peer(device.id).want = true // at the next change of anything
            }
        }
    }

    /** Once: what the end of the app left between the note of a removal and the removal. */
    private fun recover(p: Person) {
        synchronized(this) {
            if (recovered) return
            recovered = true
        }
        val paired = chat.people.paired()
        p.share().dropped.filter { it.n % 2 == 1L && it.id in paired }.forEach { remove(it.id) }
    }

    /* ---- the person ---- */

    /** Their lists, and their key when it is the one that stays. */
    private fun takePerson(l: Link, root: JsonObject) {
        val step = l.step
        val theirs = syncPerson(root)
        val p = person()
        if (p == null || theirs == null || (step == Step.SECRET) != theirs.secret.isNotEmpty()) return l.channel.close("invalid")
        synchronized(this) { l.moving = true }
        val old = p.card.value
        val before = p.share()
        var ok = old.id == l.person && if (step == Step.SECRET) p.adopt(theirs) else p.united(theirs)
        val card = p.card.value // first: what changes after it is told again
        val now = p.share()
        // A removal that was news made another key: begin again with that one.
        ok = ok && card.id == now.id && (step == Step.SECRET || card.id == l.person)
        val since = synchronized(this) {
            l.person = card.id
            l.moving = false
            if (ok) {
                l.step = Step.READY
                if (step == Step.SECRET || stamp(old) == l.stamp) peer(l.device).stamp = stamp(card)
            }
            store?.since(l.device, l.epoch) ?: 0
        }
        if (ok) {
            if (step == Step.SECRET) l.channel.send(syncPersonJson("moved", now, false))
            say(l.channel, "have") { put("epoch", l.epoch); put("since", since) }
        } else {
            l.channel.close(AGAIN)
        }
        // Removed on another own device: removed here too.
        val known = before.dropped.filter { it.n % 2 == 1L }.map { it.id }.toSet()
        now.dropped.filter { it.n % 2 == 1L && it.id !in known }.forEach { remove(it.id) }
        synchronized(chat) { chat.publish() } // who is one of ours may be another one now; tells changed() too
    }

    /* ---- the chat's changes ---- */

    /** Friends and requests, whole each time one changed: the newer entry wins, so nothing has to be confirmed. */
    private fun pushFriends(channel: NearbyChannel) {
        val store = friends ?: return
        val stamp = store.stamp + 1
        synchronized(this) {
            val l = links[channel] ?: return
            if (l.step != Step.READY || !l.heard || l.friends == stamp) return
            l.friends = stamp
        }
        val records = store.records()
        var from = 0
        while (from < records.size && allowed(channel.peer)) {
            val part = mutableListOf<JsonObject>()
            var used = 0
            while (from < records.size && used < ROOM_FRIENDS) {
                used += records[from].toString().toByteArray().size + 1
                part.add(records[from++])
            }
            say(channel, "friends") { put("list", JsonArray(part)) }
        }
    }

    /** Sends the next records, unless some are on their way. */
    private fun push(channel: NearbyChannel) {
        pushFriends(channel)
        while (true) {
            val since = synchronized(this) {
                val l = links[channel] ?: return
                if (l.awaiting) l.dirty = true
                if (l.awaiting || !l.heard || l.step != Step.READY) return
                l.awaiting = true
                l.dirty = false
                l.sent
            }
            val (list, last) = chat.syncRecords(since, if (channel.overBluetooth) BT_ROOM else ROOM)
            val again = synchronized(this) {
                val l = links[channel] ?: return
                if (list != null) l.last = last
                else {
                    l.awaiting = false
                    l.done = last
                }
                list == null && l.dirty
            }
            if (list != null && allowed(channel.peer)) say(channel, "rec") { put("c", last); put("list", list) }
            if (!again) return
        }
    }

    private fun takeHave(l: Link, root: JsonObject) {
        val since = root.longOf("since") ?: 0
        // Of another epoch, or a number this store never gave: all again.
        val ours = root.textOf("epoch") == chat.syncEpoch() && since in 1..chat.syncClock()
        val first = synchronized(this) {
            (!l.heard).also {
                if (it) l.sent = if (ours) since else 0
                l.heard = true
            }
        }
        if (first && ours && l.computer) chat.syncHeld(since)
        push(l.channel)
    }

    private fun takeGot(l: Link, root: JsonObject) {
        val c = synchronized(this) {
            if (!l.awaiting || l.last == 0L || root.longOf("c") != l.last) return
            l.sent = l.last
            l.last = 0
            l.awaiting = false
            l.sent
        }
        if (l.computer) chat.syncHeld(c)
        push(l.channel)
    }

    private fun takeRecords(l: Link, root: JsonObject) {
        val c = root.longOf("c") ?: 0
        val list = root["list"] as? JsonArray
        if (c <= 0 || list == null) return l.channel.close("invalid")
        val merged = chat.syncMerge(list)
        if (merged.skipped > 0) AppLog.w("Sync", "${merged.skipped} records of ${l.device.take(8)} were skipped")
        if (!merged.saved || !synchronized(this) { store?.note(l.device, l.epoch, c) == true }) return l.channel.close("storage")
        say(l.channel, "got") { put("c", c) }
        wantNext(l)
    }

    /* ---- small files; on the channel's own thread ---- */

    private fun wantNext(l: Link) {
        if (l.asking != null || l.channel.overBluetooth) return
        val file = chat.syncMissing(l.asked, File(folder, "media")) ?: return
        l.asked.add(file.sha)
        l.asking = file
        say(l.channel, "want") { put("sha", file.sha) }
    }

    private fun takeFile(l: Link, type: String, root: JsonObject) {
        val file = l.asking?.takeIf { it.sha == root.textOf("sha") } ?: return
        if (type == "blob") {
            l.writer?.drop()
            l.writer = if (root.longOf("size") == file.size) chat.files.media.begin(file.sha, file.size) else null
            return
        }
        val here = type == "end" && l.writer?.finish() == true
        if (type != "end") l.writer?.drop()
        l.writer = null
        l.asking = null
        if (here) chat.syncGot(file.sha)
        wantNext(l)
    }

    /** A whole small file fits into the queue. */
    private fun giveFile(channel: NearbyChannel, sha: String) {
        val file = if (channel.overBluetooth) null else chat.files.media.file(sha)?.takeIf { it.length() in 1..CHAT_SMALL }
        val data = file?.let { runCatching { it.readBytes() }.getOrNull() }
        if (data == null) {
            say(channel, "none") { put("sha", sha.take(64)) }
            return
        }
        say(channel, "blob") { put("sha", sha); put("size", data.size) }
        for (at in data.indices step CHUNK) {
            if (!channel.send(CHAT_BLOB, data.copyOfRange(at, minOf(at + CHUNK, data.size)))) break
        }
        say(channel, "end") { put("sha", sha) }
    }
}
