package com.ghostdesk.android.chat

import android.content.ContentResolver
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import android.webkit.MimeTypeMap
import com.ghostdesk.android.call.CallContact
import com.ghostdesk.android.call.CallPeople
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.data.isOthersContent
import com.ghostdesk.android.folders.LocalFiles
import com.ghostdesk.android.nearby.NearbyFriends
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyParted
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyStorage
import com.ghostdesk.android.nearby.NearbyTrust
import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.walkie.WalkiePeople
import com.ghostdesk.android.walkie.WalkieReach
import java.io.File
import java.io.IOException

/** One conversation. [messages] holds no reaction: those are in [reactions], by the message they are on. */
data class ChatThread(
    val id: String, val name: String, val blocked: Boolean, val messages: List<ChatMessage>,
    val online: Boolean = false,
    /** The devices of this contact in reach. */
    val devices: List<String> = emptyList(),
    val v2: Boolean = false,
    val talk: ChatTalk = ChatTalk.ASK,
    /** The contact's id and every device that is known to be it. */
    val ids: Set<String> = setOf(id),
    /** Mine and theirs, empty for none. */
    val reactions: Map<String, Pair<String, String>> = emptyMap()
) {
    val unread: Int get() = messages.count { it.state == ChatState.NEW }
}

/** Who asked for what, as a sentence; an `ask` holds one word, and [name] is the other one. */
fun askText(what: String, out: Boolean, name: String): String {
    val (mine, theirs) = when (what) {
        "control" -> "control $name's computer" to "control your computer"
        "screen" -> "see $name's screen" to "see your screen"
        "folders" -> "open $name's shared folders" to "open your shared folders"
        else -> return what
    }
    return if (out) "You asked to $mine" else "$name asked to $theirs"
}

/** A line that stands for a message in a list or a notification. */
fun chatPreview(m: ChatMessage, name: String = ""): String = if (m.kind == ChatKind.ASK) askText(m.text, m.out, name) else m.text.ifEmpty {
    when {
        m.kind == ChatKind.VOICE -> "Voice message"
        m.file?.mime?.startsWith("image/") == true -> "Photo"
        else -> m.file?.name.orEmpty()
    }
}

/** The files of other apps, read through their links. */
internal class AndroidChatSources(private val context: Context) : ChatSources {
    private val resolver: ContentResolver get() = context.contentResolver

    override fun source(uri: String): ChatSource? = try {
        val link = Uri.parse(uri)
        // Only `My files` makes such a link: what other apps share is refused before it comes here.
        if (link.scheme == "file") LocalFiles.checked(link.path.orEmpty())?.takeIf { it.isFile }?.let { file ->
            val type = MimeTypeMap.getSingleton().getMimeTypeFromExtension(file.extension.lowercase()).orEmpty()
            return ChatSource(file.name, type, file.length(), file.lastModified()) { LocalFiles.checked(file.path)?.inputStream() }
        }
        if (!isOthersContent(link.scheme, link.authority, context.packageName)) null else {
            var name = ""
            var modified = 0L
            resolver.query(link, null, null, null, null)?.use {
                if (it.moveToFirst()) {
                    val named = it.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    val changed = it.getColumnIndex(DocumentsContract.Document.COLUMN_LAST_MODIFIED)
                    if (named >= 0) name = it.getString(named).orEmpty()
                    if (changed >= 0) modified = it.getLong(changed)
                }
            }
            val size = resolver.openAssetFileDescriptor(link, "r")?.use { it.length }?.takeIf { it >= 0 }
                ?: resolver.openInputStream(link)?.use { input ->
                    val buffer = ByteArray(1 shl 16)
                    generateSequence { input.read(buffer).takeIf { it >= 0 } }.sumOf { it.toLong() }
                }
            size?.let {
                ChatSource(name.ifEmpty { link.lastPathSegment.orEmpty() }, resolver.getType(link).orEmpty(), it, modified) {
                    resolver.openInputStream(link)
                }
            }
        }
    } catch (e: Exception) {
        AppLog.w("Chat", "A file could not be read: ${e.javaClass.simpleName}")
        null
    }

    override fun persist(uri: String) {
        // Only some grants may be kept; without that the offer ends with the app.
        runCatching { resolver.takePersistableUriPermission(Uri.parse(uri), Intent.FLAG_GRANT_READ_URI_PERMISSION) }
    }
}

/**
 * The person of this phone, made on first use since that reads and writes files, and what the chat asks about people.
 * [ownId] may throw while the device key cannot be read.
 */
internal class ChatOwner(
    private val folder: File, private val ownId: () -> String, private val name: () -> String,
    private val trust: NearbyTrust, internal val friendStore: NearbyFriends
) : ChatPeople {
    private var made: Person? = null

    /** After the card changed here. Without a lock. */
    var changed: () -> Unit = {}

    private fun changing(work: Person.() -> Unit) {
        val person = person() ?: return
        val before = person.card.value
        person.work()
        person.refresh(name(), paired())
        if (person.card.value !== before) changed()
    }

    @Synchronized
    fun person(): Person? = made ?: try {
        Person(folder, ownId()).also {
            made = it
            it.refresh(name(), paired())
        }
    } catch (e: Exception) { // without a person the chat keeps to single devices
        AppLog.e("Nearby", "There is no person key: ${e.javaClass.simpleName}")
        null
    }

    /** The card names the devices that are paired now. */
    fun refresh() = changing {}

    /** [id] is no longer paired: the key follows, and the card names who is left. */
    fun parted(id: String, why: NearbyParted) = changing { parted(id, why) }

    /** The account is another one or gone. */
    fun renew() = changing { renew() }

    /** Paired, so also `Pair again`: the device is on the card again. */
    fun allow(id: String) = changing { allow(id) }

    override fun ownId(): String = ownId.invoke()
    override fun card(): PersonCard? = person()?.card?.value
    override fun dropped(id: String): Boolean = person()?.dropped(id) == true
    override fun paired(): List<String> = trust.devices.value.map { it.id }
    override fun friend(id: String): Boolean = !trust.removed(id) && friendStore.find(id) != null
    override fun friends(): List<String> = friendStore.list.value.map { it.id }
    override fun cardOf(device: String): PersonCard? = friendStore.find(device)?.card?.takeIf { !trust.removed(device) }
}

/** What the walkie-talkie asks for a live talk (K7). */
internal fun ChatService.forWalkie(): WalkiePeople = object : WalkiePeople {
    override fun talkOf(device: String): Pair<String, ChatTalk>? = synchronized(this@forWalkie) {
        val contact = (if (load()) contactOf(device) else null) ?: return null
        val k = book.find(contact)
        contact to if (k == null) ChatTalk.ASK else if (k.blocked) ChatTalk.OFF else k.talk
    }

    override fun knows(device: String): Boolean = synchronized(this@forWalkie) {
        val k = (if (load()) contactOf(device) else null)?.let(book::find) ?: return false
        val card = k.card
        !k.blocked && card != null && card.names(device) && (k.accepted || friendsPerson(card))
    }

    override fun reach(id: String): WalkieReach = synchronized(this@forWalkie) {
        val k = if (load() && chatIdOk(id)) resolve(id)?.let(book::find) else null
        when {
            k == null -> WalkieReach(id, emptyList(), CHAT_GONE)
            k.blocked -> WalkieReach(k.id, emptyList(), "You blocked this device.")
            else -> WalkieReach(k.id, near(k), null)
        }
    }
}

/** What a call asks the chat, as the functions "for calls" of gd_chat_page.c. */
internal fun ChatService.forCall(): CallPeople {
    val walkie = forWalkie()
    val chat = this
    return object : CallPeople {
        override fun talkOf(device: String) = walkie.talkOf(device)
        override fun knows(device: String) = walkie.knows(device)

        override fun contact(id: String): CallContact? = synchronized(chat) {
            val k = if (load() && chatIdOk(id)) resolve(id)?.let(book::find) else null
            k?.let { CallContact(it.name, it.blocked, near(it)) }
        }

        override fun line(contact: String, call: String, out: Boolean, ms: Long, why: String) {
            synchronized(chat) {
                if (!load() || !chatIdOk(contact) || call.length != 16) return
                val id = resolve(contact) ?: return
                val k = chat.contact(id) ?: return
                if (k.blocked) return
                val log = log(k.id)
                // The call's id twice, so that two own devices tell of one call once.
                val line = call + call
                if (log.messages.any { it.id == line }) return
                val missed = !out && ms == 0L && why != "declined" && !viewed(k.id)
                val state = if (out) ChatState.DELIVERED else if (missed) ChatState.NEW else ChatState.READ
                val text = when {
                    ms > 0 -> "Call · ${(ms + 59_999) / 60_000} min"
                    out -> "No answer"
                    why == "declined" -> "Declined call"
                    else -> "Missed call"
                }
                val at = System.currentTimeMillis()
                log.add(ChatMessage(line, out, text, at, state, ChatKind.CALL, sort = at, told = true, ms = ms, why = why))
                log.save()
                book.save()
                if (missed) notices.add(k.id)
                publish()
            }
            tell()
        }
    }
}

/**
 * The chat of this phone, its history in `noBackupFilesDir/chat`, and the service `sync` with it. [remove] ends the
 * pairing with a device that another own device removed.
 */
internal fun createChat(
    context: Context, services: NearbyServices, owner: ChatOwner, known: (String) -> String,
    notify: (ChatThread) -> Unit, unnotify: (String) -> Unit, remove: (String) -> Unit, who: () -> NearbyWho
): ChatService {
    val folder = File(context.noBackupFilesDir, "chat")
    val files = ChatFiles(folder, AndroidChatSources(context), NearbyStorage(context))
    val chat = ChatService(folder, services, known, owner, files, notify, unnotify)
    chatTransfer = { NearbyHub.log.put(it) }
    chatFetchKnock = { holder -> NearbyHub.net.want(holder) }
    services.welcomeHook = { service, id -> service == CHAT_SERVICE && who() == NearbyWho.PAIRED && chat.welcomed(id) }
    val sync = SyncService(folder, services, chat, owner::person, remove, owner.friendStore)
    services.register(sync)
    chat.onChange = sync::changed // also when the list of devices changed
    owner.changed = sync::changed
    return chat
}
