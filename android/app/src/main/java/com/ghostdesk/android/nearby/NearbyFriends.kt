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
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/* The same rules as tr_nearby_friends.c. */

internal const val NEARBY_FRIENDS_MAX = 64
internal const val NEARBY_FRIEND = "friend"

/** A person this owner accepted. It may ask; it gets neither files nor control without the owner's yes. */
@Serializable
data class NearbyFriend(
    val id: String,
    /** Chosen by the peer: show as plain text. */
    val name: String,
    /** Empty when it has none. */
    val user: String,
    val type: String,
    /** Unix time in seconds. */
    val since: Long,
    /** May control this device without asking. */
    val remote: Boolean
)

/**
 * The friends, in `friends.json` of [folder]. A damaged file is set aside and means no friends. Changes are kept only
 * once they are on disk. Safe from any thread, but it writes files.
 */
class NearbyFriends(private val folder: File) {
    @Serializable
    private class Stored(val v: Int, val friends: List<NearbyFriend>)

    private val file = File(folder, "friends.json")

    /** A file is there but could not be read or set aside: never replace it. */
    private var unread = false

    private val now = MutableStateFlow(load())

    /** Oldest first. */
    val list: StateFlow<List<NearbyFriend>> = now.asStateFlow()

    fun find(id: String): NearbyFriend? = now.value.find { it.id == id }

    /** Whether [id] could not be added. */
    fun full(id: String): Boolean = now.value.size >= NEARBY_FRIENDS_MAX && find(id) == null

    /** Adding a known friend refreshes its name, user and type. */
    @Synchronized
    fun add(who: NearbyFriend): Boolean {
        if (full(who.id) || !valid(who)) return false
        val known = find(who.id) ?: return save(now.value + who)
        val next = who.copy(since = known.since, remote = known.remote)
        return save(now.value.map { if (it.id == who.id) next else it })
    }

    @Synchronized
    fun remove(id: String): Boolean = find(id) != null && save(now.value.filterNot { it.id == id })

    @Synchronized
    fun setRemote(id: String, remote: Boolean): Boolean =
        find(id) != null && save(now.value.map { if (it.id == id) it.copy(remote = remote) else it })

    /** Ends the friendship of every device that [gone] names: the paired and the removed ones. */
    @Synchronized
    fun prune(gone: (String) -> Boolean) {
        if (now.value.any { gone(it.id) }) save(now.value.filterNot { gone(it.id) })
    }

    private fun valid(who: NearbyFriend) = nearbyCode(who.id) != null && who.name.isNotEmpty() &&
        who.name == nearbyName(who.name) && who.type in setOf("desktop", "phone") && who.since >= 0 &&
        (who.user.isEmpty() || nearbyUser(who.user) == who.user)

    private fun load(): List<NearbyFriend> = try {
        if (!file.exists()) emptyList() else Json { ignoreUnknownKeys = true }.decodeFromString(Stored.serializer(), file.readText()).also {
            require(it.v == 1 && it.friends.size <= NEARBY_FRIENDS_MAX && it.friends.all(::valid))
            require(it.friends.distinctBy(NearbyFriend::id).size == it.friends.size)
        }.friends
    } catch (e: Exception) {
        // Without the text of the error, which may quote the file.
        AppLog.e("Nearby", "${file.name} could not be read, so there are no friends (${e.javaClass.simpleName})")
        unread = !file.renameTo(File(folder, "${file.name}.damaged"))
        emptyList()
    }

    private fun save(friends: List<NearbyFriend>): Boolean {
        if (unread) return false
        return try {
            folder.mkdirs()
            val next = File(folder, "${file.name}.new")
            FileOutputStream(next).use {
                it.write(Json.encodeToString(Stored.serializer(), Stored(1, friends)).toByteArray())
                it.fd.sync()
            }
            Files.move(next.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
            now.value = friends
            true
        } catch (e: IOException) {
            AppLog.e("Nearby", "${file.name} cannot be saved: $e")
            false
        }
    }
}

internal fun nearbyFriendArgs(op: String): JsonObject = buildJsonObject { put("op", op) }

private val NearbyServiceAsk.op: String get() = (args["op"] as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()

/** The service `friend`, which fills [friends]. [drop] ends every channel of a device. */
class NearbyFriendService(
    private val friends: NearbyFriends, private val paired: (String) -> Boolean,
    private val removed: (String) -> Boolean, private val drop: (String) -> Unit
) : NearbyServiceHandler {
    override val name = NEARBY_FRIEND

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict = when {
        ask.relation == NearbyRelation.OWN || ask.op != "ask" && ask.op != "end" -> NearbyVerdict.TurnAway("invalid")
        ask.op == "end" -> NearbyVerdict.LetIn() // giving something up needs no yes
        removed(ask.id) -> NearbyVerdict.TurnAway("unpaired")
        friends.full(ask.id) -> NearbyVerdict.TurnAway("full")
        ask.relation == NearbyRelation.FRIEND -> NearbyVerdict.LetIn()
        else -> NearbyVerdict.AskOwner
    }

    /** Accepted, on either side: there is nothing to say afterwards. */
    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        if (ask.op == "ask") {
            val who = NearbyFriend(
                ask.id, nearbyName(ask.name), nearbyUser(ask.user).orEmpty(), if (ask.type == "phone") "phone" else "desktop",
                System.currentTimeMillis() / 1000, false
            )
            val saved = !paired(ask.id) && !removed(ask.id) && friends.add(who)
            channel.close(if (saved) "ended" else "unavailable")
            return
        }
        channel.close("ended") // before dropping, which would name another reason
        if (channel.incoming && friends.remove(ask.id)) drop(ask.id)
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) = Unit
    override fun onClose(channel: NearbyChannel, reason: String) = Unit
}

/** Why [name] did not become a friend, for people. */
internal fun nearbyFriendRefusal(name: String, reason: String): String = when (reason) {
    "declined" -> "$name refused."
    "timeout" -> "$name did not answer in time."
    "busy" -> "$name is busy with other requests. Try again shortly."
    "full" -> "$name has too many friends."
    "hidden" -> "$name is hidden."
    else -> "$name did not become your friend."
}
