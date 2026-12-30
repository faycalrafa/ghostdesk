package com.ghostdesk.android.nearby

import com.ghostdesk.android.PartStore
import com.ghostdesk.android.Recorder
import com.ghostdesk.android.background
import com.ghostdesk.android.soon
import com.ghostdesk.android.source
import com.ghostdesk.android.testIdentity
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.file.Files
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

private const val TID = "0123456789abcdef"

/** Transfers that go on (R27): both stores, and the wire between two phones on loopback. */
class NearbyPartsTest {
    private val folder = Files.createTempDirectory("parts").toFile()
    private val here = InetAddress.getByName("127.0.0.1")

    @After
    fun close() { folder.deleteRecursively() }

    private fun why(block: () -> Unit): String? = (runCatching(block).exceptionOrNull() as? NearbyException)?.reason

    @Test
    fun theReceiverKnowsWhereATransferStands() {
        var now = 1_000L
        val dropped = mutableListOf<String>()
        val file = folder.resolve("parts.json")
        val offer = NearbyOffer("Pixel", "phone", listOf(NearbyFile("a", 100), NearbyFile("b", 200)), tid = TID)
        fun open() = NearbyParts(file, { now }) { dropped += it }
        var parts = open()
        assertNull(parts.offered("p", offer))
        assertTrue(parts.begin("p", "Pixel", offer))
        assertEquals("busy", why { parts.offered("p", offer) }) // two connections must not write into one file
        parts.at(TID, 1, 50, "/x/b.part", "/x/a")
        parts = open() // as after a crash
        assertEquals(listOf(150L), parts.waiting().map { it.before + it.at })
        assertEquals("invalid", why { parts.offered("q", offer) })
        assertEquals("invalid", why { parts.offered("p", offer.copy(files = listOf(NearbyFile("a", 100)))) })
        assertTrue(parts.mark(TID, BY_ME))
        assertEquals("paused", why { parts.offered("p", offer) })
        parts.mark(TID, "")
        assertEquals(1 to 50L, parts.offered("p", offer)!!.let { it.file to it.at })
        parts.end(TID, keep = true)
        assertTrue(parts.mark(TID, BY_GONE))
        assertEquals(listOf("/x/b.part"), dropped.toList())
        assertEquals("declined", why { parts.offered("p", offer) })
        assertTrue(parts.waiting().isEmpty())
        now += PARTS_KEEP_MS + 1
        assertNull(parts.offered("p", offer)) // after a week it is a new one
    }

    @Test
    fun theSenderTriesAgainLaterAndLater() {
        var wall = 10_000L
        var now = 0L
        val file = folder.resolve("outbox.json")
        val box = NearbyOutbox(file, { wall }) { now }
        assertTrue(box.add(OutboxEntry(TID, "p", "Pixel", listOf(OutboxFile("x", 500, 1, "content://x")))))
        val yes = { _: String -> true }
        assertNull(box.next(yes)) // it runs
        for (wait in listOf(2, 4, 8, 16, 32, 60, 60)) {
            box.ended(TID, 0, "", null)
            now += wait * 1000L - 1
            assertNull("before $wait s", box.next(yes))
            now += 1
            assertNull(box.next { false })
            assertEquals(TID, box.next(yes)?.tid)
        }
        box.ended(TID, 100, "them", null) // it moved, but the other side paused it
        now += 59_999
        assertNull(box.next(yes))
        assertTrue(box.pause(TID, BY_ME))
        now += 1_000_000
        assertNull(box.next(yes))
        val again = NearbyOutbox(file, { wall }) { now }
        assertNull(again.next(yes)) // still paused after a restart
        assertTrue(again.pause(TID, ""))
        assertEquals(100L, again.next(yes)?.done)
        wall += PARTS_KEEP_MS + 1
        assertTrue(again.ended(TID, 100, "", null)!!.over) // a week without a byte
        assertFalse(again.pause(TID, BY_ME))
    }

    @Test
    fun linksThatEndedWithTheAppAreAskedForAgain() {
        val file = folder.resolve("outbox.json")
        val files = listOf(OutboxFile("x", 5, 1, "content://x"))
        NearbyOutbox(file).apply {
            add(OutboxEntry("a".repeat(16), "p", files = files, kept = false))
            add(OutboxEntry("b".repeat(16), "p", files = files))
            add(OutboxEntry("c".repeat(16), "p", files = files, plain = true))
        }
        val box = NearbyOutbox(file)
        assertEquals("again", box.get("a".repeat(16))!!.why)
        assertEquals(listOf("b".repeat(16)), box.waiting().map { it.tid })
        assertTrue(box.get("c".repeat(16))!!.over)
    }

    /* ---- the wire ---- */

    private val sender = testIdentity()
    private val receiver = testIdentity()
    private val store = PartStore(folder.resolve("down"))
    private val parts = NearbyParts(folder.resolve("parts.json"), drop = store::drop)
    private val files = listOf(4 shl 20, 6 shl 20, 1000).mapIndexed { i, size -> "f$i" to ByteArray(size) { (it * 31 + i).toByte() } }
    private val total = files.sumOf { it.second.size.toLong() }

    /** One attempt. [during] gets the receiver's connection and the bytes that it has, and may end it. */
    private fun attempt(
        tid: String = TID, sent: List<Pair<String, ByteArray>> = files, known: NearbyParts? = parts, says: Recorder = Recorder { it.answer(true) },
        during: (Socket, NearbyTicket, Long) -> Unit = { _, _, _ -> }
    ): Pair<NearbyResult, NearbyResult?> = ServerSocket(0, 5, here).use { listener ->
        val ticket = NearbyTicket()
        val got = background {
            val socket = listener.accept()
            store.onWrite = { during(socket, ticket, says.bytes) }
            receiveFiles(socket, NearbyGuard().enter(socket.inetAddress)!!, receiver, { true }, store, says, ticket = ticket, parts = known)
        }
        val out = sendFiles(
            NearbyDevice(receiver.id, "", "", here, listener.localPort), { null }, sender, "Pixel", sent.map { source(it.first, it.second) },
            NearbyTicket(), Recorder(), tid = tid
        )
        out to got.soon()
    }

    private fun whole() {
        for ((name, bytes) in files) assertArrayEquals(name, bytes, store.folder.resolve(name).readBytes())
        assertTrue(store.parts().isEmpty())
    }

    @Test
    fun aCutInTheSecondFileGoesOnThere() {
        val first = Recorder { it.answer(true) }
        val (sent, got) = attempt(says = first) { socket, _, bytes -> if (bytes > 7 shl 20) socket.close() }
        assertEquals("connection", sent.reason)
        assertEquals(NearbyResult(NearbyState.PAUSED), got)
        val kept = parts.waiting().single()
        assertTrue(kept.file == 1 && kept.at > 0)
        val second = Recorder { throw AssertionError("asked twice") }
        assertEquals(NearbyState.DONE to NearbyState.DONE, attempt(says = second).let { it.first.state to it.second!!.state })
        assertTrue(second.direct.isDone && !second.request.isDone)
        assertEquals(total, second.bytes)
        whole()
        // The last word got lost: the same offer again brings no byte, and is done.
        store.onWrite = { throw AssertionError("sent again") }
        assertEquals(NearbyState.DONE, attempt().first.state)
    }

    @Test
    fun theReceiverPausesAndCancels() {
        val (sent, got) = attempt { _, ticket, bytes ->
            if (bytes > 7 shl 20 && !ticket.cancelled) {
                parts.mark(TID, BY_ME)
                ticket.cancel()
            }
        }
        assertEquals(NearbyResult(NearbyState.PAUSED, BY_ME), got)
        assertEquals("paused", sent.reason)
        assertEquals(NearbyResult(NearbyState.REFUSED, "paused"), attempt().first)
        parts.mark(TID, "")
        val (_, stopped) = attempt { _, ticket, bytes ->
            if (bytes > 9 shl 20 && !ticket.cancelled) {
                parts.mark(TID, BY_GONE)
                ticket.cancel()
            }
        }
        assertEquals(NearbyState.CANCELLED, stopped!!.state)
        assertTrue(store.parts().isEmpty())
        assertEquals(NearbyResult(NearbyState.REFUSED, "declined"), attempt().first)
    }

    @Test
    fun withoutAPartTheFileStartsAgainAndOldAppsKeepNothing() {
        attempt { socket, _, bytes -> if (bytes > 7 shl 20) socket.close() }
        store.parts().forEach { store.folder.resolve(it).delete() }
        assertEquals(NearbyState.DONE, attempt().first.state)
        whole()
        store.folder.deleteRecursively()
        // An older receiver knows no `tid` and answers without a place; an older sender names none.
        assertEquals(NearbyState.DONE, attempt("fedcba9876543210", known = null).first.state)
        store.folder.deleteRecursively()
        assertEquals(NearbyState.FAILED, attempt("") { socket, _, bytes -> if (bytes > 7 shl 20) socket.close() }.second!!.state)
        assertTrue(store.parts().isEmpty())
    }

    @Test
    fun anotherListUnderAKnownTidIsRefused() {
        attempt { socket, _, bytes -> if (bytes > 7 shl 20) socket.close() }
        assertEquals(NearbyResult(NearbyState.REFUSED, "invalid"), attempt(sent = files.take(2)).first)
    }

    @Test
    fun whatAnEndMeansForTheOutbox() {
        val box = NearbyOutbox(null)
        fun settled(result: NearbyResult, sent: Boolean = true, before: () -> Unit = {}): NearbyResult {
            box.remove(TID)
            box.add(OutboxEntry(TID, "p", files = listOf(OutboxFile("x", 5, 1, "content://x"))))
            before()
            return settleSend(box, TID, sent, result, 3)
        }
        val lost = NearbyResult(NearbyState.FAILED, "connection")
        assertEquals(NearbyResult(NearbyState.PAUSED), settled(lost))
        assertEquals(lost, settled(lost, sent = false)) // the other device cannot go on
        assertEquals(NearbyResult(NearbyState.PAUSED, "them"), settled(NearbyResult(NearbyState.REFUSED, "paused")))
        assertEquals(NearbyResult(NearbyState.PAUSED, BY_ME), settled(cancelled) { box.pause(TID, BY_ME) })
        assertEquals(cancelled, settled(cancelled))
        assertTrue(box.get(TID)!!.over)
        for (end in listOf("changed", "declined", "space")) assertEquals(end, settled(NearbyResult(NearbyState.FAILED, end)).reason)
        settled(NearbyResult(NearbyState.DONE))
        assertNull(box.get(TID))
    }
}
