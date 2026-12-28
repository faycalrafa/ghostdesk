package com.ghostdesk.android

import com.ghostdesk.android.face.FACE_MAX
import com.ghostdesk.android.face.FaceHead
import com.ghostdesk.android.face.FacePeople
import com.ghostdesk.android.face.FaceService
import com.ghostdesk.android.face.FaceStore
import com.ghostdesk.android.face.faceCut
import com.ghostdesk.android.face.faceDigest
import com.ghostdesk.android.face.faceJpegOk
import com.ghostdesk.android.face.faceStrip
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriends
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.receiveFiles
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.nio.file.Files
import java.util.Base64
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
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

private val fixture: JsonObject by lazy {
    checkNotNull(FaceTest::class.java.classLoader?.getResourceAsStream("face.json"))
        .use { Json.parseToJsonElement(it.readBytes().toString(Charsets.UTF_8)).jsonObject }
}
private val jpeg: ByteArray by lazy { Base64.getDecoder().decode(fixture.getValue("jpeg").jsonPrimitive.content) }

private fun segment(data: ByteArray, marker: Int): Int {
    var i = 2
    while (data[i + 1] != marker.toByte()) i += 2 + ((data[i + 2].toInt() and 0xFF) shl 8 or (data[i + 3].toInt() and 0xFF))
    return i
}

/** Another picture: the same but for one byte of its tables. */
private fun variant(n: Int) = jpeg.copyOf().also { it[segment(it, 0xDB) + 5] = (it[segment(it, 0xDB) + 5] + n).toByte() }

private fun wide() = jpeg.copyOf().also {
    val at = segment(it, 0xC0)
    it[at + 5] = 2
    it[at + 6] = 0
    it[at + 7] = 2
    it[at + 8] = 0
}

private fun withSegment(marker: Int) = jpeg.copyOfRange(0, 2) +
    byteArrayOf(-1, marker.toByte(), 0, 8, 'E'.code.toByte(), 'x'.code.toByte(), 'i'.code.toByte(), 'f'.code.toByte(), 0, 0) +
    jpeg.copyOfRange(2, jpeg.size)

private fun large(size: Int) = jpeg.copyOf(size).also {
    it.fill(0, jpeg.size - 2)
    it[size - 2] = -1
    it[size - 1] = -39
}

private fun until(what: String, check: () -> Boolean) {
    val end = System.nanoTime() + 30_000_000_000
    while (!check()) {
        assertTrue(what, System.nanoTime() < end)
        Thread.sleep(20)
    }
}

/** A device that says what it likes. */
private class BareFace : NearbyServiceHandler {
    override val name = "face"
    @Volatile var send: ByteArray? = null
    val ends = LinkedBlockingQueue<String>()
    override fun judge(ask: NearbyServiceAsk) = NearbyVerdict.LetIn()
    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
        if (channel.incoming) return
        send?.let { data ->
            channel.send(0xA8, data)
            channel.send(buildJsonObject { put("t", "end") })
        }
        channel.close("ended")
    }
    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) = Unit
    override fun onClose(channel: NearbyChannel, reason: String) { if (!channel.incoming) ends.add(reason) }
}

/**
 * The phone's part of the step `face` of `nearby-e2e.py --android`: both set a picture and each takes the other's. The
 * host is a friend of the phone.
 */
internal fun faceStory(folder: File, services: NearbyServices, person: Person, friends: NearbyFriends, host: NearbyDevice) {
    val face = FaceService(File(folder, "faces"), services, object : FacePeople {
        override fun card() = person.card.value
        override fun sign(data: ByteArray) = person.sign(data)
        override fun paired(device: String) = false
        override fun friend(device: String) = friends.find(device)?.person
        override fun friends() = friends.list.value.mapTo(HashSet()) { it.person }
        override fun contact(device: String): Pair<String, Boolean>? = null
        override fun knows(device: String) = false
    }, { listOf(host) }, 200)
    services.register(face)
    assertNull(face.set(variant(1)))
    File(folder, "face set").createNewFile()
    val theirs = friends.list.value.single().person
    until("the host's picture") { face.faces.value[theirs] == faceDigest(jpeg) }
    File(folder, "face got").createNewFile()
    until("the host has ours") { File(folder, "face seen").exists() }
    face.stop()
}

/** Profile pictures between peers on loopback: own devices, friends and who is neither (R14). */
class FaceTest {
    private val here = InetAddress.getByName("127.0.0.1")
    private val root = Files.createTempDirectory("faces").toFile()
    private val sides = mutableListOf<Side>()

    private inner class Side(val name: String) {
        val id = testIdentity()
        val listener = ServerSocket(0, 50, here)
        val own = CopyOnWriteArrayList<Side>()
        val friendly = CopyOnWriteArrayList<Side>()
        val seen = CopyOnWriteArrayList<Side>()
        val person = Person(File(root, name), id.id).apply { refresh(name, emptyList()) }
        var face: FaceService? = null
        val services = NearbyServices(
            { name }, { "" }, { device, _, _ -> nearbyConnect(here, device.port, device.id, id) },
            { peer -> if (own.any { it.id.id == peer }) NearbyPaired(peer, "Known", "phone", 0) else null }, { false }, { true }, { true },
            friend = { peer -> friendly.any { it.id.id == peer } }
        )
        val device get() = NearbyDevice(id.id, name, "phone", here, listener.localPort)
        val folder = File(root, "$name-faces")
        val who get() = person.card.value.id

        init {
            sides += this
            val guard = NearbyGuard()
            background {
                while (true) {
                    val socket = listener.accept()
                    background {
                        val visit = guard.enter(socket.inetAddress, socket.localAddress)!!
                        receiveFiles(socket, visit, id, { true }, MemoryStore(), Recorder(), services = services)
                    }
                }
            }
        }

        fun service() = FaceService(folder, services, object : FacePeople {
            override fun card() = person.card.value
            override fun sign(data: ByteArray) = person.sign(data)
            override fun paired(device: String) = own.any { it.id.id == device }
            override fun friend(device: String) = friendly.find { it.id.id == device }?.who
            override fun friends() = friendly.mapTo(HashSet()) { it.who }
            override fun contact(device: String): Pair<String, Boolean>? = null
            override fun knows(device: String) = false
        }, { seen.map { it.device } }, 100).also {
            services.register(it)
            face = it
        }

        fun shows(of: Side, data: ByteArray?) = face!!.faces.value[of.who] == data?.let(::faceDigest)
    }

    @After
    fun close() {
        for (side in sides) {
            side.face?.stop()
            side.services.closeAll()
            side.listener.close()
        }
        root.deleteRecursively()
    }

    @Test
    fun picturesAreCheckedAndCut() {
        assertTrue(faceJpegOk(jpeg))
        assertTrue(faceJpegOk(large(FACE_MAX)))
        for (bad in listOf(large(FACE_MAX + 1), wide(), withSegment(0xE1), withSegment(0xFE), jpeg.copyOf(jpeg.size - 2), "PNG!".toByteArray())) {
            assertFalse(faceJpegOk(bad))
        }
        assertArrayEquals(jpeg, faceStrip(jpeg))
        assertArrayEquals(jpeg, faceStrip(withSegment(0xE2)))
        assertArrayEquals(jpeg, faceStrip(withSegment(0xFE)))
        assertEquals(faceCut(400, 200, 1f, 200f, 100f).let { Triple(it.x, it.y, it.side) }, Triple(100, 0, 200))
        assertEquals(faceCut(400, 200, 9f, 0f, 999f).let { Triple(it.x, it.y, it.side) }, Triple(0, 150, 50))
    }

    @Test
    fun headsAreThoseOfTheFixture() {
        val head = fixture.getValue("head").jsonObject
        val at = head.getValue("at").jsonPrimitive.content.toLong()
        assertEquals(faceDigest(jpeg), FaceHead.parse(head, at)!!.sha)
        assertEquals("", FaceHead.parse(fixture.getValue("removed").jsonObject, at + 100)!!.sha)
        assertNotNull(FaceHead.parse(head, at - 600))
        assertNull(FaceHead.parse(head, at - 601))
    }

    @Test
    fun picturesPassToFriendsAndOwnDevices() {
        val a = Side("face-a")
        val b = Side("face-b")
        val c = Side("face-c") // a's own second device
        val joined = c.person.adopt(a.person.share()) || a.person.adopt(c.person.share())
        assertTrue(joined)
        a.person.refresh(a.name, listOf(c.id.id))
        c.person.refresh(c.name, listOf(a.id.id))
        assertEquals(a.who, c.who)
        a.own += c
        c.own += a
        a.friendly += b
        b.friendly += a
        a.seen += listOf(b, c)
        val mine = a.service()
        val theirs = b.service()
        val second = c.service()

        val one = variant(0)
        val two = variant(1)
        val three = variant(2)
        assertNull(mine.set(one))
        assertArrayEquals(one, mine.read(a.who))
        until("the friend has it") { b.shows(a, one) && theirs.read(a.who)?.contentEquals(one) == true }
        until("the own device has it") { c.shows(c, one) }
        assertNull(theirs.set(two))
        b.seen += a
        until("back from the friend") { a.shows(b, two) && mine.read(b.who)!!.contentEquals(two) }
        // The later one of the own devices wins everywhere.
        c.seen += a
        assertNull(second.set(three))
        until("the later one") { a.shows(a, three) && b.shows(a, three) }
        assertNull(mine.clear())
        assertTrue(a.shows(a, null))
        assertNull(mine.read(a.who))
        until("removed there") { b.shows(a, null) && c.shows(c, null) }

        for (bad in listOf(wide(), withSegment(0xE1), large(50 * 1024))) assertEquals("This picture cannot be used.", mine.set(bad))
        assertTrue(a.shows(a, null))
    }

    @Test
    fun othersAreRefusedAndEndedFriendshipsForgotten() {
        val a = Side("face-a")
        val f = Side("face-f") // a friend, bare
        val g = Side("face-g") // another person
        val e = Side("face-e") // a stranger
        a.friendly += f
        f.friendly += a
        val mine = a.service()
        val bare = listOf(f, e).associateWith { side -> BareFace().also { side.services.register(it) } }

        fun says(side: Side, head: FaceHead, data: ByteArray?, reason: String = "ended") {
            val args = buildJsonObject {
                put("v", 1)
                put("head", head.json())
                put("have", "")
            }
            bare.getValue(side).send = data
            assertNull(side.services.open(a.device, "face", args) { channel, why -> if (channel == null) bare.getValue(side).ends.add(why) })
            assertEquals(reason, bare.getValue(side).ends.poll(20, TimeUnit.SECONDS))
            Thread.sleep(300)
        }
        fun head(side: Side, data: ByteArray, at: Long) = FaceHead.sign(side.person.card.value, faceDigest(data), at, side.person::sign)!!

        val now = System.currentTimeMillis() / 1000
        says(f, head(f, jpeg, now).let { it.copy(at = it.at + 1) }, jpeg) // the signature no longer fits
        says(f, head(g, jpeg, now + 10), jpeg) // another person's, whoever brings it
        says(f, head(f, jpeg, now + 700), jpeg) // too far ahead
        for (bad in listOf(large(50 * 1024), wide(), withSegment(0xE1))) says(f, head(f, bad, now), bad)
        says(f, head(f, wide(), now), jpeg) // not the picture it says
        assertTrue(mine.faces.value.isEmpty())

        says(f, head(f, jpeg, now), jpeg)
        until("taken") { a.shows(f, jpeg) }
        says(e, head(e, jpeg, now), jpeg, "unpaired")
        assertNull(mine.read(e.who))

        // What is on disk is read again.
        assertTrue(FaceStore(a.folder).find(f.who)!!.friend)
        a.friendly.clear()
        until("forgotten") { !File(a.folder, "${f.who}.json").exists() }
        assertFalse(File(a.folder, "${f.who}.jpg").exists())
        assertNull(mine.read(f.who))
    }
}
