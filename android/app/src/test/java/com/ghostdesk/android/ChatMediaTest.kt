package com.ghostdesk.android

import com.ghostdesk.android.chat.CHAT_BLOB
import com.ghostdesk.android.chat.CHAT_GOT
import com.ghostdesk.android.chat.CHAT_SMALL
import com.ghostdesk.android.chat.ChatFiles
import com.ghostdesk.android.chat.ChatKind
import com.ghostdesk.android.chat.ChatMedia
import com.ghostdesk.android.chat.ChatService
import com.ghostdesk.android.chat.ChatSources
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.PictureLook
import com.ghostdesk.android.chat.PreparedPhoto
import com.ghostdesk.android.chat.chatPreview
import com.ghostdesk.android.chat.fetchTick
import com.ghostdesk.android.chat.here
import com.ghostdesk.android.chat.save
import com.ghostdesk.android.chat.sendFile
import com.ghostdesk.android.chat.sendPhoto
import com.ghostdesk.android.chat.sendVoice
import com.ghostdesk.android.chat.chatTransfer
import com.ghostdesk.android.chat.loadFetches
import com.ghostdesk.android.chat.pauseFetch
import com.ghostdesk.android.chat.pauseSend
import com.ghostdesk.android.chat.resumeFetch
import com.ghostdesk.android.chat.sends
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.receiveFiles
import java.io.ByteArrayOutputStream
import java.io.File
import java.net.ServerSocket
import java.nio.file.Files
import java.security.MessageDigest
import java.util.concurrent.CountDownLatch
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** As test_chat_media.c. */
class ChatMediaTest {
    private val folder = Files.createTempDirectory("media").toFile()
    private val net = ChatNet(folder)
    private val a = net.peer("a")
    private val b = net.peer("b")

    init {
        a.friendIds.add(b.id)
        b.friendIds.add(a.id)
        a.chat.devicesChanged(listOf(b.device))
        b.chat.devicesChanged(listOf(a.device))
    }

    @After
    fun close() = net.close()

    private fun sha(data: ByteArray) = MessageDigest.getInstance("SHA-256").digest(data).joinToString("") { "%02x".format(it) }

    private fun file(name: String, size: Int, seed: Int): File =
        File(folder, name).apply { writeBytes(ByteArray(size) { (it * 31 + seed + (it shr 9)).toByte() }) }

    private fun arrived(count: Int) =
        net.until("$count arrived") { a.said(b).count { it.out && it.state >= ChatState.DELIVERED } == count }

    /** [a] knows [b], and has no way to it. */
    private fun offline() {
        assertNull(a.chat.send(b.id, "hi"))
        arrived(1)
        a.services.closeAll()
        a.chat = a.start()
    }

    @Test
    fun smallMediaGoWithTheirMessage() {
        val picture = file("picture.bin", CHAT_SMALL.toInt(), 1)
        assertNull(a.chat.sendFile(b.id, picture.path, "look"))
        arrived(1)
        val got = b.said(a).single()
        assertTrue("stored before the acknowledgement", b.chat.here(got) && !got.lost)
        assertEquals(sha(picture.readBytes()), got.file!!.sha)
        assertEquals("look", got.text)
        assertNull(b.chat.save(a.id, got.id))
        assertArrayEquals(picture.readBytes(), File(b.downloads, "picture.bin").readBytes())

        assertNull(a.chat.sendPhoto(b.id, PreparedPhoto("shot.jpg", ByteArray(100) { 7 }, 4, 3, "/9j/")))
        assertNull(a.chat.sendVoice(b.id, ByteArray(50) { 1 }, 1000))
        arrived(3)
        val photo = b.said(a).first { it.file?.mime == "image/jpeg" }
        assertEquals("Photo" to 4, chatPreview(photo) to photo.file!!.w)
        val voice = b.said(a).first { it.kind == ChatKind.VOICE }
        assertEquals("Voice message" to 1000L, chatPreview(voice) to voice.file!!.ms)
        assertEquals("This file cannot be read.", a.chat.sendFile(b.id, File(folder, "nothing").path))
    }

    @Test
    fun aPictureSentAsAFileStaysTheOriginalAndBringsItsSmallPicture() {
        val small = file("scan.png", 300_000, 7)
        val large = file("poster.png", CHAT_SMALL.toInt() + 1, 8)
        assertNull(a.chat.sendFile(b.id, small.path, look = PictureLook(3000, 2000, "/9j/")))
        assertNull(a.chat.sendFile(b.id, large.path, look = PictureLook(4000, 3000, "/9j/")))
        arrived(2)
        val got = b.said(a).first { it.file!!.name == "scan.png" }.file!!
        assertEquals(sha(small.readBytes()), got.sha)
        assertEquals(Triple(3000, 2000, "/9j/"), Triple(got.w, got.h, got.thumb))
        val offer = b.said(a).first { it.file!!.name == "poster.png" }.file!!
        assertEquals("" to "/9j/", offer.sha to offer.thumb)
        assertEquals(CHAT_SMALL + 1, offer.size)
    }

    @Test
    fun aWrongHashIsAskedForTwiceThenLost() {
        val bent = file("bent.bin", 200_000, 2)
        offline()
        assertNull(a.chat.sendFile(b.id, bent.path))
        val kept = File(folder, "a/chat/media/${sha(bent.readBytes())}")
        kept.writeBytes(file("other.bin", 200_000, 3).readBytes()) // the same size, other bytes
        a.chat.devicesChanged(listOf(b.device))
        arrived(2)
        assertTrue(b.said(a).single { it.file != null }.lost)
        assertTrue("nothing is left", File(folder, "b/chat/media").list().orEmpty().isEmpty())
    }

    @Test
    fun aLargeFileIsOfferedAndOnlyItsReaderMayFetchItAsItWas() {
        val big = file("big.bin", 6 shl 20, 5)
        val over = file("over.bin", CHAT_SMALL.toInt() + 1, 4)
        assertNull(a.chat.sendFile(b.id, big.path))
        assertNull(a.chat.sendFile(b.id, over.path))
        arrived(2)
        val offer = b.said(a).first { it.file!!.name == "big.bin" }
        val other = b.said(a).first { it.file!!.name == "over.bin" }
        assertEquals(a.id to "", offer.file!!.holder to offer.file!!.sha)
        assertFalse(b.chat.here(offer))

        val stranger = net.peer("e")
        fun refused(from: ChatPeer, message: String): String {
            val why = LinkedBlockingQueue<String>()
            val args = buildJsonObject {
                put("v", 2)
                put("person", Json.encodeToJsonElement(com.ghostdesk.android.nearby.PersonCard.serializer(), from.person.card.value))
                put("fetch", message)
            }
            assertNull(from.services.open(a.device, "chat", args as JsonObject, Any()) { channel, reason ->
                why.add(if (channel == null) reason else "open")
            })
            return why.poll(20, TimeUnit.SECONDS)!!
        }
        assertEquals("missing", refused(stranger, offer.id))
        assertEquals("missing", refused(b, "0".repeat(32)))

        assertNull(b.chat.fetch(a.id, offer.id))
        net.until("saved") { b.chat.here(offer) }
        assertArrayEquals(big.readBytes(), File(b.downloads, "big.bin").readBytes())
        assertNull(b.chat.fetches.value.firstOrNull())

        assertTrue(over.setLastModified(1_000_000)) // the same bytes, another time
        assertNull(b.chat.fetch(a.id, other.id))
        net.until("failed") { b.chat.fetches.value.singleOrNull()?.state == "failed" }
        assertEquals("missing", b.chat.fetches.value.single().why)
        b.chat.stopFetch(other.id)
        assertTrue(b.chat.fetches.value.isEmpty())
        assertFalse(b.chat.here(other))
    }

    @Test
    fun aNameFromTheOtherSideStaysInDownloads() {
        val plain = file("plain.bin", 1000, 6)
        offline()
        assertNull(a.chat.sendFile(b.id, plain.path))
        val log = File(folder, "a/chat").listFiles()!!.single { it.name.endsWith(".jsonl") }
        log.writeText(log.readText().replace("plain.bin", "../../x"))
        a.chat = a.start()
        a.chat.devicesChanged(listOf(b.device))
        arrived(2)
        val got = b.said(a).single { it.file != null }
        assertEquals("../../x", got.file!!.name)
        assertNull(b.chat.save(a.id, got.id))
        assertTrue(File(b.downloads, "x").isFile)
        assertFalse(File(folder, "x").exists())
    }

    @Test
    fun theFolderNamesOnlyRightFilesAndKeepsWhatWaits() {
        val media = ChatMedia(File(folder, "m"))
        val first = media.add(ByteArray(1000) { 1 })!!
        val second = media.add(ByteArray(1000) { 2 })!!
        assertNull(media.add(ByteArray(CHAT_SMALL.toInt() + 1)))
        assertNull(media.begin("../x", 1))
        val wrong = "0".repeat(64)
        val long = media.begin(wrong, 4)!!
        val bent = media.begin(wrong, 4)!!
        long.write(ByteArray(5))
        assertFalse(long.finish())
        bent.write(ByteArray(4))
        assertFalse(bent.finish())
        assertFalse(media.has(wrong))
        media.trim(0) { it == first }
        assertNotNull(media.file(first))
        assertNull(media.file(second))
    }

    private fun testChat(peer: ChatPeer, clock: () -> Long, store: NearbyStore): ChatService = ChatService(
        File(folder, "${peer.name}/chat"), peer.services, { "" }, peer.owner,
        ChatFiles(File(folder, "${peer.name}/chat"), object : ChatSources {
            override fun source(uri: String) = null
        }, store),
        clock = clock
    )

    private fun fakeHolder(handler: NearbyServiceHandler): Pair<NearbyDevice, ServerSocket> {
        val fakeServices = NearbyServices(
            { a.name }, { "" }, { device, _, _ -> nearbyConnect(net.here, device.port, device.id, a.identity) },
            a.trust::find, a.trust::removed, { true }, { true }, friend = { it in a.friendIds }
        ).also { net.all.add(it); it.register(handler) }
        val server = ServerSocket(0, 20, net.here).also(net.listeners::add)
        background {
            while (!server.isClosed) {
                val socket = runCatching { server.accept() }.getOrNull() ?: break
                background {
                    val visit = NearbyGuard().enter(socket.inetAddress, socket.localAddress)!!
                    receiveFiles(socket, visit, a.identity, { true }, MemoryStore(), Recorder(), services = fakeServices)
                }
            }
        }
        return NearbyDevice(a.id, a.name, "phone", net.here, server.localPort) to server
    }

    /** Like ChatBlobs, waits for room: a full queue ends the channel as `slow`. */
    private fun push(channel: NearbyChannel, data: ByteArray, from: Int, to: Int) {
        for (at in from until to step 65_536) {
            while (channel.backlog >= 1 shl 20 && channel.open.value) Thread.sleep(5)
            channel.send(CHAT_BLOB, data.copyOfRange(at, minOf(at + 65_536, to)), owned = true)
        }
    }

    @Test
    fun resumeAfterCutAndAnswerWithoutFrom() {
        val data = file("resume.bin", 4 shl 20, 11).readBytes()
        val offer = file("resume.bin", data.size, 11)
        assertNull(a.chat.sendFile(b.id, offer.path))
        arrived(1)
        val msg = b.said(a).single()

        val askedFrom = LinkedBlockingQueue<Long>()
        val mode = AtomicInteger(0) // 0: cut at 3 MiB, 1: resume with from, 2: answer without from
        val receipt = AtomicLong(0L)
        val clock = AtomicLong(0L)
        val (fakeDevice, _) = fakeHolder(object : NearbyServiceHandler {
            override val name = "chat"
            override fun judge(ask: NearbyServiceAsk) = NearbyVerdict.LetIn(buildJsonObject { put("v", 2) })
            override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {
                val from = (ask.args["from"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull ?: -1L
                askedFrom.add(from)
                kotlin.concurrent.thread(isDaemon = true) {
                    when (mode.get()) {
                        0 -> {
                            receipt.set(0L)
                            channel.send(buildJsonObject { put("t", "blob"); put("id", msg.id); put("size", data.size.toLong()); put("from", 0L) })
                            push(channel, data, 0, 3 shl 20)
                            while (receipt.get() < 3L shl 20 && channel.open.value) Thread.sleep(5)
                            channel.close("connection")
                        }
                        1 -> {
                            channel.send(buildJsonObject { put("t", "blob"); put("id", msg.id); put("size", data.size.toLong()); put("from", from) })
                            push(channel, data, from.toInt(), data.size)
                        }
                        else -> {
                            channel.send(buildJsonObject { put("t", "blob"); put("id", msg.id); put("size", data.size.toLong()) })
                            push(channel, data, 0, data.size)
                        }
                    }
                }
            }
            override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
                if (kind == CHAT_GOT) receipt.set(java.nio.ByteBuffer.wrap(data).long)
            }
            override fun onClose(channel: NearbyChannel, reason: String) {}
        })
        b.chat = testChat(b, { clock.get() }, ChatDownloads(b.downloads))
        b.chat.devicesChanged(listOf(fakeDevice))

        // Part 1: cut at 3 MiB, keep partial bytes, ask again with from = 3 MiB.
        assertNull(b.chat.fetch(a.id, msg.id))
        assertEquals(0L, askedFrom.poll(10, TimeUnit.SECONDS))
        net.until("paused at 3 MiB") {
            val f = b.chat.fetches.value.singleOrNull()
            f != null && f.state == "waiting" && f.done == (3L shl 20)
        }
        mode.set(1)
        clock.addAndGet(2_000L)
        b.chat.fetchTick()
        assertEquals(3L shl 20, askedFrom.poll(10, TimeUnit.SECONDS))
        net.until("resumed and saved") { b.chat.fetches.value.isEmpty() }
        assertArrayEquals(data, File(b.downloads, "resume.bin").readBytes())

        // Part 2: holder answers without from after a cut -> reader restarts at 0.
        mode.set(0)
        assertNull(b.chat.fetch(a.id, msg.id))
        assertEquals(0L, askedFrom.poll(10, TimeUnit.SECONDS))
        net.until("paused again") {
            val f = b.chat.fetches.value.singleOrNull()
            f != null && f.state == "waiting" && f.done == (3L shl 20)
        }
        mode.set(2)
        clock.addAndGet(2_000L)
        b.chat.fetchTick()
        assertEquals(3L shl 20, askedFrom.poll(10, TimeUnit.SECONDS))
        net.until("restarted and saved") { b.chat.fetches.value.isEmpty() }
        assertArrayEquals(data, File(b.downloads, "resume.bin").readBytes())
    }

    @Test
    fun retriesBackOffAndDeviceChangeDoesNotReset() {
        val offer = file("retry.bin", CHAT_SMALL.toInt() + 1, 12)
        assertNull(a.chat.sendFile(b.id, offer.path))
        arrived(1)
        val msg = b.said(a).single()

        val clock = AtomicLong(0L)
        val asks = AtomicInteger(0)
        val (fakeDevice, _) = fakeHolder(object : NearbyServiceHandler {
            override val name = "chat"
            override fun judge(ask: NearbyServiceAsk): NearbyVerdict {
                asks.incrementAndGet()
                return NearbyVerdict.TurnAway("busy")
            }
            override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) {}
            override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {}
            override fun onClose(channel: NearbyChannel, reason: String) {}
        })
        b.chat = testChat(b, { clock.get() }, ChatDownloads(b.downloads))
        b.chat.devicesChanged(listOf(fakeDevice))

        assertNull(b.chat.fetch(a.id, msg.id))
        net.until("first refusal") { b.chat.fetches.value.singleOrNull()?.state == "waiting" }
        assertEquals(1, asks.get())
        // Device change does not reset backoff.
        b.chat.devicesChanged(listOf(fakeDevice))
        Thread.sleep(100)
        assertEquals(1, asks.get())
        for ((step, wait) in listOf(2_000L, 4_000L, 8_000L, 16_000L).withIndex()) {
            val expected = step + 2
            clock.addAndGet(wait - 1L)
            b.chat.fetchTick()
            Thread.sleep(80)
            assertEquals("early before ${wait}ms", expected - 1, asks.get())
            clock.addAndGet(1L)
            b.chat.fetchTick()
            net.until("refusal $expected") { asks.get() == expected && b.chat.fetches.value.singleOrNull()?.state == "waiting" }
        }
    }

    @Test
    fun chatSendReturnsWhileSaverWriteBlocks() {
        val data = file("block.bin", CHAT_SMALL.toInt() + 1, 13).readBytes()
        val offer = file("block.bin", data.size, 13)
        assertNull(a.chat.sendFile(b.id, offer.path))
        arrived(1)
        val msg = b.said(a).single()

        val entered = CountDownLatch(1)
        val release = CountDownLatch(1)
        val store = object : NearbyStore {
            override fun freeBytes() = Long.MAX_VALUE
            override fun create(name: String) = object : NearbyStore.Saver {
                private val bytes = ByteArrayOutputStream()
                private val target = File(b.downloads.apply { mkdirs() }, name)
                override fun write(buffer: ByteArray, count: Int) {
                    if (entered.count > 0) {
                        entered.countDown()
                        release.await(5, TimeUnit.SECONDS)
                    }
                    bytes.write(buffer, 0, count)
                }
                override fun commit() = target.writeBytes(bytes.toByteArray())
                override fun discard() {}
                override val location: String get() = target.path
            }
        }
        b.chat = testChat(b, { System.nanoTime() / 1_000_000 }, store)
        b.chat.devicesChanged(listOf(a.device))
        assertNull(b.chat.fetch(a.id, msg.id))
        assertTrue("saver write started", entered.await(10, TimeUnit.SECONDS))
        val began = System.nanoTime()
        assertNull(b.chat.send(a.id, "still responsive"))
        val tookMs = (System.nanoTime() - began) / 1_000_000
        assertTrue("chat.send blocked for ${tookMs}ms", tookMs < 500L)
        release.countDown()
        net.until("saved after unblock") { b.chat.fetches.value.isEmpty() }
    }

    /** R27: paused at either end, and stopped with its app, a download goes on from the bytes it has. */
    @Test
    fun aDownloadPausesAndSurvivesARestart() {
        val data = file("goes.bin", 24 shl 20, 5)
        assertNull(a.chat.sendFile(b.id, data.path))
        arrived(1)
        val id = b.said(a).single().id
        val store = PartStore(b.downloads).apply { onWrite = { Thread.sleep(2) } } // slow enough to be stopped
        val told = java.util.concurrent.CopyOnWriteArrayList<String>()
        chatTransfer = { told.add("${it.id.substringBefore(':')} ${it.state}") }
        fun reader() = ChatService(
            File(folder, "b/chat"), b.services, { "" }, b.owner, ChatFiles(File(folder, "b/chat"), object : ChatSources { override fun source(uri: String) = null }, store)
        ).also { b.chat = it; it.loadFetches(); it.devicesChanged(listOf(a.device)) }
        fun now() = b.chat.fetches.value.single()
        fun moves(past: Long) = net.until("past $past") { now().done > past }
        reader()
        assertNull(b.chat.fetch(a.id, id))
        moves(2L shl 20)
        b.chat.pauseFetch(id)
        assertEquals("paused" to "me", now().state to now().by)
        net.until("the holder hears it") { a.chat.sends.value.single().let { it.state == "paused" && it.by == "them" } }
        val kept = now().done
        Thread.sleep(300)
        assertEquals(kept, now().done)
        b.services.closeAll()
        reader() // as after a restart: paused by its owner, it stays so
        assertEquals("paused" to kept, now().state to now().done)
        b.chat.resumeFetch(id)
        moves(kept + (2 shl 20))
        assertTrue(a.chat.pauseSend(id, true))
        net.until("paused by the holder") { now().let { it.state == "paused" && it.by == "them" } }
        b.chat.resumeFetch(id) // asked again, the holder still says no
        net.until("still paused") { now().state == "paused" }
        assertTrue(a.chat.pauseSend(id, false))
        b.chat.resumeFetch(id)
        val before = now().done
        moves(before + (2 shl 20))
        assertEquals(1, store.parts().size)
        store.onWrite = {}
        net.until("saved") { b.chat.fetches.value.isEmpty() }
        assertArrayEquals(data.readBytes(), File(b.chat.files.savedAt(id)).readBytes())
        assertTrue(store.parts().isEmpty())
        net.until("both lists hear the end") { "chat done" in told && "sent done" in told }
        assertFalse(a.chat.pauseSend("f".repeat(32), true))
        chatTransfer = {}
    }

    @Test
    fun aPartThatIsGoneStartsAgainAndAnOldOneIsRemoved() {
        val part = File(folder, "old.part").apply { writeText("12345") }
        val dropped = mutableListOf<String>()
        val store = com.ghostdesk.android.chat.ChatFetchStore(File(folder, "f.json"))
        val now = System.currentTimeMillis()
        fun saved(message: String, at: Long) = com.ghostdesk.android.chat.SavedFetch(message, "c", "h", "n", 100, 5, part.path, "", at)
        store.save(listOf(saved("new", now), saved("old", now - com.ghostdesk.android.chat.FETCH_KEEP_MS - 1)))
        assertEquals(listOf("new"), store.load(now) { dropped += it }.map { it.message })
        assertEquals(listOf(part.path), dropped.toList())
    }
}
