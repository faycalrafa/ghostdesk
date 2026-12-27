package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* Friends are people (icm/docs/reach.md, R4): the same rules as tr_nearby_friends.c and tr_nearby_friends_file.c. */

internal const val NEARBY_FRIENDS_MAX = 64
internal const val NEARBY_REQUESTS_MAX = 32 // of each direction; the oldest gives way
internal const val NEARBY_FRIEND = "friend"
private const val SLOTS = 128 // of each list, with those that are gone
private const val TELLS_MAX = 128
private const val DAY = 24 * 3600L
private const val REQUEST_AGE = 30 * DAY
private const val AGAIN_MS = 30_000L
private const val FILE_MAX = 1 shl 20
private val LISTS = listOf("friends", "asked", "asks")
private const val FRIENDS = 0

/** A person this owner accepted. It may ask; it gets neither files nor control without the owner's yes. */
data class NearbyFriend(
    val id: String,
    /** Chosen by the peer: show as plain text. */
    val name: String,
    /** Empty when it has none. */
    val user: String,
    val type: String,
    /** Unix time in seconds; of a request: when it was made. */
    val since: Long,
    /** May control this device without asking. */
    val remote: Boolean,
    /** Empty without a card. */
    val person: String = "",
    val card: PersonCard? = null,
    /** With [dev]: the larger wins between own devices. */
    val ver: Long = 0,
    val dev: String = "",
    val gone: Boolean = false
) {
    val key: String get() = person.ifEmpty { id }
}

/** A request to be friends, in either direction. */
data class NearbyFriendAsk(
    val id: String, val name: String, val user: String, val type: String,
    /** Unix time in seconds. */
    val at: Long,
    val person: String = "",
    val card: PersonCard? = null
) {
    val key: String get() = person.ifEmpty { id }
}

/** [ASKED]: who asked us. [ASKS]: whom we asked. */
enum class NearbyRequests { ASKED, ASKS }

/** What still has to be told to one device: "yes", "no" or "end". */
data class NearbyTell(val op: String, val id: String, val person: String, val at: Long)

private val NearbyRequests.list: Int get() = ordinal + 1

private fun NearbyFriend.asAsk() = NearbyFriendAsk(id, name, user, type, since, person, card)

private fun NearbyFriendAsk.asFriend() = NearbyFriend(id, name, user, type, at, false, person, card)

private fun isKey(e: NearbyFriend, key: String) =
    key.isNotEmpty() && (e.id == key || e.person == key || e.card?.names(key) == true)

private fun samePerson(a: NearbyFriend, b: NearbyFriend) =
    a.person.isNotEmpty() && a.person == b.person || isKey(a, b.id) || isKey(b, a.id)

private fun newer(a: NearbyFriend, b: NearbyFriend) = a.ver > b.ver || a.ver == b.ver && a.dev > b.dev

private fun valid(e: NearbyFriend) = nearbyCode(e.id) != null && e.name.isNotEmpty() && e.name == nearbyName(e.name) &&
    e.type in setOf("desktop", "phone") && e.since >= 0 && (e.user.isEmpty() || nearbyUser(e.user) == e.user)

/**
 * The friends and the requests, in `friends.json` of [folder] (version 2; version 1 is read and kept as
 * `friends.json.v1`). A damaged file is set aside and means no friends. Changes are kept only once they are on disk.
 * Safe from any thread, but it writes files. [own] is this device's id, [clock] the Unix time in seconds.
 */
class NearbyFriends(
    private val folder: File, private val own: () -> String = { "" },
    private val clock: () -> Long = { System.currentTimeMillis() / 1000 }
) {
    private data class Data(val lists: List<List<NearbyFriend>>, val tells: List<NearbyTell>)

    private val file = File(folder, "friends.json")

    /** A file is there but could not be read or set aside: never replace it. */
    private var unread = false

    /** The file is of version 1: keep a copy before the first save. */
    private var old = false

    private var data = load()

    /** In memory: when each telling was tried (milliseconds), and each friend's card last exchanged (seconds). */
    private val tried = mutableMapOf<String, Long>()
    private val carded = mutableMapOf<String, Long>()

    private val friendsNow = MutableStateFlow(live(data, FRIENDS))
    private val askedNow = MutableStateFlow(requests(data, NearbyRequests.ASKED))
    private val asksNow = MutableStateFlow(requests(data, NearbyRequests.ASKS))

    /** Oldest first, without those that are gone. */
    val list: StateFlow<List<NearbyFriend>> = friendsNow.asStateFlow()
    val asked: StateFlow<List<NearbyFriendAsk>> = askedNow.asStateFlow()
    val asks: StateFlow<List<NearbyFriendAsk>> = asksNow.asStateFlow()

    /** Grows with every change of friends or requests. */
    @Volatile
    var stamp = 0L
        private set

    /** Called without a lock after such a change. */
    @Volatile
    var onChange: () -> Unit = {}

    private fun alive(e: NearbyFriend, of: Int) = !e.gone && (of == FRIENDS || e.since + REQUEST_AGE > clock())

    private fun live(d: Data, of: Int) = d.lists[of].filter { alive(it, of) }

    private fun requests(d: Data, of: NearbyRequests) = live(d, of.list).map { it.asAsk() }

    private fun <T> changing(block: () -> T): T {
        var changed = false
        val result = synchronized(this) {
            val before = stamp
            block().also { changed = stamp != before }
        }
        if (changed) onChange()
        return result
    }

    /** [key]: a device id, also one that only a card names, or a person id. */
    fun find(key: String): NearbyFriend? = list.value.find { isKey(it, key) }

    fun request(of: NearbyRequests, key: String): NearbyFriendAsk? =
        synchronized(this) { live(data, of.list).find { isKey(it, key) }?.asAsk() }

    /** Whether [key] could not be added. */
    fun full(key: String): Boolean = list.value.size >= NEARBY_FRIENDS_MAX && find(key) == null

    /** Takes the card when there is one, joins the entries of one person and ends that person's requests. */
    fun add(who: NearbyFriend): Boolean = changing { put(FRIENDS, who) }

    fun requestAdd(of: NearbyRequests, who: NearbyFriend): Boolean = changing { put(of.list, who) }

    fun remove(key: String): Boolean = changing { end(FRIENDS, key) }

    fun requestEnd(of: NearbyRequests, key: String): Boolean = changing { end(of.list, key) }

    fun setRemote(key: String, remote: Boolean): Boolean = changing {
        val e = find(key) ?: return@changing false
        e.remote == remote || commit(data.with(FRIENDS, data.lists[FRIENDS].map { if (it == e) bump(e.copy(remote = remote)) else it }))
    }

    /**
     * Ends the friendship of every person that has a paired device. A removed device only leaves the match; without a
     * card it was all there is of the entry.
     */
    fun prune(removed: (String) -> Boolean = { false }, paired: (String) -> Boolean) {
        list.value.filter { e -> paired(e.id) || e.card == null && removed(e.id) || e.card?.devices?.any(paired) == true }
            .forEach { remove(it.id) }
    }

    /* ---- what has to be told ---- */

    /** A newer one for a device takes the place of the older. */
    @Synchronized
    fun tell(op: String, id: String, person: String) {
        val told = NearbyTell(op, id, person, clock())
        val tells = data.tells.toMutableList()
        val at = tells.indexOfFirst { it.id == id }
        if (at >= 0) tells[at] = told else {
            if (tells.size >= TELLS_MAX) tells.removeAt(0)
            tells.add(told)
        }
        tried.remove(id)
        commit(data.copy(tells = tells), shared = false)
    }

    /** Those not tried for half a minute at [nowMs], at most [most], and marks them tried. */
    @Synchronized
    fun due(nowMs: Long, most: Int, listed: (String) -> Boolean): List<NearbyTell> = data.tells.filter {
        it.at + REQUEST_AGE >= clock() && tried[it.id].let { last -> last == null || nowMs - last >= AGAIN_MS } && listed(it.id)
    }.take(most).onEach { tried[it.id] = nowMs }

    @Synchronized
    fun told(id: String) {
        if (data.tells.any { it.id == id }) commit(data.copy(tells = data.tells.filter { it.id != id }), shared = false)
    }

    /** True once a day for each friend. */
    @Synchronized
    fun cardDue(key: String): Boolean {
        val e = find(key) ?: return false
        val now = clock()
        if (carded[e.key]?.let { now - it < DAY } == true) return false
        carded[e.key] = now
        return true
    }

    /* ---- between own devices ---- */

    /** Every entry, also the gone ones, as records `{"r":"f"|"q",...}`. */
    @Synchronized
    fun records(): List<JsonObject> = data.lists.flatMapIndexed { of, list ->
        list.map { e ->
            val head = mutableMapOf<String, JsonElement>("r" to JsonPrimitive(if (of == FRIENDS) "f" else "q"))
            if (of != FRIENDS) head["of"] = JsonPrimitive(LISTS[of])
            JsonObject(head + entry(e, of))
        }
    }

    /** Takes the records that are newer. True when something changed. `remote` is never taken. */
    fun merge(records: JsonArray): Boolean = changing {
        var next = data
        var changed = false
        for (v in records) {
            val o = v as? JsonObject ?: continue
            val of = when (o.text("r")) {
                "f" -> FRIENDS
                "q" -> LISTS.indexOf(o.text("of")).takeIf { it > FRIENDS } ?: continue
                else -> continue
            }
            val theirs = read(o, of, 2) ?: continue
            take(next, of, theirs)?.let {
                next = it
                changed = true
            }
        }
        changed && commit(next)
    }

    /** One record into [d]; null when nothing changed. */
    private fun take(d: Data, of: Int, theirs: NearbyFriend): Data? {
        val list = d.lists[of].toMutableList()
        val drop = list.indices.filter { samePerson(list[it], theirs) }.toSet()
        var wins = drop.all { newer(theirs, list[it]) }
        var changed = false
        var next = theirs
        for (i in drop) { // the card follows the newer card
            val mine = list[i]
            val kept = mine.card ?: continue
            val card = next.card ?: continue
            if (wins && kept.replaces(card)) next = next.copy(card = kept, person = kept.id)
            else if (!wins && !mine.gone && card.replaces(kept)) {
                list[i] = mine.copy(card = card, person = card.id)
                changed = true
            }
        }
        if (of != FRIENDS && !next.gone) wins = wins && d.lists[FRIENDS].none { !it.gone && samePerson(it, next) }
        if (of == FRIENDS && !next.gone && live(d, of).size >= NEARBY_FRIENDS_MAX) wins = wins && drop.any { !list[it].gone }
        // What may control this device is for its own owner to say.
        val remote = !next.gone && drop.any { !list[it].gone && list[it].remote }
        val placed = if (wins) place(list, of, drop, next.copy(remote = remote)) else null
        if (placed == null) return if (changed) d.with(of, list) else null
        val out = d.with(of, placed)
        return if (of == FRIENDS && !next.gone) endRequests(out, next) else out
    }

    /* ---- the lists; all with the lock ---- */

    private fun Data.with(of: Int, list: List<NearbyFriend>) = copy(lists = lists.mapIndexed { i, l -> if (i == of) list else l })

    /** Larger than before, and larger than what a device that forgot the entry would write. */
    private fun bump(e: NearbyFriend): NearbyFriend {
        val now = clock()
        return e.copy(ver = if (e.ver >= now) e.ver + 1 else now, dev = own())
    }

    /** [who] takes the place of the slots in [drop]; null when there is no room. */
    private fun place(list: List<NearbyFriend>, of: Int, drop: Set<Int>, who: NearbyFriend): List<NearbyFriend>? {
        val kept = list.filterIndexed { i, _ -> i !in drop }.toMutableList()
        if (kept.size >= SLOTS) { // the oldest that is gone gives way
            kept.indices.filter { !alive(kept[it], of) }.minByOrNull { kept[it].ver }?.let { kept.removeAt(it) }
        }
        if (kept.size >= SLOTS) return null
        kept.add(minOf(drop.minOrNull() ?: kept.size, kept.size), who)
        return kept
    }

    private fun endRequests(d: Data, who: NearbyFriend): Data = (1..2).fold(d) { out, of ->
        out.with(of, out.lists[of].map { if (!it.gone && samePerson(it, who)) bump(it.copy(gone = true, card = null)) else it })
    }

    /** Adds to any list: the entries of the same person become one. */
    private fun put(of: Int, who: NearbyFriend): Boolean {
        if (!valid(who)) return false
        var e = who.copy(gone = false, ver = 0, person = who.card?.id ?: who.person)
        val list = data.lists[of]
        val drop = list.indices.filter { samePerson(list[it], e) }.toMutableSet()
        var card = e.card
        var live = 0
        var only: NearbyFriend? = null
        for (i in drop) {
            val old = list[i]
            e = e.copy(ver = maxOf(e.ver, old.ver))
            if (!alive(old, of)) continue
            e = if (live++ == 0) e.copy(since = old.since, remote = old.remote)
            else e.copy(since = minOf(old.since, e.since), remote = e.remote || old.remote)
            only = old
            val kept = old.card
            if (kept != null && (card == null || kept.replaces(card))) card = kept
        }
        e = e.copy(card = card, person = card?.id ?: only?.person ?: e.person)
        val full = live == 0 && live(data, of).size >= if (of == FRIENDS) NEARBY_FRIENDS_MAX else NEARBY_REQUESTS_MAX
        // The card came with this: no other exchange is due today.
        if (of == FRIENDS && who.card != null) carded[e.key] = clock()
        if (drop.size == 1 && only != null && only.copy(ver = 0, dev = "") == e.copy(ver = 0, dev = "")) return true
        if (full && of == FRIENDS) return false
        if (full) { // the oldest request gives way
            list.indices.filter { alive(list[it], of) }.minByOrNull { list[it].since }?.let(drop::add)
        }
        val placed = place(list, of, drop, bump(e)) ?: return false
        var next = data.with(of, placed)
        if (of == FRIENDS) {
            val ended = who.copy(person = who.card?.id ?: who.person)
            next = endRequests(next, ended)
            // A friend again: an earlier "no" or "end" must not arrive any more.
            next = next.copy(tells = next.tells.filterNot {
                it.op != "yes" && (isKey(who, it.id) || who.card != null && it.person == who.card.id)
            })
        }
        return commit(next)
    }

    private fun end(of: Int, key: String): Boolean {
        val matches = live(data, of).filter { isKey(it, key) }
        if (matches.isEmpty()) return false
        var next = data.with(of, data.lists[of].map {
            if (it in matches) bump(it.copy(gone = true, remote = false, card = null)) else it
        })
        // A "yes" that is not one any more.
        if (of == FRIENDS) next = next.copy(tells = next.tells.filterNot { t -> t.op == "yes" && matches.any { isKey(it, t.id) } })
        return commit(next)
    }

    private fun commit(next: Data, shared: Boolean = true): Boolean {
        if (!save(next)) return false
        data = next
        if (shared) {
            stamp++
            friendsNow.value = live(next, FRIENDS)
            askedNow.value = requests(next, NearbyRequests.ASKED)
            asksNow.value = requests(next, NearbyRequests.ASKS)
        }
        return true
    }

    /* ---- the file ---- */

    private fun entry(e: NearbyFriend, of: Int): JsonObject = buildJsonObject {
        put("person", e.person)
        put("card", e.card?.let { Json.encodeToJsonElement(PersonCard.serializer(), it) } ?: JsonNull)
        put("id", e.id)
        put("name", e.name)
        put("user", e.user)
        put("type", e.type)
        put(if (of == FRIENDS) "since" else "at", e.since)
        if (of == FRIENDS) put("remote", e.remote)
        put("ver", e.ver)
        put("dev", e.dev)
        put("gone", e.gone)
    }

    private fun JsonObject.text(key: String) = (get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content

    private fun JsonObject.number(key: String) = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull

    private fun JsonObject.flag(key: String) = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.booleanOrNull

    private fun idOrEmpty(id: String?) = id != null && (id.isEmpty() || nearbyCode(id) != null)

    /** Version 1 has only id, name, user, type, since and remote. Null when the entry is wrong. */
    private fun read(v: JsonObject, of: Int, version: Int): NearbyFriend? {
        val e = NearbyFriend(
            v.text("id") ?: return null, v.text("name") ?: return null, v.text("user") ?: return null,
            v.text("type") ?: return null, v.number(if (of == FRIENDS) "since" else "at") ?: return null,
            if (of == FRIENDS) v.flag("remote") ?: return null else false
        )
        if (!valid(e)) return null
        if (version == 1) return e
        val card = (v["card"] as? JsonObject)?.let { PersonCard.parse(it) ?: return null }
        val dev = v.text("dev")?.takeIf(::idOrEmpty) ?: return null
        val person = v.text("person")?.takeIf(::idOrEmpty) ?: return null
        val ver = v.number("ver")?.takeIf { it >= 0 } ?: return null
        return e.copy(person = card?.id ?: person, card = card, ver = ver, dev = dev, gone = v.flag("gone") ?: return null)
    }

    private fun parse(root: JsonObject): Data {
        val version = root.number("v")?.toInt()
        require(version == 1 || version == 2)
        val lists = LISTS.mapIndexed { of, name ->
            if (version == 1 && of != FRIENDS) return@mapIndexed emptyList()
            val list = root[name] as JsonArray
            require(list.size <= SLOTS)
            list.map { requireNotNull(read(it as JsonObject, of, version)) }
        }
        if (version == 1) require(lists[FRIENDS].distinctBy(NearbyFriend::id).size == lists[FRIENDS].size)
        val tells = (root["tell"] as? JsonArray).orEmpty().mapNotNull {
            val t = it as? JsonObject
            NearbyTell(t?.text("op") ?: return@mapNotNull null, t.text("id") ?: return@mapNotNull null,
                t.text("person") ?: return@mapNotNull null, t.number("at") ?: 0)
        }.take(TELLS_MAX)
        old = version == 1
        return Data(lists, tells)
    }

    private fun load(): Data {
        val none = Data(List(LISTS.size) { emptyList() }, emptyList())
        return try {
            if (!file.exists()) none else {
                require(file.length() < FILE_MAX)
                parse(Json.parseToJsonElement(file.readText()) as JsonObject)
            }
        } catch (e: Exception) {
            // Without the text of the error, which may quote the file.
            AppLog.e("Nearby", "${file.name} could not be read, so there are no friends (${e.javaClass.simpleName})")
            unread = !file.renameTo(File(folder, "${file.name}.damaged"))
            none
        }
    }

    private fun save(d: Data): Boolean {
        if (unread) return false
        return try {
            folder.mkdirs()
            val keep = File(folder, "${file.name}.v1")
            if (old && !keep.exists()) file.copyTo(keep)
            old = false
            val text = buildJsonObject {
                put("v", 2)
                LISTS.forEachIndexed { of, name -> put(name, buildJsonArray { d.lists[of].forEach { add(entry(it, of)) } }) }
                put("tell", buildJsonArray {
                    d.tells.forEach { add(buildJsonObject { put("op", it.op); put("id", it.id); put("person", it.person); put("at", it.at) }) }
                })
            }.toString().toByteArray()
            if (text.size >= FILE_MAX) return false
            val next = File(folder, "${file.name}.new")
            FileOutputStream(next).use {
                it.write(text)
                it.fd.sync()
            }
            Files.move(next.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
            true
        } catch (e: IOException) {
            AppLog.e("Nearby", "${file.name} cannot be saved: $e")
            false
        }
    }
}
