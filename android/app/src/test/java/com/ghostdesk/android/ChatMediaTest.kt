package com.ghostdesk.android

import com.ghostdesk.android.chat.CHAT_SMALL
import com.ghostdesk.android.chat.ChatKind
import com.ghostdesk.android.chat.ChatMedia
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.PictureLook
import com.ghostdesk.android.chat.PreparedPhoto
import com.ghostdesk.android.chat.chatPreview
import com.ghostdesk.android.chat.here
import com.ghostdesk.android.chat.save
import com.ghostdesk.android.chat.sendFile
import com.ghostdesk.android.chat.sendPhoto
import com.ghostdesk.android.chat.sendVoice
import java.io.File
import java.nio.file.Files
import java.security.MessageDigest
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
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
}
