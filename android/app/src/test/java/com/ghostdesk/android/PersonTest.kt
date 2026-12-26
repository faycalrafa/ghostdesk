package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyParted
import com.ghostdesk.android.nearby.PERSON_DROPPED_MAX
import com.ghostdesk.android.nearby.PERSON_WAS_MAX
import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.PersonDrop
import com.ghostdesk.android.nearby.PersonShare
import java.io.File
import java.nio.file.Files
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

private const val PHONE = "0123456789abcdeffedcba9876543210"
private const val DESK = "7a150ce4b296d83f00112233445566ff"
private const val OTHER = "00000000000000000000000000000001"
private const val THIRD = "00000000000000000000000000000002"

/** As test_person.c and test_person_sync.c. */
class PersonTest {
    private val folder = Files.createTempDirectory("person").toFile()
    private var made = 0

    @After
    fun close() {
        folder.deleteRecursively()
    }

    private fun fresh(own: String) = Person(File(folder, "p${made++}"), own)

    private val Person.now get() = card.value

    /** The card written and read again is the same card. */
    private fun roundtrip(c: PersonCard) =
        assertEquals(c, PersonCard.parse(Json.encodeToJsonElement(PersonCard.serializer(), c).jsonObject))

    private fun JsonObject.string(key: String) = getValue(key).jsonPrimitive.content

    private fun parsed(entry: JsonObject) = PersonCard.parse(entry.getValue("card").jsonObject)!!

    @Test
    fun vectors() {
        val root = Json.parseToJsonElement(javaClass.getResource("/person-cards.json")!!.readText()).jsonObject
        fun list(key: String) = root.getValue(key).jsonArray.map { it.jsonObject }
        assertEquals(listOf(4, 2, 9), listOf("valid", "moved", "invalid").map { list(it).size })
        for (e in list("valid")) {
            val c = parsed(e)
            assertTrue(c.names(e.string("peer")) && !c.names(OTHER) && !c.names(""))
            assertEquals(e.string("person"), c.id)
            assertFalse(c.replaces(c))
            roundtrip(c)
        }
        val plain = parsed(list("valid")[0])
        for (e in list("moved")) {
            val c = parsed(e)
            assertEquals(e.string("new"), c.id)
            assertEquals(e.string("old"), plain.id)
            assertEquals(plain.key, c.was[0].key)
            assertTrue(c.replaces(plain) && !plain.replaces(c))
        }
        for (e in list("invalid")) {
            val c = PersonCard.parse(e.getValue("card").jsonObject)
            assertFalse(e.string("why"), c != null && c.names(e.string("peer")))
        }
        hostile(list("moved")[1].getValue("card").jsonObject)
    }

    private fun hostile(card: JsonObject) {
        fun refused(key: String, value: kotlinx.serialization.json.JsonElement) =
            assertNull(key, PersonCard.parse(JsonObject(card + (key to value))))
        for (key in listOf("key", "sig")) {
            val s = card.string(key)
            for (bad in listOf("", s.dropLast(1), s.dropLast(2), s + "a", s + "\u0000", "a".repeat(100_000))) {
                refused(key, JsonPrimitive(bad))
            }
            refused(key, JsonPrimitive(5))
        }
        for (bad in listOf("", "a".repeat(64), "Ka\u0000rim", "Ka\ud800", "Ka\u2028", "Ka\u0085")) refused("name", JsonPrimitive(bad))
        refused("at", JsonPrimitive(-1))
        refused("at", JsonPrimitive(Long.MAX_VALUE))
        refused("at", JsonPrimitive(1.5))
        refused("at", JsonPrimitive("1"))
        val devices = card.getValue("devices").jsonArray
        for (n in listOf(0, 1, 65)) refused("devices", JsonArray(List(n) { devices[it % 2] }))
        refused("was", JsonArray(List(5) { card.getValue("was").jsonArray[it % 2] }))
        refused("more", JsonPrimitive(1))
        assertNull(PersonCard.parse(JsonObject(card - "sig")))
        assertNotNull(PersonCard.parse(card))
    }

    @Test
    fun stored() {
        val dir = File(folder, "stored")
        val file = File(dir, "person.json")
        var p = Person(dir, PHONE)
        val first = p.now
        assertTrue(first.devices == listOf(PHONE) && first.was.isEmpty())
        roundtrip(first)
        val paired = listOf(DESK, OTHER, DESK, "not an id")
        assertTrue(p.refresh("Karim", paired))
        var named = p.now
        assertEquals(listOf(OTHER, PHONE, DESK), named.devices)
        assertTrue(named.at > first.at && named.replaces(first) && !first.replaces(named))
        assertFalse(p.refresh("Karim", paired))
        assertFalse(p.refresh("Karim", emptyList()))

        // Any name becomes one that a card may hold.
        assertTrue(p.refresh("  A\n\u0001\ud800\u0085\u2028B é ", emptyList()))
        assertEquals("AB é", p.now.name)
        roundtrip(p.now)
        assertTrue(p.refresh("€".repeat(30), emptyList()))
        assertEquals(63, p.now.name.toByteArray().size)
        assertTrue(p.refresh("Karim", emptyList()))
        named = p.now

        // Kept across a restart.
        p = Person(dir, PHONE)
        assertEquals(named, p.now)

        // A removed device: a new key that the old one vouches for.
        assertTrue(!p.drop(PHONE) && !p.drop("x") && p.drop(DESK))
        val dropped = p.now
        assertNotEquals(named.id, dropped.id)
        assertEquals(listOf(named.key), dropped.was.map { it.key })
        assertTrue(!dropped.names(DESK) && dropped.names(OTHER))
        assertTrue(dropped.replaces(named) && !named.replaces(dropped))
        assertFalse(p.refresh("Karim", listOf(DESK))) // it stays dropped
        roundtrip(dropped)
        assertTrue(p.drop(OTHER) && p.drop(THIRD))
        val third = p.now
        assertTrue(third.was.size == 3 && third.was[0].key == named.key && third.replaces(named))
        assertTrue(p.drop(DESK) && p.now.at == third.at) // removed already: no new key
        assertTrue(p.drop("00000000000000000000000000000003") && p.drop("00000000000000000000000000000004"))
        val fifth = p.now
        assertTrue(fifth.was.size == PERSON_WAS_MAX && !fifth.replaces(named) && fifth.replaces(third))
        roundtrip(fifth)

        assertTrue(p.renew())
        val renewed = p.now
        assertTrue(renewed.was.isEmpty() && renewed.devices == listOf(PHONE) && renewed.id != fifth.id)
        assertFalse(renewed.replaces(fifth))
        assertTrue(p.refresh("Karim", listOf(DESK)) && p.now.devices.size == 2) // nothing stays dropped

        // A failed write changes nothing.
        val before = p.now
        assertTrue(file.delete() && File(file, "in").mkdirs())
        assertTrue(!p.refresh("Someone", emptyList()) && !p.drop(DESK) && !p.renew())
        assertEquals(before, p.now)
        assertTrue(file.deleteRecursively())

        // A damaged file is set aside and a new key made; so is one whose secret does not belong to its card.
        val aside = File(dir, "person.json.damaged")
        var last = before.id
        for (bad in listOf("not json", "{}", """{"v":1,"secret":"00"}""")) {
            file.writeText(bad)
            p = Person(dir, PHONE)
            assertTrue(aside.exists() && p.now.id != last)
            last = p.now.id
        }
        val json = file.readText()
        val at = json.indexOf("\"secret\":\"") + 50
        file.writeText(json.substring(0, at) + (if (json[at] == '1') '2' else '1') + json.substring(at + 1))
        p = Person(dir, PHONE)
        assertNotEquals(last, p.now.id)
        last = p.now.id
        file.writeText(file.readText().replace("\"gen\"", "\"gem\""))
        assertNotEquals(last, Person(dir, PHONE).now.id)
    }

    private fun PersonShare.beats(b: PersonShare) = stays(b.id, b.since, b.gen)

    /** Both end with one key, whichever of the two would have won. */
    private fun twins(a: Person, b: Person) {
        val keeper = if (a.share().beats(b.share())) a else b
        val other = if (keeper === a) b else a
        assertTrue(other.adopt(keeper.share()))
        assertTrue(keeper.united(other.share()))
        assertEquals(a.now.id, b.now.id)
    }

    /** A removal is never undone by a device that still has the old key. */
    @Test
    fun removal() {
        for (reverseFirst in listOf(true, false)) {
            val a = fresh(PHONE)
            val b = fresh(DESK)
            val paired = listOf(OTHER)
            assertTrue(a.refresh("Karim", paired) && b.refresh("Karim", paired))
            twins(a, b)
            assertTrue(a.drop(OTHER) && a.dropped(OTHER) && !b.dropped(OTHER))
            val newer = a.share()
            var old = b.share()
            assertTrue(newer.gen == old.gen + 1 && newer.since >= old.since)
            assertTrue(newer.beats(old) && !old.beats(newer))
            old = old.copy(since = 0) // however old the other key says it is
            assertTrue(newer.beats(old))
            if (reverseFirst) assertFalse(a.adopt(old))
            assertTrue(b.adopt(newer))
            if (!reverseFirst) assertFalse(a.adopt(old))
            assertFalse(b.adopt(newer)) // the same key already
            assertTrue(a.now.id == b.now.id && b.dropped(OTHER) && !b.now.names(OTHER))
            // What the other still says about it changes neither the key nor the card.
            assertTrue(a.united(old))
            assertTrue(a.share().gen == newer.gen && !a.now.names(OTHER) && a.dropped(OTHER))

            // Allowed again: no new key, back at the next refresh, and an old "removed" does not undo it.
            val at = a.now.at
            val removed = a.share()
            assertTrue(a.allow(OTHER) && !a.dropped(OTHER) && a.now.at == at)
            assertTrue(a.allow(OTHER) && a.share().dropped[0].n == 2L)
            assertTrue(a.refresh("Karim", paired) && a.now.names(OTHER) && a.share().gen == newer.gen)
            assertTrue(a.united(removed) && !a.dropped(OTHER) && a.share().gen == newer.gen)
            // A removal after that holds again, and is news to the other.
            assertTrue(a.drop(OTHER) && a.share().dropped[0].n == 3L && a.share().gen == newer.gen + 1)
            assertTrue(a.united(removed) && a.dropped(OTHER) && a.share().dropped[0].n == 3L)
            assertTrue(b.adopt(a.share()) && b.dropped(OTHER))
        }
    }

    /** Removed by the other: a new person that drops nobody and gives way to the key it had. */
    @Test
    fun parted() {
        val p = fresh(PHONE)
        val paired = listOf(OTHER, THIRD)
        assertTrue(p.refresh("Karim", paired))
        val old = p.share()
        assertFalse(p.parted(DESK, NearbyParted.THERE))
        assertFalse(p.parted(OTHER, NearbyParted.ACCOUNT))
        assertEquals(old.id, p.share().id)
        assertTrue(p.parted(OTHER, NearbyParted.THERE))
        val now = p.share()
        assertTrue(now.id != old.id && now.gen == 0L && now.dropped.isEmpty() && now.was.isEmpty() && now.devices.size == 1)
        assertTrue(old.beats(now) && !now.beats(old) && now.since > old.since)
        assertTrue(p.refresh("Karim", paired) && p.parted(THIRD, NearbyParted.LEFT))
        assertTrue(p.share().gen == 1L && p.dropped(THIRD) && p.share().was.size == 1)
        assertTrue(p.parted(OTHER, NearbyParted.HERE) && p.dropped(OTHER))
    }

    /** Each removes another device while apart. */
    @Test
    fun apart() {
        val a = fresh(PHONE)
        val b = fresh(DESK)
        val paired = listOf(OTHER, THIRD)
        assertTrue(a.refresh("Karim", paired) && b.refresh("Karim", paired))
        val first = a.now
        // At one generation the smaller (since, id) stays; a larger generation beats both.
        val x = a.share()
        assertTrue(x.stays(DESK, x.since + 1, x.gen) && !x.stays(DESK, x.since - 1, x.gen))
        assertTrue(!x.stays(DESK, x.since + 1, x.gen + 1) && x.stays(x.id, 0, x.gen + 1))
        twins(a, b)
        assertTrue(a.drop(OTHER) && b.drop(THIRD))
        val sa = a.share()
        val sb = b.share()
        assertTrue(sa.gen == sb.gen && sa.beats(sb) != sb.beats(sa))
        val keeper = if (sa.beats(sb)) a else b
        val other = if (keeper === a) b else a
        val winning = keeper.now
        val losing = other.now
        assertFalse(keeper.adopt(other.share()))
        assertTrue(other.adopt(keeper.share()))
        assertTrue(keeper.united(other.share())) // news: once more a new key
        val end = keeper.now
        assertTrue(keeper.share().gen > sa.gen && keeper.share().gen > sb.gen)
        assertTrue(end.replaces(losing) && end.replaces(winning) && end.replaces(first))
        roundtrip(end)
        assertTrue(other.adopt(keeper.share()))
        assertTrue(keeper.united(other.share()) && keeper.now.at == end.at) // nothing new
        val theirs = other.now
        roundtrip(theirs)
        assertTrue(theirs.id == end.id && theirs.was.size == end.was.size)
        for (p in listOf(a, b)) assertTrue(p.dropped(OTHER) && p.dropped(THIRD))
        assertTrue(!theirs.names(OTHER) && !theirs.names(THIRD) && theirs.names(PHONE) && theirs.names(DESK))
    }

    @Test
    fun hostileShare() {
        val a = fresh(PHONE)
        var b = fresh(DESK)
        assertTrue(b.drop(OTHER))
        val good = b.share() // it would win: a later generation
        val sig = good.was[0].sig
        val wrong = good.was[0].copy(sig = sig.replaceRange(20, 21, if (sig[20] == '1') "2" else "1"))
        val bad = listOf(
            good.copy(devices = List(65) { DESK }), good.copy(was = List(5) { good.was[0] }),
            good.copy(dropped = List(65) { good.dropped[0] }), good.copy(devices = listOf("a".repeat(33))),
            good.copy(dropped = listOf(PersonDrop("x", 1))), good.copy(id = "a".repeat(33)),
            good.copy(dropped = listOf(PersonDrop(OTHER, 0))), good.copy(gen = 0x80000000L), good.copy(since = -1),
            good.copy(was = listOf(wrong))
        )
        val before = a.share()
        val card = a.now
        for (s in bad) {
            assertFalse(a.adopt(s))
            assertFalse(a.united(s))
            assertTrue(a.share() == before && a.now == card)
        }
        // A secret that is none, or not the one of the id.
        assertFalse(a.adopt(good.copy(secret = "f".repeat(64))))
        assertFalse(a.adopt(good.copy(secret = "0".repeat(64))))
        assertFalse(a.adopt(good.copy(secret = "ab")))
        assertFalse(a.adopt(good.copy(id = (if (good.id[0] == '1') "2" else "1") + good.id.drop(1))))

        // This device is never removed from outside, whatever the list says.
        val outside = good.copy(dropped = listOf(PersonDrop(PHONE, good.dropped[0].n)), devices = emptyList(), was = emptyList())
        assertTrue(a.united(outside) && !a.dropped(PHONE))
        assertTrue(a.now == card && a.share().dropped.isEmpty() && a.share().gen == before.gen)
        assertTrue(a.adopt(outside) && !a.dropped(PHONE))
        assertTrue(a.now.names(PHONE) && !a.drop(PHONE))

        // A full list gives up an allowed entry first, then the oldest.
        val full = good.copy(
            was = emptyList(), devices = emptyList(),
            dropped = List(PERSON_DROPPED_MAX) { PersonDrop("%032x".format(it + 100), if (it == 5) 2 else 1) }
        )
        val dir = File(folder, "full")
        b = Person(dir, DESK)
        assertTrue(b.united(full) && b.share().dropped.size == PERSON_DROPPED_MAX)
        val allowed = "%032x".format(105)
        assertTrue(b.drop(OTHER) && b.share().dropped.size == PERSON_DROPPED_MAX)
        assertTrue(b.share().dropped.none { it.id == allowed })
        val oldest = "%032x".format(100)
        assertTrue(b.dropped(oldest) && b.drop(THIRD) && !b.dropped(oldest))
        // It is all there after a restart.
        assertEquals(b.share(), Person(dir, DESK).share())
    }
}
