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
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.longOrNull

/* One person on all of their devices: the stored key pair and card, person.json. The same rules as in tr_person.c. */

internal const val PERSON_DROPPED_MAX = 64
internal const val PERSON_GEN_MAX = 0x7FFFFFFFL
private const val N_MAX = 0xFFFFFFFFL
private const val FILE_MAX = 32768L
private const val OLD_MAX = 4
private const val OLD_S = 14 * 24 * 3600L // how long an earlier key still opens what was sealed for it

/** An earlier key of this device's person, kept after it took another device's key. */
@Serializable
private data class PersonOld(val key: String, val secret: String, val at: Long) {
    fun fresh() = at + OLD_S > System.currentTimeMillis() / 1000
}

/** How a device stopped being paired, as tr_nearby_parted_t. */
enum class NearbyParted { HERE, LEFT, THERE, ACCOUNT }

/** An odd [n]: removed; even: allowed again. */
@Serializable
data class PersonDrop(val id: String, val n: Long)

/** What sync sends between own devices. It holds the secret: never log it. */
data class PersonShare(
    val id: String, val secret: String, val since: Long, val gen: Long,
    val was: List<PersonMove>, val dropped: List<PersonDrop>, val devices: List<String>
) {
    override fun toString() = "PersonShare($id)"

    /** Whether this key stays against that one; true as well when both are the same. */
    fun stays(id: String, since: Long, gen: Long): Boolean = this.id == id || beats(this.gen, this.since, this.id, gen, since, id)
}

/** A larger `gen` stays; at the same one the smaller (`since`, id). */
private fun beats(gen: Long, since: Long, id: String, otherGen: Long, otherSince: Long, otherId: String): Boolean = when {
    gen != otherGen -> gen > otherGen
    since != otherSince -> since < otherSince
    else -> id < otherId
}

/**
 * The person of `folder`/person.json, made when there is none. Throws [IOException] when the file can be neither used nor
 * safely replaced. Safe from any thread, but it writes files.
 */
class Person(private val folder: File, private val ownId: String) {
    /** What person.json holds. The card's `was` is the person's. */
    private data class State(
        val secret: ByteArray, val since: Long, val gen: Long, val card: PersonCard, val dropped: List<PersonDrop>,
        val old: List<PersonOld> = emptyList() // the oldest first
    ) {
        fun noted(id: String): Long = dropped.find { it.id == id }?.n ?: 0

        fun isDropped(id: String): Boolean = noted(id) % 2 == 1L

        /** [id] is now at [n]. A full list gives up an allowed one first, then the oldest. */
        fun note(id: String, n: Long): State {
            val list = dropped.filter { it.id != id }.toMutableList()
            if (list.size >= PERSON_DROPPED_MAX) list.removeAt(maxOf(0, list.indexOfFirst { it.n % 2 == 0L }))
            list.add(PersonDrop(id, n))
            return copy(dropped = list)
        }

        /** This device, those of the card and the paired ones, without the dropped ones. */
        fun devices(own: String, paired: Collection<String>): State {
            val next = mutableListOf(own)
            for (id in card.devices + paired) {
                if (next.size < PERSON_DEVICES_MAX && chatDeviceId(id) && !isDropped(id) && id !in next) next.add(id)
            }
            return copy(card = card.copy(devices = next.sorted()))
        }
    }

    private val file = File(folder, "person.json")
    private var state: State
    private val now: MutableStateFlow<PersonCard>

    init {
        require(chatDeviceId(ownId))
        state = load() ?: create()
        now = MutableStateFlow(state.card)
    }

    val card: StateFlow<PersonCard> = now.asStateFlow()

    /** True: a new card. */
    @Synchronized
    fun refresh(name: String, paired: Collection<String>): Boolean {
        val named = state.copy(card = state.card.copy(name = personName(name))).devices(ownId, paired)
        return named.card != state.card && commit(issue(named))
    }

    /** A removal: a new key, a signed move and a new card. True when the device is removed now. */
    @Synchronized
    fun drop(id: String): Boolean {
        if (!chatDeviceId(id) || id == ownId) return false
        if (state.isDropped(id)) return true
        val noted = state.note(id, state.noted(id) + 1) // the next odd number
        val without = noted.copy(card = noted.card.copy(devices = emptyList()))
            .devices(ownId, noted.card.devices)
        return commit(rotate(without))
    }

    /** Another account, or removed by another own device. */
    @Synchronized
    fun renew(): Boolean {
        val clock = System.currentTimeMillis() / 1000
        // Never older than the key before it: with an equal `gen` this one gives way.
        val since = if (clock > state.since) clock else minOf(state.since + 1, PERSON_AT_MAX)
        // The devices were the other person's: refresh names the paired ones.
        val alone = state.copy(dropped = emptyList(), gen = 0, since = since, card = state.card.copy(devices = emptyList()), old = emptyList())
            .devices(ownId, emptyList())
        return commit(moveTo(alone, PersonKeys.newSecret(), remember = false))
    }

    /** [id] is no longer paired. True: a new key. */
    @Synchronized
    fun parted(id: String, why: NearbyParted): Boolean = when {
        why == NearbyParted.ACCOUNT || !state.card.names(id) -> false
        // A removed device must not drop the one that removed it: its key would win where it comes first.
        why == NearbyParted.THERE -> renew()
        else -> drop(id)
    }

    /** Paired again: no new key, and the device is back on the card at the next refresh. */
    @Synchronized
    fun allow(id: String): Boolean = chatDeviceId(id) && (!state.isDropped(id) || commit(state.note(id, state.noted(id) + 1)))

    @Synchronized
    fun dropped(id: String): Boolean = state.isDropped(id)

    /** A signature of the present key, as DER in hex. */
    @Synchronized
    fun sign(data: ByteArray): String? = PersonKeys.sign(state.secret, data)

    /**
     * For opening what was sealed to this person: ECDH of [point] with the present key ([index] 0) or an earlier one (1 is
     * the newest), and the person id of that key. Null when there is no such key.
     */
    @Synchronized
    fun agree(index: Int, point: ByteArray): Pair<ByteArray, String>? {
        val (secret, key) = if (index == 0) state.secret to state.card.key else {
            val old = state.old.getOrNull(state.old.size - index)?.takeIf { it.fresh() } ?: return null
            PersonKeys.bytes(old.secret) to old.key
        }
        return PersonKeys.agree(secret, point)?.let { it to personId(key) }
    }

    @Synchronized
    fun share(): PersonShare = PersonShare(
        state.card.id, state.secret.toHex(), state.since, state.gen, state.card.was, state.dropped, state.card.devices
    )

    /** The other side's key stays. False, with nothing changed, unless [theirs] really wins. */
    @Synchronized
    fun adopt(theirs: PersonShare): Boolean {
        if (!sound(theirs) || !personHex(theirs.secret, 64, 64)) return false
        val secret = PersonKeys.bytes(theirs.secret)
        val id = personId(PersonKeys.publicOf(secret) ?: return false)
        val mine = state.card.id
        if (theirs.id.isNotEmpty() && theirs.id != id || id == mine ||
            !beats(theirs.gen, theirs.since, id, state.gen, state.since, mine)
        ) return false
        // News of a removal is for the side that stays.
        val next = takeDropped(state, theirs).devices(ownId, theirs.devices).copy(since = theirs.since, gen = theirs.gen)
        val kept = state.old.filter { it.fresh() && it.key != mine && it.key != state.card.key } +
            PersonOld(state.card.key, state.secret.toHex(), System.currentTimeMillis() / 1000)
        val moved = moveTo(next.copy(old = kept.takeLast(OLD_MAX)), secret, remember = true) ?: return false
        val was = PersonKeys.uniteWas(moved.card.was, theirs.was, moved.card.key)
        return commit(issue(moved.copy(card = moved.card.copy(was = was))))
    }

    /** Ours stays, or both are the same: unites the lists; a new key when a removal was news. The secret is ignored. */
    @Synchronized
    fun united(theirs: PersonShare): Boolean {
        if (!sound(theirs)) return false
        val taken = takeDropped(state, theirs)
        val news = theirs.dropped.any { it.id != ownId && it.n % 2 == 1L && it.n > state.noted(it.id) }
        var next = taken.devices(ownId, theirs.devices)
        next = next.copy(card = next.card.copy(was = PersonKeys.uniteWas(next.card.was, theirs.was, next.card.key)))
        return when {
            news -> commit(rotate(next)) // the removed device may have this key
            next.card != state.card -> commit(issue(next))
            next.dropped != state.dropped -> commit(next)
            else -> true
        }
    }

    /** The larger `n` of each id holds; this device is never removed from outside. */
    private fun takeDropped(from: State, theirs: PersonShare): State = theirs.dropped.fold(from) { s, d ->
        if (d.id == ownId || d.n <= s.noted(d.id)) s else s.note(d.id, d.n)
    }

    /** Everything another device sends, but for its secret, before any of it is used. */
    private fun sound(t: PersonShare): Boolean =
        t.was.size <= PERSON_WAS_MAX && t.dropped.size <= PERSON_DROPPED_MAX && t.devices.size <= PERSON_DEVICES_MAX &&
            t.gen in 0..PERSON_GEN_MAX && t.since in 0..PERSON_AT_MAX && (t.id.isEmpty() || chatDeviceId(t.id)) &&
            t.dropped.all { chatDeviceId(it.id) && it.n in 1..PERSON_GEN_MAX } && t.devices.all(::chatDeviceId) &&
            t.was.all(PersonKeys::moveValid)

    /** The card of [s], signed anew and later than the one before it. */
    private fun issue(s: State): State? {
        val clock = System.currentTimeMillis() / 1000
        val card = s.card.copy(at = if (clock > s.card.at) clock else s.card.at + 1)
        val sig = PersonKeys.sign(s.secret, card.signed()) ?: return null
        return s.copy(card = card.copy(sig = sig))
    }

    /** [s] takes the key of [secret]; the key it had says so, unless it is forgotten. */
    private fun moveTo(s: State, secret: ByteArray, remember: Boolean): State? {
        val key = PersonKeys.publicOf(secret) ?: return null
        val was = if (!remember) emptyList() else {
            val move = PersonKeys.signMove(s.secret, s.card.key, key) ?: return null
            // Back to an earlier key: it is the present one again, not an earlier one. A fifth entry pushes out the first.
            (s.card.was.filter { it.key != key } + move).takeLast(PERSON_WAS_MAX)
        }
        return issue(s.copy(secret = secret, card = s.card.copy(key = key, was = was)))
    }

    /** A new key that the present one vouches for, one generation later. */
    private fun rotate(s: State): State? = moveTo(
        // A device was removed: it may have had the earlier keys.
        s.copy(since = System.currentTimeMillis() / 1000, gen = minOf(s.gen + 1, PERSON_GEN_MAX), old = emptyList()),
        PersonKeys.newSecret(), remember = true
    )

    /** [next] replaces the state once it is on disk. */
    private fun commit(next: State?): Boolean {
        if (next == null || !write(next)) return false
        state = next
        now.value = next.card
        return true
    }

    private fun create(): State {
        val secret = PersonKeys.newSecret()
        val key = checkNotNull(PersonKeys.publicOf(secret))
        val blank = PersonCard(key, PERSON_NO_NAME, 0, emptyList(), emptyList(), "")
        val next = issue(State(secret, System.currentTimeMillis() / 1000, 0, blank, emptyList()).devices(ownId, emptyList()))
        if (next == null || !write(next)) throw IOException("person.json cannot be written")
        return next
    }

    /** Null when there is none, or a damaged one, which is set aside. */
    private fun load(): State? {
        if (!file.exists()) return null
        if (file.isFile && file.length() < FILE_MAX) {
            val text = file.readText() // an IOException: there, and it cannot be read
            parse(text)?.let { return it }
        }
        if (!file.renameTo(File(folder, "person.json.damaged"))) throw IOException("person.json cannot be set aside")
        AppLog.e("Nearby", "person.json was damaged and is set aside; a new person key is made")
        return null
    }

    /** Never logs what went wrong: it could quote the secret. */
    private fun parse(text: String): State? = runCatching {
        val root = Json.parseToJsonElement(text) as JsonObject
        fun number(o: JsonObject, key: String) = (o[key] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull
        fun string(o: JsonObject, key: String) = (o[key] as? JsonPrimitive)?.takeIf { it.isString }?.content
        val secret = string(root, "secret")?.takeIf { personHex(it, 64, 64) } ?: return null
        val since = number(root, "since")?.takeIf { it in 0..PERSON_AT_MAX } ?: return null
        val gen = number(root, "gen")?.takeIf { it in 0..PERSON_GEN_MAX } ?: return null
        val card = PersonCard.parse(root["card"] as JsonObject) ?: return null
        val dropped = (root["dropped"] as JsonArray).map {
            val o = it as JsonObject
            val id = string(o, "id")?.takeIf(::chatDeviceId) ?: return null
            PersonDrop(id, number(o, "n")?.takeIf { n -> n in 1..N_MAX } ?: return null)
        }
        val raw = PersonKeys.bytes(secret)
        // One that is not right or too old is left out, which loses nothing else.
        val old = (root["old"] as? JsonArray).orEmpty().mapNotNull {
            val o = it as? JsonObject ?: return@mapNotNull null
            val before = string(o, "secret")?.takeIf { s -> personHex(s, 64, 64) } ?: return@mapNotNull null
            val at = number(o, "at")?.takeIf { n -> n in 0..PERSON_AT_MAX } ?: return@mapNotNull null
            PersonOld(string(o, "key").orEmpty(), before, at)
                .takeIf { k -> k.fresh() && PersonKeys.publicOf(PersonKeys.bytes(before)) == k.key }
        }.take(OLD_MAX)
        State(raw, since, gen, card, dropped, old).takeIf {
            number(root, "v") == 1L && dropped.size <= PERSON_DROPPED_MAX && dropped.distinctBy(PersonDrop::id).size == dropped.size &&
                PersonKeys.publicOf(raw) == card.key
        }
    }.getOrNull()

    @Serializable
    private class Stored(
        val v: Int, val secret: String, val since: Long, val gen: Long, val was: List<PersonMove>,
        val dropped: List<PersonDrop>, val card: PersonCard, val old: List<PersonOld> = emptyList()
    )

    private fun write(s: State): Boolean = try {
        folder.mkdirs()
        val next = File(folder, "person.json.new")
        next.delete()
        next.createNewFile()
        next.setReadable(false, false)
        next.setWritable(false, false)
        next.setReadable(true, true)
        next.setWritable(true, true)
        val stored = Stored(1, s.secret.toHex(), s.since, s.gen, s.card.was, s.dropped, s.card, s.old.filter { it.fresh() })
        FileOutputStream(next).use {
            it.write(Json.encodeToString(Stored.serializer(), stored).toByteArray())
            it.fd.sync()
        }
        Files.move(next.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
        true
    } catch (e: IOException) {
        AppLog.e("Nearby", "person.json cannot be saved: ${e.javaClass.simpleName}")
        false
    }
}

/** 32 lower-case hex digits, as a device id and a person id. */
private fun chatDeviceId(id: String): Boolean = personHex(id, 32, 32)
