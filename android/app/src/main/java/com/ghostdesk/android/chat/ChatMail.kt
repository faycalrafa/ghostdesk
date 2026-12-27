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
private const val KEEP_S = 7 * 24 * 3600L
private const val PER_RUN = 4

class ChatMail(
    private val chat: ChatService, val node: NodeService, private val person: () -> Person?,
    private val who: () -> NearbyWho, private val clock: () -> Long = { System.nanoTime() / 1_000_000 }
) {
    private class Watch(val since: Long, var given: Long? = null)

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
                    val given = w.given
                    if (sealed >= PER_RUN || now - w.since < AFTER_MS || given != null && now - given < AGAIN_MS) continue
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
        return more
    }

    private fun give(writer: Person, card: PersonCard, m: ChatMessage): Boolean {
        val to = card.devices.filter { !chat.own(it) }
        if (to.isEmpty()) return false
        // A large file goes as its offer only.
        val media = if (m.file != null && m.file.sha.isNotEmpty()) {
            chat.files.media.file(m.file.sha)?.takeIf { it.length() == m.file.size && m.file.size <= CHAT_SMALL }
                ?.let { runCatching { it.readBytes() }.getOrNull() } ?: return false
        } else ByteArray(0)
        val (job, data) = chatMailSeal(writer, card, m.id, chatWire(m, true), media) ?: return false
        return node.give(job, to, System.currentTimeMillis() / 1000 + KEEP_S, data)
    }

    /** The waiting message of [job] is kept by a node, or the receiver has it. */
    private fun changed(job: String, done: Boolean) {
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
                if (at < 0) continue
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

