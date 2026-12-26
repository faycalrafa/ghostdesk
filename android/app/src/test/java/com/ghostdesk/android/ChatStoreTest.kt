package com.ghostdesk.android

import com.ghostdesk.android.chat.CHAT_CONTACTS_MAX
import com.ghostdesk.android.chat.CHAT_KEEP
import com.ghostdesk.android.chat.CHAT_LINES_MAX
import com.ghostdesk.android.chat.ChatClock
import com.ghostdesk.android.chat.ChatContacts
import com.ghostdesk.android.chat.ChatKind
import com.ghostdesk.android.chat.ChatLog
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.chat.chatStoreStep
import com.ghostdesk.android.nearby.Person
import java.io.File
import java.nio.file.Files
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeFalse
import org.junit.Test

private const val OWN = "00000000000000000000000000000001"
private const val PEER = "0123456789abcdef0123456789abcdef"
private const val PAIRED = "a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1"
private const val BLOCKED = "b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2"
private const val ACCEPTED = "c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3"
private const val FULL = "d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4d4"
private val V1_FILES = listOf("chat.json", "$PEER.jsonl", "$PAIRED.jsonl", "$FULL.jsonl")

private class Stopped : Error()

/** As test_chat_store.c. */
class ChatStoreTest {
    private val root = Files.createTempDirectory("chat-store").toFile()

    @After
    fun close() {
        chatStoreStep = {}
        root.walkTopDown().forEach { it.setWritable(true) }
        root.deleteRecursively()
    }

    private fun dir(name: String) = File(root, name).apply { mkdirs() }

    private fun message(i: Int, out: Boolean, state: ChatState, at: Long, text: String = "line") =
        ChatMessage("%032x".format(i), out, text, at, state, sort = 0)

    private fun add(log: ChatLog, i: Int, at: Long) = assertTrue(log.add(message(i, false, ChatState.NEW, at)))

    private fun parse(json: String) = ChatMessage.parse(Json.parseToJsonElement(json).jsonObject)

    @Test
    fun kinds() {
        val head = """{"id":"$PEER","out":false,"at":5,"state":"new","""
        val sha = "\"sha\":\"${"0".repeat(64)}\""
        val plain = parse("$head\"text\":\"hi\"}")!!
        assertTrue(plain.kind == ChatKind.TEXT && plain.sort == 5L && plain.c == 0L && plain.file == null)
        val photo = parse(
            "$head\"text\":\"\",\"kind\":\"file\",\"reply\":\"$OWN\",\"file\":{\"name\":\"a.jpg\"," +
                "\"mime\":\"image/jpeg\",\"size\":1048576,$sha,\"w\":4,\"h\":3,\"thumb\":\"AAAA\"}}"
        )!!
        assertTrue(photo.kind == ChatKind.FILE && photo.file!!.size == 1048576L && photo.file!!.w == 4 && photo.reply == OWN)
        val stored = photo.copy(sort = 4, c = 9, told = true, held = true)
        assertEquals(stored, parse(Json.encodeToString(ChatMessage.serializer(), stored)))
        assertNotNull(
            parse(
                "$head\"text\":\"\",\"kind\":\"voice\",\"file\":{\"name\":\"v\",\"mime\":\"audio/x-lightsout-voice\"," +
                    "\"size\":2000000,\"ms\":40,\"holder\":\"$OWN\"}}"
            )
        )
        assertNotNull(parse("$head\"kind\":\"react\",\"text\":\"\",\"reply\":\"$OWN\"}"))
        assertEquals(ChatKind.ASK, parse("$head\"kind\":\"ask\",\"text\":\"screen\"}")!!.kind)
        assertEquals(ChatKind.TEXT, parse("$head\"kind\":\"later\",\"text\":\"new thing\"}")!!.kind)
        val gone = parse("$head\"kind\":\"file\",\"text\":\"\",\"gone\":true}")!!
        assertTrue(gone.gone && gone.file == null && gone.text.isEmpty())
        val bad = listOf(
            "$head\"text\":\"\"}",
            "$head\"kind\":\"ask\",\"text\":\"all\"}",
            "$head\"kind\":\"react\",\"text\":\"x\"}",
            "$head\"kind\":\"file\",\"text\":\"\"}",
            "$head\"text\":\"a\",\"reply\":\"x\"}",
            "$head\"kind\":\"file\",\"text\":\"\",\"file\":{\"name\":\"a\",\"mime\":\"a/b\",\"size\":1}}",
            "$head\"kind\":\"file\",\"text\":\"\",\"file\":{\"name\":\"a\",\"mime\":\"a/b\",\"size\":2000000,$sha}}",
            "$head\"kind\":\"file\",\"text\":\"\",\"file\":{\"name\":\"a\",\"mime\":\"A/B\",\"size\":1,$sha}}",
            """{"id":"$PEER","out":true,"at":5,"state":"new","text":"x"}"""
        )
        for (json in bad) assertNull(json, parse(json))
    }

    @Test
    fun log() {
        val dir = dir("log")
        val clock = ChatClock()
        var log = ChatLog(dir, PEER, clock)
        repeat(CHAT_LINES_MAX) { add(log, it, it + 1L) }
        assertTrue(log.messages.size == CHAT_LINES_MAX && clock.last == CHAT_LINES_MAX.toLong())
        add(log, CHAT_LINES_MAX, CHAT_LINES_MAX + 1L)
        assertTrue(log.messages.size == CHAT_KEEP && log.messages[0].at == 202L)
        File(dir, "$PEER.jsonl").appendText("{broken\n{\"id\":\"x\"}\n{\"id\":\"cut")
        clock.last = 0
        log = ChatLog(dir, PEER, clock)
        assertTrue(log.messages.size == CHAT_KEEP && clock.last == CHAT_LINES_MAX + 1L && !log.unnumbered)
        add(log, 5000, 5000) // not glued to the cut line
        assertEquals(5000L, ChatLog(dir, PEER, clock).messages.last().at)

        // Out of order goes into its place, on disk too; a time in the future counts as now.
        add(log, 6000, 700)
        val future = message(6001, false, ChatState.NEW, 1L shl 52, "later")
        assertTrue(log.add(future))
        assertTrue(log.messages.last().sort < future.at && log.messages.last().at == future.at)
        log = ChatLog(dir, PEER, clock)
        assertEquals(log.messages.map { it.sort }.sorted(), log.messages.map { it.sort })

        // A change gets the next number; a cut removes the old ones.
        val before = clock.last
        log.set(0, log.messages[0].copy(state = ChatState.READ))
        assertTrue(log.save() && log.messages[0].c == before + 1)
        assertTrue(log.cut(1000) && log.messages[0].sort > 1000)
        assertEquals(log.messages.size, ChatLog(dir, PEER, clock).messages.size)
        assertTrue(log.delete() && log.messages.isEmpty() && !File(dir, "$PEER.jsonl").exists())
    }

    /** A file of exactly 1200 lines loses nothing; one more line and it is trimmed. */
    @Test
    fun longFile() {
        val file = File(dir("long"), "$PEER.jsonl")
        fun line(i: Int, at: Int) = """{"id":"${"%032x".format(i)}","out":false,"text":"n","at":$at,"state":"read"}""" + "\n"
        file.writeText((0 until CHAT_LINES_MAX).joinToString("") { line(it, it + 1) })
        val clock = ChatClock()
        val log = ChatLog(file.parentFile!!, PEER, clock)
        assertTrue(log.messages.size == CHAT_LINES_MAX && log.unnumbered)
        assertEquals(listOf(1L, CHAT_LINES_MAX.toLong()), listOf(log.messages.first().c, log.messages.last().c))
        file.appendText(line(9999, 9999))
        val trimmed = ChatLog(file.parentFile!!, PEER, clock)
        assertTrue(trimmed.messages.size == CHAT_KEEP && trimmed.messages[0].at == 202L && !trimmed.unnumbered)
        assertEquals(CHAT_KEEP, file.readLines().size)
    }

    @Test
    fun merge() {
        val dir = dir("merge")
        val clock = ChatClock()
        var log = ChatLog(dir, PEER, clock)
        var a = message(1, true, ChatState.WAITING, 100, "one").copy(sort = 100)
        val b = message(2, true, ChatState.WAITING, 50, "two").copy(sort = 50)
        assertEquals(true, log.merge(a))
        assertEquals(true, log.merge(b))
        assertTrue(log.messages[0].id == b.id && clock.last == 2L)
        assertEquals(false, log.merge(a))
        assertEquals(false, log.merge(b))
        assertEquals(2L, clock.last)
        a = a.copy(state = ChatState.SEEN)
        assertEquals(true, log.merge(a))
        a = a.copy(state = ChatState.DELIVERED) // never back
        assertEquals(false, log.merge(a))
        assertTrue(log.messages[1].state == ChatState.SEEN && log.messages[1].c == 3L)
        a = a.copy(told = true)
        assertEquals(true, log.merge(a))
        a = a.copy(sort = 10)
        assertEquals(true, log.merge(a))
        assertTrue(log.messages[0].id == a.id && log.messages[0].state == ChatState.SEEN)
        assertEquals(false, log.merge(a.copy(sort = 500))) // a later place is no news
        assertEquals(true, log.merge(a.copy(gone = true)))
        assertTrue(log.messages[0].gone && log.messages[0].text.isEmpty() && log.messages.size == 2)
        assertEquals(false, log.merge(a))
        log = ChatLog(dir, PEER, clock)
        assertTrue(log.messages.size == 2 && log.messages[0].gone && log.messages[0].told)
        assertTrue(log.delete())
        repeat(CHAT_KEEP) { add(log, 100 + it, 1000L + it) }
        assertEquals(false, log.merge(message(9, false, ChatState.READ, 5, "old"))) // older than all of a full contact
        assertEquals(CHAT_KEEP, log.messages.size)
    }

    private fun open(dir: File) = ChatContacts.open(dir, OWN, listOf(PAIRED))

    @Test
    fun contacts() {
        val dir = File(root, "contacts")
        var cs = open(dir)!!
        assertTrue(cs.all.isEmpty() && cs.epoch.length == 16)
        assertFalse(File(root, "contacts.before-3").exists()) // nothing to keep of a new installation
        assertNull(cs.get("../x"))
        var k = cs.get(PEER)!!
        assertTrue(cs.find(PEER) === k && cs.get(PEER) === k)
        k.talk = ChatTalk.OFF
        k.accepted = true
        k.cleared = 7
        k.name = "Karim"
        cs.changed(k)
        assertTrue(k.ver == 1L && k.dev == OWN && k.c == cs.clock.last && cs.save())
        val epoch = cs.epoch
        val clock = cs.clock.last
        cs = open(dir)!!
        k = cs.find(PEER)!!
        assertTrue(cs.epoch == epoch && cs.clock.last == clock && k.talk == ChatTalk.OFF && k.cleared == 7L)

        // The larger (ver, dev) wins whole; the same again changes nothing.
        var theirs = k.copy()
        fun record(expect: Boolean) = assertEquals(expect, cs.merge(theirs.json(record = true)))
        fun ours() = cs.find(PEER)!!
        record(false)
        theirs.name = "Other"
        record(false)
        theirs.dev = "00000000000000000000000000000002"
        record(true)
        record(false)
        assertTrue(ours().name == "Other" && ours().c == cs.clock.last && ours().c > clock)
        theirs = theirs.copy(ver = 9, blocked = true)
        record(true)
        theirs = theirs.copy(ver = 8, blocked = false)
        record(false)
        assertTrue(ours().blocked && ours().ver == 9L)

        // A card follows its own rule, whatever the ver.
        val p = Person(File(root, "person"), OWN)
        p.refresh("first", emptyList())
        val first = p.card.value
        assertTrue(p.refresh("second", emptyList()))
        val second = p.card.value
        theirs = ours().copy(ver = 1, card = first)
        record(true)
        theirs.card = second
        record(true)
        theirs.card = first
        record(false)
        assertTrue(ours().card!!.name == "second" && ours().ver == 9L)
        theirs = theirs.copy(ver = 10, card = null) // a record without one keeps ours
        record(true)
        assertTrue(ours().card != null && cs.save())
        assertEquals("second", open(dir)!!.find(PEER)!!.card!!.name)

        // Full: the oldest without messages, not blocked and not accepted, goes.
        val crowd = File(root, "crowd")
        cs = open(crowd)!!
        fun id(i: Int) = "%032x".format(i)
        repeat(CHAT_CONTACTS_MAX) {
            val each = cs.get(id(it + 100))!!
            each.blocked = it == 0
            each.accepted = it == 1
        }
        File(crowd, "${id(102)}.jsonl").writeText("x\n")
        assertTrue(cs.get(PEER) != null && cs.all.size == CHAT_CONTACTS_MAX)
        assertTrue(cs.find(id(103)) == null && cs.find(id(102)) != null)
        cs.all.forEach { it.accepted = true }
        assertTrue(cs.get(FULL) == null && cs.all.size == CHAT_CONTACTS_MAX)
    }

    @Test
    fun join() {
        val cs = open(File(root, "join"))!!
        val a = cs.get(PEER)!!
        val b = cs.get(FULL)!!
        a.accepted = true
        a.name = "Karim"
        b.blocked = true
        b.cleared = 2
        val x = cs.log(PEER)
        val y = cs.log(FULL)
        add(x, 1, 1) // cleared in the other one
        add(x, 3, 30)
        add(x, 5, 50)
        add(y, 4, 40)
        add(y, 5, 50) // in both
        assertFalse(cs.join(PEER, PEER))
        assertFalse(cs.join(ACCEPTED, FULL))
        assertTrue(cs.join(PEER, FULL))
        assertTrue(a.to == FULL && a.accepted && a.blocked && b.accepted && b.blocked && b.name == "Karim")
        assertEquals(listOf(30L, 40L, 50L), cs.log(FULL).messages.map { it.at })
        assertTrue(cs.log(PEER).messages.isEmpty())
        val clock = cs.clock.last
        assertTrue(cs.join(PEER, FULL) && cs.clock.last == clock)
    }

    private fun line(i: Int, out: Boolean, state: String, at: Int) =
        """{"id":"${"%032x".format(i)}","out":$out,"text":"message $i","at":$at,"state":"$state"}""" + "\n"

    /** A folder as version 2.x leaves it: <name>/chat. */
    private fun version1(name: String): File {
        val dir = dir("$name/chat")
        File(dir, "chat.json").writeText(
            """{"v":1,"accepted":["$ACCEPTED","$PAIRED"],"blocked":["$BLOCKED"],""" +
                """"names":{"$PEER":"Karim","$BLOCKED":"Spam","$PAIRED":"My phone"}}"""
        )
        File(dir, "$PEER.jsonl").writeText(
            line(2, false, "new", 200) + line(1, true, "delivered", 100) + "{broken\n" + line(3, true, "waiting", 300) +
                "{\"id\":\"cut"
        )
        File(dir, "$PAIRED.jsonl").writeText(line(10, true, "delivered", 1))
        File(dir, "$FULL.jsonl").writeText((0 until CHAT_LINES_MAX).joinToString("") { line(1000 + it, false, "read", it + 1) })
        return dir
    }

    private val original by lazy { version1("original") }

    private fun same(a: File, b: File) = a.isFile && b.isFile && a.readBytes().contentEquals(b.readBytes())

    private fun backup(dir: File) = File(dir.parentFile, "chat.before-3")

    private fun assertMoved(dir: File) {
        val cs = open(dir)!!
        assertEquals(4, cs.all.size)
        val peer = cs.find(PEER)!!
        assertTrue(!peer.accepted && peer.name == "Karim" && peer.ver == 1L)
        assertTrue(cs.find(BLOCKED)!!.blocked && cs.find(BLOCKED)!!.name == "Spam")
        assertTrue(cs.find(ACCEPTED)!!.accepted && cs.find(FULL) != null && cs.find(PAIRED) == null)
        val own = ChatLog(File(dir, "own"), PAIRED, cs.clock)
        val logs = listOf(cs.log(PEER), cs.log(FULL), own)
        assertEquals(listOf(3, CHAT_LINES_MAX, 1), logs.map { it.messages.size })
        assertFalse(File(dir, "$PAIRED.jsonl").exists())
        // Every message has a number of its own, none above the store's.
        val numbers = logs.flatMap { log -> log.messages.map { it.c } }
        assertTrue(logs.none { it.unnumbered } && numbers.toSet().size == numbers.size)
        assertTrue(numbers.all { it > 0 && it <= cs.clock.last })
        assertTrue(same(File(dir, "chat.json"), File(original, "chat.json")))
        for (name in V1_FILES) assertTrue(name, same(File(backup(dir), name), File(original, name)))
    }

    @Test
    fun move() {
        val dir = version1("move")
        var cs = open(dir)!!
        val log = cs.log(PEER)
        assertEquals(listOf(100L, 200L, 300L), log.messages.map { it.sort })
        assertEquals(ChatState.WAITING, log.messages[2].state)
        assertMoved(dir)

        // A second run changes nothing.
        val list = File(dir, "contacts.json")
        val full = File(dir, "$FULL.jsonl")
        val before = list.readText() to full.readText()
        cs = open(dir)!!
        val epoch = cs.epoch
        assertEquals(before, list.readText() to full.readText())

        // A lost list is made again from the histories; the first copy is left alone.
        list.writeText("{nonsense")
        cs = open(dir)!!
        assertNotEquals(epoch, cs.epoch)
        assertTrue(cs.all.size == 4 && cs.find(BLOCKED)!!.blocked)
        for (name in V1_FILES) assertTrue(same(File(backup(dir), name), File(original, name)))

        // Version 1 wrote again for a paired device that was already moved: both are kept.
        assertTrue(list.delete())
        File(dir, "$PAIRED.jsonl").writeText(line(11, false, "new", 2))
        cs = open(dir)!!
        assertEquals(2, ChatLog(File(dir, "own"), PAIRED, cs.clock).messages.size)
    }

    @Test
    fun interrupted() {
        var stop = 1
        while (true) {
            val dir = version1("cut$stop")
            var steps = 0
            chatStoreStep = { if (++steps == stop) throw Stopped() } // as if the app ended
            val done = try {
                assertNotNull(open(dir))
                true
            } catch (_: Stopped) {
                false
            }
            chatStoreStep = {}
            assertMoved(dir)
            if (done) break
            assertTrue(++stop < 100)
        }
        // Each file copied and the copy named, one move, three rewrites, the list.
        assertTrue(stop > 10)
    }

    /** Every file of the original is still there as it was, in the folder or in its copy. */
    private fun assertUntouched(dir: File) {
        for (name in V1_FILES) {
            assertTrue(name, same(File(dir, name), File(original, name)) || same(File(backup(dir), name), File(original, name)))
        }
        assertFalse(File(dir, "contacts.json").exists())
    }

    @Test
    fun readOnly() {
        assumeFalse(System.getProperty("user.name") == "root") // nothing is read-only then
        val dir = version1("locked")
        assertTrue(dir.parentFile!!.setWritable(false)) // no copy can be made
        assertNull(open(dir))
        assertUntouched(dir)
        assertTrue(dir.parentFile!!.setWritable(true) && dir.setWritable(false)) // copied, but nothing can be moved
        assertNull(open(dir))
        assertUntouched(dir)
        assertTrue(dir.setWritable(true))
        assertMoved(dir)
    }
}
