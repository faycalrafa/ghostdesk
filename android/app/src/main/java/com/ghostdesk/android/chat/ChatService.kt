package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.personName
import java.io.File
import java.security.SecureRandom
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.jsonObject

internal const val CHAT_SERVICE = "chat"
private const val ASKED_MAX = 3
private const val LINKS_MAX = 32
internal const val NOT_SAVED = "This message could not be saved."
internal const val CHAT_GONE = "This chat is no longer here."

/** A channel nobody writes over closes. */
internal const val CHAT_QUIET_MS = 15_000L

/**
 * The service `chat`, as gd_chat.c. Every function is safe from any thread and may write files. Nothing is read before the
 * first use, so making it costs the main thread nothing.
 */
class ChatService(
    internal val folder: File, internal val services: NearbyServices,
    /** What the lists call a device; empty when nobody knows it. */
    private val known: (String) -> String,
    internal val people: ChatPeople, val files: ChatFiles,
    private val notify: (ChatThread) -> Unit = {},
    /** The thread was seen or is gone. */
    internal val unnotify: (String) -> Unit = {},
    internal val clock: () -> Long = { System.nanoTime() / 1_000_000 },
    override val quietMs: Long = CHAT_QUIET_MS
) : NearbyServiceHandler {
    override val name = CHAT_SERVICE

    /** After each change of the history, before anything is sent: for `sync`. */
    internal var onChange: () -> Unit = {}
    internal var onPublish: () -> Unit = {} // for the messages that go through nodes

    private var opened: ChatContacts? = null

    /** Only after [ready]. */
    internal val book: ChatContacts get() = checkNotNull(opened)

    internal val logs = mutableMapOf<String, ChatLog>()
    internal val links = mutableListOf<ChatLink>()

    /** Devices asked, not yet answered. */
    internal val pending = mutableSetOf<String>()
    internal var devices = emptyMap<String, NearbyDevice>()
    internal val noticed = mutableMapOf<String, Long>()

    /** Contacts to tell the owner about, once the lock is free. */
    internal val notices = mutableListOf<String>()

    /** What the screen shows: a contact or device id. */
    private var open = ""

    /** The last channel was one of version 1. */
    private val old = mutableSetOf<String>()

    /** Cards of strangers who wait for the owner, for "Block". */
    private val asked = LinkedHashMap<String, PersonCard>()

    internal val blobs = ChatBlobs(this)
    internal val fetching = ChatFetches(this)

    private val now = MutableStateFlow(emptyList<ChatThread>())
    val threads: StateFlow<List<ChatThread>> = now.asStateFlow()
    val fetches: StateFlow<List<ChatFetchState>> get() = fetching.states

    /** Opens the history; false when that fails, and then nothing is written. */
    @Synchronized
    fun load(): Boolean = ready()

    private fun ready(): Boolean {
        if (opened != null) return true
        val own = try {
            people.ownId()
        } catch (_: Exception) {
            return false
        }
        opened = ChatContacts.open(folder, own, people.paired()) ?: return false
        files.media.sweep()
        publish()
        return true
    }

    /** The history of a contact, read once. */
    internal fun log(contact: String): ChatLog =
        logs[contact] ?: book.log(contact).also { if (it.readable) logs[contact] = it }

    internal fun find(id: String, message: String): ChatMessage? {
        if (!ready() || !chatIdOk(id)) return null
        return resolve(id)?.let { log(it).messages.find { m -> m.id == message } }
    }

    /** One history into another; what is in memory of both is read again. */
    internal fun join(from: String, to: String) {
        logs.remove(from)
        logs.remove(to)
        if (!book.join(from, to)) return
        links.filter { it.contact == from }.forEach { it.contact = to }
    }

    /** The devices of a contact in reach. */
    internal fun near(k: ChatContact): List<String> = devices.keys.filter { !own(it) && belongs(k, it) }

    private fun thread(k: ChatContact): ChatThread {
        val all = log(k.id).messages
        val reactions = mutableMapOf<String, Pair<String, String>>()
        for (r in all) { // in order: the last one counts
            if (r.kind != ChatKind.REACT || r.gone) continue
            val before = reactions[r.reply] ?: ("" to "")
            reactions[r.reply] = if (r.out) r.text to before.second else before.first to r.text
        }
        val ids = setOf(k.id) + k.card?.devices.orEmpty() + book.all.filter { it.to == k.id }.map { it.id }
        val near = near(k)
        val v2 = (k.card != null || links.any { it.contact == k.id && it.v2 }) && k.id !in old
        val named = k.name.ifEmpty { near.firstNotNullOfOrNull { devices[it]?.name }.orEmpty() }
        return ChatThread(
            k.id, named, k.blocked, all.filter { it.kind != ChatKind.REACT }, near.isNotEmpty(), near, v2, k.talk, ids,
            reactions
        )
    }

    internal fun publish() {
        if (opened == null) return
        now.value = book.all
            .filter { it.to.isEmpty() && (it.card != null || !own(it.id)) }
            .filter { it.blocked || log(it.id).messages.isNotEmpty() || viewed(it.id) } // on screen: it keeps its name
            .map(::thread)
        onChange()
        onPublish()
    }

    /** Shows the owner what arrived. Without the lock. */
    internal fun tell() {
        val due = synchronized(this) {
            notices.mapNotNull { book.find(it)?.let(::thread) }.also { notices.clear() }
        }
        due.forEach(notify)
    }

    private fun known(id: String, given: String): String =
        devices[given]?.name ?: book.find(id)?.name?.ifEmpty { null } ?: known(given)

    internal fun viewed(contact: String): Boolean = open.isNotEmpty() && resolve(open) == contact

    internal fun mediaLimit() {
        val waiting by lazy {
            logs.values.flatMap { log -> log.messages.filter { it.state == ChatState.WAITING }.mapNotNull { it.file?.sha } }.toSet()
        }
        files.media.trim(CHAT_MEDIA_LIMIT) { it in waiting }
    }

    /* ---- the service ---- */

    /** A device on the stored card of a friend's person may ask for `chat` while only paired devices may ask. */
    @Synchronized
    fun welcomed(device: String): Boolean = ready() && onFriendsCard(device)

    @Synchronized
    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        if (!ready()) return NearbyVerdict.TurnAway("unavailable")
        val card = readCard(ask.args, ask.id)
        val mine = people.card()
        return when {
            blockedAsker(ask.id, card) -> NearbyVerdict.TurnAway("hidden")
            ask.relation == NearbyRelation.OWN || own(ask.id) || card != null && mine?.id == card.id ->
                NearbyVerdict.TurnAway("invalid")
            "fetch" in ask.args -> // never a question to the owner
                fetching.refusal(ask, card)?.let { NearbyVerdict.TurnAway(it) } ?: NearbyVerdict.LetIn(chatArgs())
            knownAsker(ask, card, ask.relation == NearbyRelation.FRIEND) -> NearbyVerdict.LetIn(chatArgs())
            else -> {
                if (card != null) {
                    asked.remove(ask.id)
                    asked[ask.id] = card
                    if (asked.size > ASKED_MAX) asked.remove(asked.keys.first())
                }
                NearbyVerdict.AskOwner
            }
        }
    }

    @Synchronized
    override fun answerArgs(ask: NearbyServiceAsk): JsonObject = if (ready()) chatArgs() else JsonObject(emptyMap())

    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        synchronized(this) { opened(channel, ask) }
    }

    private fun opened(channel: NearbyChannel, ask: NearbyServiceAsk) {
        if (!ready()) return channel.close("ended")
        if (!channel.incoming && channel.tag != null) return fetching.opened(channel) // a large file, asked from here
        val device = channel.peer
        if (!channel.incoming) pending.remove(device)
        val card = readCard(if (channel.incoming) ask.args else ask.accepted, device)
        if (channel.incoming && "fetch" in ask.args) return fetching.serve(channel, ask, card)
        val mine = people.card()
        val met = if (links.size >= LINKS_MAX || own(device) || card != null && mine?.id == card.id) null
        else meet(device, card)
        val k = met?.let { book.find(it.first) }
        if (k == null || k.blocked) return channel.close("ended")
        val link = ChatLink(channel, k.id, met.second)
        links.add(link)
        // A stranger comes this far only after the owner said yes, now or before.
        var changed = channel.incoming && ask.relation == NearbyRelation.STRANGER && !k.accepted &&
            !(card != null && friendsPerson(card))
        if (changed) k.accepted = true
        val shown = (if (met.second) cardName(card) else "").ifEmpty { ask.name }
        if (shown.isNotEmpty() && k.name != shown) {
            k.name = personName(shown)
            changed = true
        }
        if (changed) book.changed(k)
        book.save()
        if (link.v2) old.remove(k.id) else old.add(k.id)
        flush(link)
        publish()
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (kind != NearbyPacket.JSON && (fetching.bytes(channel, kind, data) || kind != CHAT_BLOB)) return
        val root = if (kind != NearbyPacket.JSON) null
        else runCatching { Json.parseToJsonElement(String(data)) as JsonObject }.getOrNull() ?: return
        synchronized(this) {
            if (!ready()) return
            val link = links.find { it.channel === channel }
            if (link == null) return@synchronized fetching.packet(channel, kind, data, root)
            if (blobs.packet(link, kind, data, root) || root == null) return@synchronized
            when ((root["t"] as? JsonPrimitive)?.content) {
                "msg" -> receive(link, root)
                "ack" -> acknowledged(link, (root["id"] as? JsonPrimitive)?.content.orEmpty())
                "seen" -> seen(link, root, answer = true)
                "seenok" -> seen(link, root, answer = false)
            }
        }
        tell()
    }

    override fun onClose(channel: NearbyChannel, reason: String) {
        synchronized(this) {
            if (!ready()) return
            blobs.closed(channel, reason)
            if (!channel.incoming) {
                val fetch = channel.tag as? ChatFetches.Fetch
                if (fetch != null) fetching.closed(fetch, reason) else pending.remove(channel.peer)
            }
            val link = links.find { it.channel === channel }
            links.remove(link)
            // A message written while it closed for being quiet goes at once. After any other end it waits until the
            // device appears or a channel opens, or two devices could reconnect without end.
            if (link != null && reason == "quiet" && waits(link.contact, link.v2)) deliver(link.contact)
            publish()
        }
        tell()
    }

    /** The device list may have changed: what waits for a device that appeared is sent. */
    @Synchronized
    fun devicesChanged(list: List<NearbyDevice>) {
        val before = devices.keys
        devices = list.associateBy { it.id }
        if (!ready()) return
        fetching.devicesChanged()
        if (devices.keys.any { it !in before }) book.all.forEach { deliver(it.id) }
        publish()
    }

    /* ---- the owner ---- */

    /** The device's name, or else what the contact or the lists call it, kept for a contact without a card. */
    private fun reach(given: String, id: String): ChatContact? {
        val called = known(id, given)
        var k = book.find(id)
        if (called.isEmpty()) return k
        if (k == null) k = contact(id) ?: return null
        if (k.card == null && k.name != personName(called)) {
            k.name = personName(called)
            book.changed(k)
        }
        return k
    }

    /** Who a message to [id] goes to, or what is wrong. [plain]: also an app of version 1 takes it. */
    private fun target(id: String, plain: Boolean): Pair<ChatContact?, String?> {
        if (!ready()) return null to NOT_SAVED
        if (!chatIdOk(id)) return null to "That device is not known."
        val target = resolve(id.also(::adopt)) ?: return null to "That is one of your own devices."
        val k = reach(id, target) ?: return null to "That device is not known."
        if (k.blocked) return null to "You blocked this device."
        return if (!plain && k.id in old) null to "Update the app on ${k.name}'s device." else k to null
    }

    /** What is wrong with a voice message to [id], before it is recorded; or null. */
    @Synchronized
    internal fun voiceProblem(id: String): String? = target(id, false).second

    /**
     * A new message of [kind] to [id], a contact or one of its devices; [complete] adds what it carries. Returns what is
     * wrong, or null.
     */
    internal fun write(
        id: String, kind: ChatKind, text: String, reply: String = "",
        complete: (ChatMessage) -> Pair<ChatMessage?, String?> = { it to null }
    ): String? {
        val (k, wrong) = target(id, kind == ChatKind.TEXT && reply.isEmpty())
        if (k == null) return wrong
        val bytes = ByteArray(16).also(SecureRandom()::nextBytes)
        val blank = ChatMessage(
            bytes.joinToString("") { "%02x".format(it.toInt() and 0xFF) }, true, text, System.currentTimeMillis(),
            ChatState.WAITING, kind, reply
        )
        val (made, problem) = complete(blank)
        if (made == null) return problem
        // The message as a line of the store, so that the rules of a received one hold here too.
        val message = ChatMessage.parse(Json.encodeToJsonElement(ChatMessage.serializer(), made).jsonObject)
            ?: return "This cannot be sent."
        accept(k)
        book.save()
        if (!log(k.id).add(message)) return NOT_SAVED
        publish() // tells `sync` before the other person is looked for
        deliver(k.id)
        mediaLimit()
        return null
    }

    /** Returns what is wrong, or null. */
    @Synchronized
    fun send(id: String, text: String, reply: String = ""): String? {
        val clean = chatClean(text) ?: return "A message is 1 to $CHAT_TEXT_MAX characters."
        return write(id, ChatKind.TEXT, clean, reply)
    }

    /** Says in the chat what is about to be asked: `control`, `screen` or `folders`. Returns what is wrong, or null. */
    @Synchronized
    fun ask(id: String, what: String): String? = write(id, ChatKind.ASK, what)

    /** An empty [emoji] takes the reaction back. */
    @Synchronized
    fun react(id: String, message: String, emoji: String): String? {
        val target = find(id, message)
        if (target == null || target.gone || target.kind == ChatKind.REACT) return "This message is no longer here."
        return write(id, ChatKind.REACT, emoji, message)
    }

    /** Deleted here: the line stays, without what it said. */
    @Synchronized
    fun remove(id: String, message: String): String? {
        val contact = if (ready() && chatIdOk(id)) resolve(id) else null
        val log = contact?.let(::log)
        val at = log?.messages?.indexOfFirst { it.id == message } ?: -1
        if (log == null || at < 0) return "This message is no longer here."
        fetching.stop(message)
        val m = log.messages[at]
        log.set(at, m.copy(text = "", file = null, gone = true, state = if (m.state == ChatState.NEW) ChatState.READ else m.state))
        if (!log.save()) return "This message could not be removed."
        publish()
        return null
    }

    @Synchronized
    fun fetch(id: String, message: String): String? {
        val contact = if (ready() && chatIdOk(id)) resolve(id) else null
        return if (contact == null) CHAT_GONE else fetching.ask(contact, message)
    }

    @Synchronized
    fun stopFetch(message: String) {
        if (ready()) fetching.stop(message)
    }

    /** The screen shows the thread of [id]: it is read, and brings no notification. */
    @Synchronized
    fun show(id: String) {
        open = id
        read(id)
    }

    @Synchronized
    fun leave(id: String) {
        if (open == id) open = "" else return
        if (now.value.any { it.messages.isEmpty() && !it.blocked }) publish() // listed only while on screen
    }

    @Synchronized
    fun read(id: String) {
        val contact = if (ready() && chatIdOk(id)) resolve(id.also(::adopt)) else null
        unnotify(contact ?: id)
        if (contact == null || book.find(contact) == null) return
        val log = log(contact)
        var any = false
        log.messages.forEachIndexed { i, m ->
            if (m.state == ChatState.NEW) {
                log.set(i, m.copy(state = ChatState.READ))
                any = true
            }
        }
        if (!any) return
        log.save()
        publish()
        deliver(contact) // so that they learn it was seen
    }

    /** Removes what is there, and keeps the older messages of other own devices away too. */
    @Synchronized
    fun clear(id: String): String? {
        val k = (if (ready() && chatIdOk(id)) resolve(id) else null)?.let(book::find) ?: return null
        unnotify(k.id)
        val log = log(k.id)
        val last = log.messages.lastOrNull()?.sort ?: return null
        k.cleared = maxOf(k.cleared, last)
        book.changed(k)
        if (!book.save() || !log.cut(k.cleared)) return "The history could not be removed."
        publish()
        return null
    }

    /** Wins over every relation. [claimed] names a device that no list knows. */
    @Synchronized
    fun block(id: String, claimed: String = ""): String? {
        if (!ready() || !chatIdOk(id)) return null
        var target = resolve(id) ?: return "That is one of your own devices."
        // The card it asked with names it: block the person, so that their other devices are too.
        asked[id]?.let { card ->
            contact(card.id)?.let { k ->
                if (k.card == null) keepCard(k, card)
                target = k.id
            }
        }
        val k = contact(target) ?: return "Too many devices are blocked."
        if (k.blocked) return null
        val accepted = k.accepted
        k.blocked = true
        k.accepted = false
        if (k.name.isEmpty()) known(target, id).ifEmpty { claimed }.let { if (it.isNotEmpty()) k.name = personName(it) }
        book.changed(k)
        if (!book.save()) {
            k.blocked = false
            k.accepted = accepted
            return "This setting could not be saved."
        }
        cutOff(k.id)
        publish()
        return null
    }

    /** Blocked here or on another own device: what runs with [contact] ends. */
    internal fun cutOff(contact: String) {
        links.filter { it.contact == contact }.forEach { it.channel.close("ended") }
        blobs.jobs.filter { it.contact == contact }.forEach {
            it.stop = true
            it.channel.close("ended")
        }
        fetching.recheck()
        unnotify(contact)
    }

    private fun change(id: String, edit: (ChatContact) -> Unit): String? {
        val contact = if (ready() && chatIdOk(id)) resolve(id) else null
        val k = contact?.let { reach(id, it) } ?: return CHAT_GONE
        val before = k.copy()
        edit(k)
        book.changed(k)
        if (!book.save()) {
            k.blocked = before.blocked
            k.talk = before.talk
            return "This setting could not be saved."
        }
        publish()
        return null
    }

    @Synchronized
    fun unblock(id: String): String? = change(id) { it.blocked = false }

    @Synchronized
    fun setTalk(id: String, talk: ChatTalk): String? = change(id) { it.talk = talk }

    /** For a notification. */
    @Synchronized
    fun threadOf(id: String): ChatThread {
        val k = if (ready() && chatIdOk(id)) resolve(id)?.let(book::find) else null
        return if (k != null) thread(k) else ChatThread(id, known(id), false, emptyList())
    }
}
