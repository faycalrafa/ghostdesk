package com.ghostdesk.android.chat

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NodeKey
import com.ghostdesk.android.nearby.NodeService
import com.ghostdesk.android.nearby.PERSON_NO_NAME
import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.nodeDoneBy
import com.ghostdesk.android.nearby.personId
import com.ghostdesk.android.nearby.personName
import java.security.Signature
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.longOrNull

/* The chat's messages through nodes (contract R8), as gd_chat_mail.c: when a message that waits is sealed and handed to
 * the nodes, what a job that arrives here does, and what `kept` and `done` change. */

private const val AFTER_MS = 10_000L // it waits this long for the person's own devices first
private const val AGAIN_MS = 6 * 60 * 60 * 1000L // given once more, in case the nodes lost it
private const val RETRY_MS = 60_000L
private const val MAIL_RELAY_MAX = 45 * 1024 - 41 - 65 // as NET_MAIL_MAX
private const val MAIL_JOB_MAX = 1_200_000 // as R19 DATA_MAX
private const val KEEP_S = 7 * 24 * 3600L
private const val JOB_KEEP_S = 48 * 3600L // as R19 / GD_NODE_KEEP_S
private const val PER_RUN = 4
private const val RELAY_AFTER_MS = 30_000L // without a `kept` it goes through a relay (R8)
private const val RELAY_RETRY_MS = 60_000L

/** The way through the relays of the Internet (reach/NetHub). */
interface ChatRelay {
    fun online(): Boolean
    fun nodeInReach(): Boolean
    /** Something waits for this person: knock. */
    fun want(id: String)
    /** False when no relay can be written to now. */
    fun mail(job: String, devices: List<String>, data: ByteArray): Boolean
    /** Gives a sealed job (up to 1 200 000 bytes) to the nearest caching nodes (R19). */
    fun give(job: String, devices: List<String>, tillS: Long, data: ByteArray): Boolean = false
}

class ChatMail(
    private val chat: ChatService, val node: NodeService, private val person: () -> Person?,
    private val who: () -> NearbyWho, private val clock: () -> Long = { System.nanoTime() / 1_000_000 }
) {
    private class Watch(val since: Long, var given: Long? = null) {
        /** When to try the relays again. */
        var relayAt = 0L
        /** When to try the master's caching nodes again (R19). */
        var jobAt = 0L
    }

    private class Far(
        val watch: Watch, val job: String, val to: List<String>, val data: ByteArray,
        val wantRelay: Boolean, val wantJob: Boolean
    )

    var relay: ChatRelay? = null

    /** Guarded by the chat. */
    private val watched = HashMap<String, Watch>()
    private val armed = AtomicBoolean()
    private val timer by lazy {
        ScheduledThreadPoolExecutor(1) { Thread(it, "chat-mail").apply { isDaemon = true } }.apply {
            setKeepAliveTime(10, TimeUnit.SECONDS)
            allowCoreThreadTimeOut(true)
        }
    }

    init {
        node.receive = ::receive
        node.kept = { job -> changed(job, done = false) }
        node.done = { job -> changed(job, done = true) }
        chat.onPublish = ::wake
    }

    fun devicesChanged(list: List<NearbyDevice>) = node.devicesChanged(list)

    /** Something may wait: looks once a second while something does. */
    fun wake() {
        if (armed.compareAndSet(false, true)) timer.schedule(::look, 1, TimeUnit.SECONDS)
    }

    private fun look() {
        armed.set(false) // what comes during this look arms the next one
        val more = try {
            run(clock())
        } catch (e: Exception) {
            AppLog.e("Chat", "A message could not be given to a node: ${e.javaClass.simpleName}")
            true
        }
        if (more) wake()
    }

    /** Who may be written to through nodes: a person with a card who is here and not blocked. */
    private fun reachable(k: ChatContact) = !k.blocked && k.to.isEmpty() && k.card != null && !chat.own(k.id)

    /** One step of R8 at [now], on the caller's clock. Whether a message still waits. */
    fun run(now: Long): Boolean {
        val relay = relay
        val online = relay?.online() == true
        val noNode = online && !relay.nodeInReach()
        val far = ArrayList<Far>()
        val wanted = LinkedHashSet<String>()
        val more = synchronized(chat) {
            if (!chat.load()) return false
            val writer = person() ?: return false
            val mine = chat.people.card() ?: return false
            val here = HashSet<String>()
            var sealed = 0
            for (k in chat.book.all.filter(::reachable)) {
                val card = k.card ?: continue
                for (m in chat.log(k.id).messages.filter { chat.mayGo(it, true) }) {
                    val job = chatJobId(mine.id, card.id, m.id)
                    here.add(job)
                    val w = watched.getOrPut(job) { Watch(now) }
                    if (online) wanted.add(card.id)
                    val age = now - w.since
                    if (online && far.size < PER_RUN && !m.held && (age >= RELAY_AFTER_MS || noNode && age >= AFTER_MS)) {
                        val wantRelay = now >= w.relayAt
                        val wantJob = now >= w.jobAt
                        if (wantRelay || wantJob) {
                            val to = card.devices.filter { !chat.own(it) }
                            val made = if (to.isEmpty()) null else seal(writer, card, m)
                            if (made != null) far.add(Far(w, made.first, to, made.second, wantRelay, wantJob))
                            else {
                                if (wantRelay) w.relayAt = now + RELAY_RETRY_MS
                                if (wantJob) w.jobAt = now + RELAY_RETRY_MS
                            }
                        }
                    }
                    val given = w.given
                    if (sealed >= PER_RUN || age < AFTER_MS || given != null && now - given < AGAIN_MS) continue
                    w.given = now // also when it cannot be sealed: not every second
                    sealed++
                    if (!give(writer, card, m)) w.given = now - AGAIN_MS + RETRY_MS
                }
            }
            watched.keys.retainAll(here)
            node.retain(here)
            here.isNotEmpty()
        }
        node.pump()
        // Outside the chat's lock: the net thread may wait for it.
        wanted.forEach { relay?.want(it) }
        for (one in far) {
            // Once for each message; one too large for a path is not tried again there.
            if (one.wantJob) {
                val tillS = System.currentTimeMillis() / 1000 + JOB_KEEP_S
                val jobGone = one.data.size > MAIL_JOB_MAX || relay?.give(one.job, one.to, tillS, one.data) == true
                synchronized(chat) { one.watch.jobAt = if (jobGone) Long.MAX_VALUE else now + RELAY_RETRY_MS }
            }
            if (one.wantRelay) {
                val gone = one.data.size > MAIL_RELAY_MAX || relay?.mail(one.job, one.to, one.data) == true
                synchronized(chat) { one.watch.relayAt = if (gone) Long.MAX_VALUE else now + RELAY_RETRY_MS }
            }
        }
        return more
    }

    private fun seal(writer: Person, card: PersonCard, m: ChatMessage): Pair<String, ByteArray>? {
        // A large file goes as its offer only.
        val media = if (m.file != null && m.file.sha.isNotEmpty()) {
            chat.files.media.file(m.file.sha)?.takeIf { it.length() == m.file.size && m.file.size <= CHAT_SMALL }
                ?.let { runCatching { it.readBytes() }.getOrNull() } ?: return null
        } else ByteArray(0)
        return chatMailSeal(writer, card, m.id, chatWire(m, true), media)
    }

    private fun give(writer: Person, card: PersonCard, m: ChatMessage): Boolean {
        val to = card.devices.filter { !chat.own(it) }
        if (to.isEmpty()) return false
        val (job, data) = seal(writer, card, m) ?: return false
        return node.give(job, to, System.currentTimeMillis() / 1000 + KEEP_S, data)
    }

    /** The waiting message of [job] is kept by a node, or the receiver has it. */
    private fun changed(job: String, done: Boolean, by: String? = null) {
        synchronized(chat) {
            if (!chat.load()) return
            val mine = chat.people.card() ?: return
            for (k in chat.book.all.filter(::reachable)) {
                val card = k.card ?: continue
                val ids = listOf(card.id) + card.was.map { personId(it.key) } // also sealed before their key moved
                val log = chat.log(k.id)
                val at = log.messages.indexOfFirst { m ->
                    m.out && m.state == ChatState.WAITING && !m.gone && ids.any { chatJobId(mine.id, it, m.id) == job }
                }
                if (at < 0 || by != null && !card.names(by)) continue
                val m = log.messages[at]
                if (done) log.set(at, m.copy(state = ChatState.DELIVERED))
                else if (!m.held) log.mark(at, m.copy(held = true))
                else return
                log.save()
                chat.publish()
                return
            }
        }
    }

    /** A job from a relay: when taken, the devices of its writer and the `done` for them. */
    fun receiveRelayed(job: String, data: ByteArray): Pair<List<String>, String>? {
        val mail = chatMailOpen(person() ?: return null, data, job) ?: return null
        if (!receive(job, data)) return null
        return mail.card.devices to node.doneOf(job).toString()
    }

    /** A `done` that came through a relay: it counts when a device on the receiver's card signed it. */
    fun relayedDone(done: JsonObject) {
        val (job, by) = nodeDoneBy(done) ?: return
        changed(job, done = true, by = by)
    }

    /** A job given through a master was kept by a caching node (R19). */
    fun relayedKept(job: String) = changed(job, done = false)

    /** True: the job is taken, and `done` is given. False: it does not open, or could not be stored. */
    fun receive(job: String, data: ByteArray): Boolean {
        val mail = chatMailOpen(person() ?: return false, data, job) ?: return false
        val taken = synchronized(chat) { chat.load() && take(mail) }
        chat.tell()
        return taken
    }

    /** Blocked under any id that the card shows. */
    private fun blocked(card: PersonCard) = (listOf(card.id) + card.was.map { personId(it.key) } + card.devices)
        .any { chat.book.find(chat.follow(it))?.blocked == true }

    private fun take(mail: ChatMailJob): Boolean {
        val card = mail.card
        val mine = chat.people.card() ?: return false
        if (mine.id == card.id) return false
        if (blocked(card)) return true
        // A key that was given up: what it sealed waits for its writer to come with the new one.
        if (chat.follow(card.id) != card.id) return false
        val known = chat.book.find(card.id)?.accepted == true || chat.friendsPerson(card)
        // A stranger is heard only where a stranger could ask.
        if (!known && who() != NearbyWho.EVERYONE) return true
        val id = (mail.message["id"] as? JsonPrimitive)?.takeIf { it.isString }?.content?.takeIf(::chatIdOk) ?: return false
        if ((mail.message["at"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull == null) return false
        if (chat.log(card.id).messages.any { it.id == id }) return true
        val m = readMessage(mail.message, true) ?: return laterKind(mail.message, true)
        val k = writer(card) ?: return false
        if (!media(m, mail.media) || !chat.book.save() || !chat.keep(k.id, m)) return false
        chat.mediaLimit()
        chat.deliver(k.id) // read as it arrived: they learn it
        return true
    }

    /** The contact of the writer, with what its card teaches; null when there is no room. */
    private fun writer(card: PersonCard): ChatContact? {
        val k = chat.contact(card.id) ?: return null
        if (k.card.let { it == null || card.replaces(it) }) chat.keepCard(k, card)
        for (move in card.was) { // signed by the key it was
            val old = personId(move.key)
            if (old != card.id && chat.book.find(old)?.to?.isEmpty() == true) chat.join(old, card.id)
        }
        val joined = chat.book.find(card.id) ?: return null
        if (card.name != PERSON_NO_NAME && joined.name != card.name) {
            joined.name = personName(card.name)
            chat.book.changed(joined)
        }
        return joined
    }

    /** The bytes of a small file, written before the message is stored. */
    private fun media(m: ChatMessage, bytes: ByteArray): Boolean {
        val file = m.file ?: return true
        if (file.size > CHAT_SMALL) return true
        if (bytes.size.toLong() != file.size) return false
        if (chat.files.media.has(file.sha)) return true
        val writer = chat.files.media.begin(file.sha, file.size) ?: return false
        writer.write(bytes) // finish() tells
        return writer.finish()
    }
}

/** The service `node` of this phone, and what goes through it: [ChatMail.node] is to be registered. */
internal fun createMail(
    services: NearbyServices, chat: ChatService, identity: () -> NearbyIdentity, person: () -> Person?, who: () -> NearbyWho
): ChatMail {
    val key = NodeKey({ identity().certificate.publicKey.encoded }) { data ->
        Signature.getInstance("SHA256withECDSA").run {
            initSign(identity().key)
            update(data)
            sign()
        }
    }
    return ChatMail(chat, NodeService(services, { identity().id }, key), person, who)
}

