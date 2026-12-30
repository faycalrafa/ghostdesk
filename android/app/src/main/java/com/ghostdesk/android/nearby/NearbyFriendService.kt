package com.ghostdesk.android.nearby

import com.ghostdesk.android.master.ServerCards
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* The service `friend` of R4 and the owner's part of it, as tr_nearby_friend_service.c: asking, the answer at once or
 * later, the end, and the cards. */

/** At one time, as many as one device may have channels. */
private const val TELLS_AT_ONCE = 8

/** The tag of a channel that tells something: a refusal ends the telling. */
private const val TELL = "tell"

/** `{"op":op,"v":2,"person":card,"state":state}`; without a card as an older version. */
internal fun nearbyFriendArgs(
    op: String?, card: PersonCard? = null, state: String? = null, token: String? = null, servers: JsonArray? = null
): JsonObject = buildJsonObject {
    op?.let { put("op", it) }
    if (card != null) {
        put("v", 2)
        put("person", Json.encodeToJsonElement(PersonCard.serializer(), card))
    }
    state?.let { put("state", it) }
    token?.let { put("token", it) }
    servers?.let { put("servers", it) }
}

private fun JsonObject.word(key: String) = (get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()

private fun JsonObject.v2() = (get("v") as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull == 2L

/** The card a device showed: only when it verifies and names it. */
private fun theirCard(args: JsonObject, device: String): PersonCard? =
    if (!args.v2()) null else (args["person"] as? JsonObject)?.let(PersonCard::parse)?.takeIf { it.names(device) }

/**
 * Fills [friends]. [card] is this person's card, null when there is none; [listed] the device as it is in reach now.
 * The owner's part writes files.
 */
class NearbyFriendService(
    private val friends: NearbyFriends, private val services: NearbyServices,
    private val paired: (String) -> Boolean, private val removed: (String) -> Boolean,
    private val card: () -> PersonCard? = { null }, private val listed: (String) -> NearbyDevice? = { null },
    private val ownId: () -> String = { "" },
    /** True once for the token of a shown QR code. */
    private val takeToken: (String) -> Boolean = { false }
) : NearbyServiceHandler {
    override val name = NEARBY_FRIEND

    /** Set once the servers are there; before, no card names one. */
    @Volatile internal var servers: ServerCards? = null

    private fun known(of: NearbyRequests?, device: String, theirs: PersonCard?): Boolean {
        fun has(key: String) = if (of == null) friends.find(key) != null else friends.request(of, key) != null
        return has(device) || theirs != null && has(theirs.id)
    }

    private fun noRoom(id: String, theirs: PersonCard?) = !known(null, id, theirs) && friends.full(id)

    override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
        val op = ask.args.word("op")
        val end = op == "end" || op == "no"
        val asks = op == "ask"
        fun away(reason: String) = NearbyVerdict.TurnAway(reason)
        if (ask.relation == NearbyRelation.OWN || !end && !asks && op != "yes" && op != "card") return away("invalid")
        if (end) return NearbyVerdict.LetIn() // giving something up needs no yes
        if (removed(ask.id)) return away("unpaired")
        val theirs = theirCard(ask.args, ask.id)
        val mine = card()
        if (!asks) {
            // "yes" only from whom an own device asked, "card" only between friends.
            val of = if (op == "yes") NearbyRequests.ASKS else null
            if (theirs == null || mine == null || !(known(of, ask.id, theirs) || known(null, ask.id, theirs))) return away("invalid")
            return NearbyVerdict.LetIn(nearbyFriendArgs(null, mine, servers = if (op == "card") servers?.mine() else null))
        }
        val friend = ask.relation == NearbyRelation.FRIEND
        return when {
            noRoom(ask.id, theirs) -> away("full")
            ask.args.v2() && theirs == null -> away("invalid")
            !ask.args.v2() || mine == null -> if (friend) NearbyVerdict.LetIn() else NearbyVerdict.AskOwner
            else -> {
                val both = friend || known(null, ask.id, theirs) || known(NearbyRequests.ASKS, ask.id, theirs) ||
                    "token" in ask.args && takeToken(ask.args.word("token"))
                NearbyVerdict.LetIn(nearbyFriendArgs(null, mine, if (both) "friends" else "waiting"))
            }
        }
    }

    /** Nothing is said over the channel: it was all in the request and its answer. */
    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        val op = ask.args.word("op")
        val theirs = theirCard(if (channel.incoming) ask.args else ask.accepted, ask.id)
        val who = NearbyFriend(
            ask.id, nearbyName(ask.name).ifEmpty { "Lightsout" }, nearbyUser(ask.user).orEmpty(),
            if (ask.type == "phone") "phone" else "desktop", System.currentTimeMillis() / 1000, false, card = theirs
        )
        val mayBe = !paired(ask.id) && !removed(ask.id)
        var saved = true
        var dropped = false
        if (op == "ask" && ask.accepted.word("state") == "waiting") {
            saved = mayBe && friends.requestAdd(if (channel.incoming) NearbyRequests.ASKED else NearbyRequests.ASKS, who)
        } else if (op == "ask" || channel.incoming && (op == "yes" || op == "card")) {
            saved = mayBe && friends.add(who)
        } else if (!channel.incoming) {
            if (op == "card" && theirs != null) saved = mayBe && friends.add(who)
            friends.told(ask.id)
        } else {
            // A "no" or an "end": the card only says who, and need not be there.
            for (key in listOfNotNull(ask.id, theirs?.id)) {
                if (op == "no") friends.requestEnd(NearbyRequests.ASKS, key)
                else {
                    friends.requestEnd(NearbyRequests.ASKED, key)
                    dropped = friends.remove(key) || dropped
                }
            }
        }
        if (saved && op == "card" && theirs != null) {
            ((if (channel.incoming) ask.args else ask.accepted)["servers"] as? JsonArray)?.let { servers?.named(theirs.id, it) }
        }
        channel.close(if (saved) "ended" else "unavailable") // before dropping, which would name another reason
        if (dropped) services.dropDevice(channel.peer)
    }

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) = Unit
    override fun onClose(channel: NearbyChannel, reason: String) = Unit

    /* ---- the owner's part ---- */

    /** Asks [device] to be friends. Returns what is wrong when nothing can be started; [refused] gets why not. */
    fun ask(device: NearbyDevice, refused: (String) -> Unit): String? = cannotAsk(device)
        ?: services.open(device, NEARBY_FRIEND, nearbyFriendArgs("ask", card())) { channel, why ->
            if (channel == null) refused(nearbyFriendRefusal(nearbyPlain(device.name), why))
        }

    /** As [ask], with the token of a scanned code. [answered] gets null when an answer came, else why not. */
    fun askByCode(device: NearbyDevice, token: String, answered: (String?) -> Unit): String? = cannotAsk(device)
        ?: services.open(device, NEARBY_FRIEND, nearbyFriendArgs("ask", card(), token = token)) { channel, why ->
            answered(if (channel == null) why else null)
        }

    private fun cannotAsk(device: NearbyDevice): String? = when {
        paired(device.id) -> "That is already one of your devices."
        removed(device.id) -> "You removed that device. Allow it again first."
        friends.full(device.id) -> "You already have $NEARBY_FRIENDS_MAX friends. Remove one and try again."
        else -> null
    }

    /** [key]: a person id or a device id. False unless there was something to do, and saved. */
    fun accept(key: String): Boolean {
        val asked = friends.request(NearbyRequests.ASKED, key) ?: return false
        if (noRoom(asked.id, asked.card)) return false
        val now = System.currentTimeMillis() / 1000
        val who = NearbyFriend(asked.id, asked.name, asked.user, asked.type, now, false, asked.person, asked.card)
        if (!friends.add(who)) return false
        tell("yes", asked.id, asked.card)
        return true
    }

    fun refuse(key: String): Boolean = withdraw(NearbyRequests.ASKED, key, "no")

    fun cancel(key: String): Boolean = withdraw(NearbyRequests.ASKS, key, "end")

    private fun withdraw(of: NearbyRequests, key: String, op: String): Boolean {
        val asked = friends.request(of, key) ?: return false
        if (!friends.requestEnd(of, key)) return false
        tell(op, asked.id, asked.card)
        return true
    }

    /** Ends the friendship and its channels. */
    fun end(key: String): Boolean {
        val friend = friends.find(key) ?: return false
        if (!friends.remove(key)) return false
        (friend.card?.devices.orEmpty() + friend.id).distinct().forEach(services::dropDevice)
        tell("end", friend.id, friend.card)
        return true
    }

    /** Every device of the person, but for ours; then what can be told now. */
    private fun tell(op: String, device: String, theirs: PersonCard?) {
        val own = ownId()
        theirs?.devices?.filter { it != device && it != own && !paired(it) }?.forEach { friends.tell(op, it, theirs.id) }
        friends.tell(op, device, theirs?.id.orEmpty())
        flush()
    }

    private fun say(device: NearbyDevice, op: String, tag: Any?) {
        services.open(device, NEARBY_FRIEND, nearbyFriendArgs(op, card(), servers = if (op == "card") servers?.mine() else null), tag) { channel, why ->
            // A device that will not take what we have to tell is not told again.
            if (channel == null && tag == TELL && (why == "invalid" || why == "unavailable")) friends.told(device.id)
        }
    }

    /** Tells listed devices what waits for them, and once a day shows each friend in reach this person's card. */
    fun flush() {
        friends.due(nearbyClock(), TELLS_AT_ONCE) { listed(it) != null }.forEach { t -> listed(t.id)?.let { say(it, t.op, TELL) } }
        if (card() == null) return
        for (e in friends.list.value) {
            val device = (listOf(e.id) + e.card?.devices.orEmpty())
                .firstNotNullOfOrNull { id -> listed(id)?.takeIf { !paired(id) && !removed(id) } } ?: continue
            if (friends.cardDue(e.id)) say(device, "card", null)
        }
    }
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
