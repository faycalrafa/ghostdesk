package com.ghostdesk.android

import com.ghostdesk.android.chat.ChatMail
import com.ghostdesk.android.chat.ChatRelay
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.PreparedPhoto
import com.ghostdesk.android.chat.chatJobId
import com.ghostdesk.android.chat.chatMailOpen
import com.ghostdesk.android.chat.chatMailSeal
import com.ghostdesk.android.chat.sendPhoto
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.NodeKey
import com.ghostdesk.android.nearby.NodeService
import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.PersonCard
import java.io.File
import java.nio.file.Files
import java.security.Signature
import java.util.Base64
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

private const val OWN = "0123456789abcdef0123456789abcde0"
private const val OTHER = "0123456789abcdef0123456789abcde1"

/** As test_mail.c. */
class MailTest {
    private val folder = Files.createTempDirectory("mail").toFile()
    private val net = ChatNet(File(folder, "net"))

    @After
    fun close() {
        net.close()
        folder.deleteRecursively()
    }

    private fun person(name: String, own: String = OWN) = Person(File(folder, name).apply { mkdirs() }, own)

    private fun JsonObject.text(key: String) = getValue(key).jsonPrimitive.content

    private fun note(id: String, text: String) = buildJsonObject { put("t", "msg"); put("id", id); put("text", text); put("at", 1) }

    /** The fixture's receiver, with its earlier key kept since [oldAt]. */
    private fun fixturePerson(receiver: JsonObject, oldAt: Long): Person {
        val dir = File(folder, "fixture").apply { mkdirs() }
        File(dir, "person.json").writeText(buildJsonObject {
            put("v", 1); put("secret", receiver.text("secret")); put("since", 1); put("gen", 1)
            put("was", JsonArray(emptyList())); put("dropped", JsonArray(emptyList()))
            put("old", buildJsonArray {
                add(buildJsonObject { put("key", receiver.text("earlierKey")); put("secret", receiver.text("earlierSecret")); put("at", oldAt) })
            })
            put("card", receiver.getValue("card"))
        }.toString())
        return Person(dir, OWN)
    }

    @Test
    fun vectors() {
        val root = Json.parseToJsonElement(javaClass.getResource("/mail.json")!!.readText()).jsonObject
        val receiver = root.getValue("receiver").jsonObject
        val writer = PersonCard.parse(root.getValue("writer").jsonObject.getValue("card").jsonObject)!!
        val jobs = root.getValue("jobs").jsonArray.map { it.jsonObject }
        val now = System.currentTimeMillis() / 1000
        val p = fixturePerson(receiver, now)
        assertEquals(3, jobs.size)
        jobs.forEachIndexed { i, j ->
            val sealed = Base64.getDecoder().decode(j.text("sealed"))
            val mail = chatMailOpen(p, sealed, j.text("job"))!!
            assertEquals(writer, mail.card)
            assertEquals(j.text("id"), mail.message.text("id"))
            assertEquals(j.text("text"), mail.message.text("text"))
            assertTrue(mail.media.contentEquals(Base64.getDecoder().decode(j.text("media"))))
            for (at in intArrayOf(0, 1, 40, 66, 78, sealed.size / 2, sealed.size - 1)) {
                val broken = sealed.copyOf().also { it[at] = (it[at].toInt() xor 1).toByte() }
                assertNull(chatMailOpen(p, broken, j.text("job")))
            }
            assertNull(chatMailOpen(p, sealed.copyOf(sealed.size - 1), j.text("job")))
            assertNull(chatMailOpen(p, sealed, jobs[(i + 1) % 3].text("job")))
        }
        val late = fixturePerson(receiver, now - 15 * 24 * 3600)
        assertNull(chatMailOpen(late, Base64.getDecoder().decode(jobs[2].text("sealed")), jobs[2].text("job")))
    }

    @Test
    fun an_earlier_key_opens_after_taking_another_and_is_wiped_by_a_removal() {
        val writer = person("w")
        val receiver = person("r")
        val other = person("x", OTHER)
        val id = "%032x".format(9)
        val (job, data) = chatMailSeal(writer, receiver.card.value, id, note(id, "hi"), ByteArray(0))!!
        assertEquals(chatJobId(writer.card.value.id, receiver.card.value.id, id), job)
        assertNotNull(chatMailOpen(receiver, data, job))
        assertNull(chatMailOpen(other, data, job))
        assertNull(chatMailSeal(writer, receiver.card.value, id, note(id, "hi"), ByteArray((1 shl 20) + 1)))
        val (bigJob, big) = chatMailSeal(writer, receiver.card.value, id, note(id, "hi"), ByteArray(1 shl 20))!!
        assertNotNull(chatMailOpen(receiver, big, bigJob))
        assertTrue(other.drop("0123456789abcdef0123456789abcde2"))
        assertTrue(receiver.adopt(other.share()))
        assertNotNull(chatMailOpen(receiver, data, job))
        assertNotNull(chatMailOpen(person("r"), data, job)) // also after a restart
        val again = person("r")
        assertTrue(again.drop("0123456789abcdef0123456789abcde3"))
        assertNull(chatMailOpen(again, data, job))
    }

    private fun key(p: ChatPeer) = NodeKey({ p.identity.certificate.publicKey.encoded }) { data ->
        Signature.getInstance("SHA256withECDSA").run { initSign(p.identity.key); update(data); sign() }
    }

    private fun mail(p: ChatPeer, clock: AtomicLong): ChatMail {
        val made = ChatMail(p.chat, NodeService(p.services, { p.id }, key(p)), { p.person }, { NearbyWho.EVERYONE }, clock::get)
        p.services.register(made.node)
        return made
    }

    /** A node that says what it gets. */
    private class Node : NearbyServiceHandler {
        override val name = "node"
        val channels = LinkedBlockingQueue<NearbyChannel>()
        val got = LinkedBlockingQueue<Pair<Int, ByteArray>>()
        override fun judge(ask: NearbyServiceAsk) = NearbyVerdict.LetIn(buildJsonObject { put("v", 1); put("node", true) })
        override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
            channels.add(channel)
        }
        override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
            got.add(kind to data)
        }
        override fun onClose(channel: NearbyChannel, reason: String) = Unit

        fun json(): JsonObject {
            val (kind, data) = got.poll(20, TimeUnit.SECONDS)!!
            assertEquals(NearbyPacket.JSON, kind)
            return Json.parseToJsonElement(String(data)).jsonObject
        }

        fun open(to: ChatPeer, services: com.ghostdesk.android.nearby.NearbyServices): NearbyChannel {
            services.open(to.device, "node", buildJsonObject { put("v", 1); put("node", true) })
            return channels.poll(20, TimeUnit.SECONDS)!!
        }

        fun put(channel: NearbyChannel, job: String, to: String, data: ByteArray) {
            channel.send(buildJsonObject {
                put("t", "put"); put("job", job); put("to", buildJsonArray { add(JsonPrimitive(to)) })
                put("till", System.currentTimeMillis() / 1000 + 100); put("size", data.size)
            })
            channel.send(0x90, data)
            channel.send(buildJsonObject { put("t", "end"); put("job", job) })
        }
    }

    @Test
    fun a_node_carries_a_message_that_is_shown_once_and_then_delivered() {
        val a = net.peer("anna")
        val b = net.peer("ben")
        val n = net.peer("node")
        a.friendIds.add(b.id)
        b.friendIds.add(a.id)
        a.sees(b)
        assertNull(a.chat.send(b.id, "hello"))
        net.until("delivered") { a.said(b).map { it.state } == listOf(ChatState.DELIVERED) }
        val clock = AtomicLong(1000)
        val mine = mail(a, clock)
        val theirs = mail(b, AtomicLong(1000))
        val node = Node()
        n.services.register(node)

        a.sees(n)
        b.services.closeAll() // or the message would go over the chat channel that is still open
        Thread.sleep(1000)
        val person = b.person.card.value.id
        assertNull(a.chat.send(person, "through the node"))
        mine.devicesChanged(listOf(n.device))
        val toA = node.open(a, n.services)
        mine.run(clock.get())
        clock.addAndGet(10_000)
        mine.run(clock.get())
        val put = node.json()
        assertEquals("put", put.text("t"))
        val job = put.text("job")
        val size = put.text("size").toInt()
        var sealed = ByteArray(0)
        while (sealed.size < size) sealed += node.got.poll(20, TimeUnit.SECONDS)!!.also { assertEquals(0x90, it.first) }.second
        assertEquals("end", node.json().text("t"))
        fun last() = a.chat.threadOf(person).messages.last()
        assertFalse(last().held)
        toA.send(buildJsonObject { put("t", "kept"); put("job", job) })
        net.until("held") { last().held }
        assertEquals(ChatState.WAITING, last().state)

        val toB = node.open(b, n.services)
        val broken = sealed.copyOf().also { it[it.size - 1] = (it[it.size - 1].toInt() xor 1).toByte() }
        node.put(toB, job, b.id, broken)
        assertEquals("no", node.json().text("t")) // no `done` for a broken copy
        node.put(toB, job, b.id, sealed)
        val done = node.json()
        assertEquals("done", done.text("t"))
        node.put(toB, job, b.id, sealed)
        assertEquals("done", node.json().text("t")) // every time
        assertEquals(1, b.said(a).count { it.text == "through the node" })

        toA.send(done)
        net.until("delivered") { last().state == ChatState.DELIVERED }
        assertNotNull(theirs)
    }

    @Test
    fun a_stranger_is_heard_but_not_accepted_and_a_blocked_one_is_let_go() {
        val a = net.peer("anna")
        val b = net.peer("ben")
        val theirs = mail(b, AtomicLong(1000))
        val first = "%032x".format(10)
        val second = "%032x".format(11)
        val (job, data) = chatMailSeal(a.person, b.person.card.value, first, note(first, "from afar"), ByteArray(0))!!
        assertTrue(theirs.receive(job, data))
        val writer = a.person.card.value.id
        assertEquals(listOf("from afar"), b.chat.threadOf(writer).messages.map { it.text })
        assertNull(b.chat.block(writer))
        val (next, more) = chatMailSeal(a.person, b.person.card.value, second, note(second, "again"), ByteArray(0))!!
        assertTrue(theirs.receive(next, more))
        assertEquals(1, b.chat.threadOf(writer).messages.size)
    }

    @Test
    fun master_mailbox_carries_700kb_picture_both_ways_and_unknown_writer_notifies() {
        val a = net.peer("anna")
        val b = net.peer("ben")
        val c = net.peer("carol")
        a.friendIds.add(b.id)
        b.friendIds.add(a.id)
        a.sees(b)
        assertNull(a.chat.send(b.id, "hi"))
        net.until("delivered") { a.said(b).map { it.state } == listOf(ChatState.DELIVERED) }
        a.sees() // or it connects to them again, and the picture goes there
        b.services.closeAll()

        val clock = AtomicLong(1_000L)
        val aMail = mail(a, clock)
        val bMail = mail(b, AtomicLong(1_000L))
        val given = mutableListOf<Triple<String, List<String>, ByteArray>>()
        val nostr = mutableListOf<String>()
        aMail.relay = object : ChatRelay {
            override fun online() = true
            override fun nodeInReach() = false
            override fun want(id: String) = Unit
            override fun mail(job: String, devices: List<String>, data: ByteArray): Boolean {
                nostr.add(job)
                return true
            }
            override fun give(job: String, devices: List<String>, tillS: Long, data: ByteArray): Boolean {
                given.add(Triple(job, devices, data))
                return true
            }
        }

        // Phone sends a 700 KB photo: goes to caching nodes (not Nostr), and `kept` marks it held.
        val person = b.person.card.value.id
        val photo = byteArrayOf(-1, -40, -1) + ByteArray(700_000 - 3) { (it and 0x7F).toByte() }
        assertNull(a.chat.sendPhoto(person, PreparedPhoto("big.jpg", photo, 800, 600, ""), "big photo"))
        aMail.run(clock.get())
        assertTrue(given.isEmpty())
        clock.addAndGet(10_000L) // no node in reach -> after 10 s
        aMail.run(clock.get())
        assertEquals(1, given.size)
        assertTrue("700 KB must not go over Nostr", nostr.isEmpty())
        val (jobOut, _, sealedOut) = given.single()
        assertTrue(sealedOut.size > 700_000)
        val openedByPc = chatMailOpen(b.person, sealedOut, jobOut)!!
        assertArrayEquals(photo, openedByPc.media)
        aMail.relayedKept(jobOut)
        assertTrue(a.chat.threadOf(person).messages.last().held)

        // Small text message goes to both caching nodes and Nostr.
        assertNull(a.chat.send(person, "tiny"))
        aMail.run(clock.get())
        clock.addAndGet(10_000L)
        aMail.run(clock.get())
        assertEquals(2, given.size)
        assertEquals(1, nostr.size)

        // Computer sends a 700 KB photo to phone; taken twice is shown once and returns signed done.
        val pcMsgId = "%032x".format(77)
        val pcMsg = buildJsonObject {
            put("t", "msg"); put("id", pcMsgId); put("kind", "file"); put("text", "from pc"); put("at", 1_000)
            put("file", buildJsonObject {
                put("name", "pc.jpg"); put("mime", "image/jpeg"); put("size", photo.size)
                put("sha", java.security.MessageDigest.getInstance("SHA-256").digest(photo).joinToString("") { "%02x".format(it.toInt() and 0xFF) })
                put("w", 800); put("h", 600)
            })
        }
        val (jobIn, sealedIn) = chatMailSeal(b.person, a.person.card.value, pcMsgId, pcMsg, photo)!!
        val res1 = aMail.receiveRelayed(jobIn, sealedIn)!!
        val res2 = aMail.receiveRelayed(jobIn, sealedIn)!!
        assertEquals(1, a.said(b).count { it.text == "from pc" })
        assertTrue(res1.second.contains(""""sig":"""))
        assertEquals(res1.first, res2.first)
        val savedSha = a.said(b).single { it.text == "from pc" }.file!!.sha
        assertArrayEquals(photo, a.chat.files.media.file(savedSha)!!.readBytes())

        // Unknown writer goes the present way (accepted as first message, notifies).
        val cMsgId = "%032x".format(88)
        val (cJob, cSealed) = chatMailSeal(c.person, b.person.card.value, cMsgId, note(cMsgId, "stranger hi"), ByteArray(0))!!
        val cRes = bMail.receiveRelayed(cJob, cSealed)!!
        assertTrue(cRes.second.contains(""""job":"$cJob""""))
        assertEquals(listOf("stranger hi"), b.chat.threadOf(c.person.card.value.id).messages.map { it.text })
    }
}
