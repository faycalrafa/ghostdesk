package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.PERSON_NO_NAME
import com.ghostdesk.android.nearby.PERSON_WAS_MAX
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.personName
import com.ghostdesk.android.nearby.personId
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* Who is who, as the first half of gd_chat.c. A conversation belongs to a person: the key of a card that verifies and
 * names the device at the other end. Without one it belongs to that device alone, and nothing else in a message says whose
 * it is. All of it with the service locked and its contacts open. */

/** What the chat asks about this device, its person and its devices. */
interface ChatPeople {
    fun ownId(): String

    /** Null without a person: version 1. */
    fun card(): PersonCard?

    /** Whether this device was removed from the person. */
    fun dropped(id: String): Boolean
    fun paired(): Collection<String>
    fun friend(id: String): Boolean
    fun friends(): Collection<String>

    /** The card that a friendship holds for this device. */
    fun cardOf(device: String): PersonCard? = null
}

/**
 * A friend can be written to before any channel was open: the card of the friendship says who they are and that they
 * speak version 2, so that a node keeps the message too.
 */
internal fun ChatService.adopt(id: String) {
    val card = people.cardOf(id)?.takeIf { it.names(id) } ?: return
    if (book.find(follow(id))?.card != null) return
    val (person, known) = meet(id, card) ?: return
    val k = book.find(person)?.takeIf { known } ?: return
    cardName(card).takeIf { it.isNotEmpty() }?.let { k.name = personName(it) }
    book.changed(k)
    book.save()
    publish()
}

/** One of the owner's own devices, this one too. */
internal fun ChatService.own(device: String): Boolean = device == people.ownId() || device in people.paired() ||
    people.card()?.names(device) == true && !people.dropped(device)

/** The contact that [id] was joined into, or [id] itself. */
internal fun ChatService.follow(id: String): String {
    var at = id
    for (i in 0..PERSON_WAS_MAX) at = book.find(at)?.to?.ifEmpty { null } ?: break
    return at
}

/**
 * The contact a device belongs to, which need not exist yet: the one its history was joined into, else the one whose card
 * alone names it, else its own id. Null for an own device.
 */
internal fun ChatService.contactOf(device: String): String? {
    if (own(device)) return null
    if (book.find(device) != null) return follow(device)
    // Two that say it is theirs: it has to show a card itself.
    return book.all.filter { it.to.isEmpty() && it.card?.names(device) == true }.singleOrNull()?.id ?: device
}

/** The same for a contact id or a device id, which the screen may send. */
internal fun ChatService.resolve(id: String): String? = if (book.find(id) != null) follow(id) else contactOf(id)

/** The contact, made and numbered when there is none; null when there is no room. */
internal fun ChatService.contact(id: String): ChatContact? =
    book.find(id) ?: book.get(id)?.also(book::changed)

internal fun ChatService.keepCard(k: ChatContact, card: PersonCard) {
    k.card = card
    book.changed(k)
}

/** {"v":2,"person":card}; empty without a person: version 1. */
internal fun ChatService.chatArgs(fetch: String = ""): JsonObject {
    val card = people.card() ?: return JsonObject(emptyMap())
    return buildJsonObject {
        put("v", 2)
        put("person", Json.encodeToJsonElement(PersonCard.serializer(), card))
        if (fetch.isNotEmpty()) put("fetch", fetch)
    }
}

/** The card a device showed with a request or an answer: only when it verifies and names it. */
internal fun ChatService.readCard(args: JsonObject, device: String): PersonCard? {
    if (people.card() == null || (args["v"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull != 2L) return null
    return (args["person"] as? JsonObject)?.let(PersonCard::parse)?.takeIf { it.names(device) }
}

/**
 * Whose channel this is, keeping what the card teaches: the contact, and whether it speaks version 2. Null when the
 * contact cannot be kept.
 */
internal fun ChatService.meet(device: String, card: PersonCard?): Pair<String, Boolean>? {
    val plain = follow(device)
    fun alone() = contact(plain)?.let { plain to false }
    if (card == null) return alone()
    val person = follow(card.id)
    if (person != card.id) {
        // A key that was given up: it counts only if its successor names the device too.
        if (book.find(person)?.card?.names(device) != true) return alone()
    }
    val k = contact(person) ?: return alone()
    val current = person == card.id
    if (current && k.card.let { it == null || card.replaces(it) }) keepCard(k, card)
    if (current) for (move in card.was) { // signed by the key it was
        val old = personId(move.key)
        if (old != person && book.find(old)?.to?.isEmpty() == true) join(old, person)
    }
    val d = book.find(device)
    if (d != null && d.to.isEmpty() && device != person) join(device, person)
    else if (d != null && d.to.isNotEmpty() && d.to != person && people.friend(device)) {
        d.to = person // the device is another person's now
        book.changed(d)
    } else if (d == null && people.friend(device) && contact(device) != null) {
        join(device, person) // remembered: this friend device is theirs
    }
    return person to true
}

/** Is a friend device known to be on this person's card? It has to have shown that card itself. */
internal fun ChatService.friendsPerson(card: PersonCard): Boolean = card.devices.any {
    val d = book.find(it)
    d != null && d.to == card.id && people.friend(d.id)
}

/** A device on the stored card of a friend's person, which may ask for `chat` only. */
internal fun ChatService.onFriendsCard(device: String): Boolean = people.friends().any { friend ->
    val p = book.find(friend)?.to?.ifEmpty { null }?.let(book::find)
    p != null && !p.blocked && p.card?.names(device) == true && p.card?.names(friend) == true
}

private fun ChatService.blockedId(id: String) = book.find(follow(id))?.blocked == true

private fun ChatService.acceptedId(id: String) = book.find(follow(id))?.accepted == true

/** Who is written to may answer without a question, on every own device. */
internal fun ChatService.accept(k: ChatContact) {
    if (k.accepted) return
    k.accepted = true
    book.changed(k)
}

/** Under any id that is proven to be the asker's. */
private fun anyId(device: String, card: PersonCard?, test: (String) -> Boolean) =
    test(device) || card != null && (test(card.id) || card.was.any { test(personId(it.key)) })

internal fun ChatService.blockedAsker(device: String, card: PersonCard?): Boolean =
    anyId(device, card) { blockedId(it) } || card == null && contactOf(device)?.let { blockedId(it) } == true

/** Let in without a question. */
internal fun ChatService.knownAsker(ask: NearbyServiceAsk, card: PersonCard?, friend: Boolean): Boolean =
    friend || anyId(ask.id, card) { acceptedId(it) } || card != null && friendsPerson(card)

/** The name a card gives, unless it is the stand-in for none. */
internal fun cardName(card: PersonCard?): String = card?.name?.takeIf { it != PERSON_NO_NAME }.orEmpty()
